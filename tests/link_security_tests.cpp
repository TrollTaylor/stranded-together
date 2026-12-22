// Round 48 (M14 G24 + G25): the link's security and Steam invite parts, pure / CNG only (no game):
//   * the save channel's seal: AES-256-GCM through CNG against the GCM spec's vectors, the channel seal (counters, replay,
//     tampering, direction), the session's seal keys (fresh per session, one per direction, the same on both sides);
//   * pinning: a Steam host takes only its first guest (REJECT pinned for a second one with the right code, also after the
//     first is lost), the first reconnects; without the pin the old behaviour;
//   * the raw log's redaction (SteamID64s, public IPv4 addresses, DST1 codes) and the masked peer formats;
//   * the invite rules: rich presence, join request decisions, join-request.txt, the command-line join.
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "redact_rules.hpp"
#include "steam_invite_rules.hpp"
#include "stcoop/link_crypto.hpp"
#include "stcoop/link_protocol.hpp"
#include "stcoop/link_seal.hpp"
#include "stcoop/link_session.hpp"
#include "stcoop/steam_join_code.hpp"

namespace {
int g_fail = 0, g_checks = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        ++g_checks;                                                      \
        if (!(c)) {                                                      \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
            ++g_fail;                                                    \
        }                                                                \
    } while (0)

namespace lk = stcoop::link;

std::vector<std::uint8_t> Hex(const char* h) {
    std::vector<std::uint8_t> out;
    auto nib = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
    for (std::size_t i = 0; h[i] && h[i + 1]; i += 2) out.push_back(static_cast<std::uint8_t>(nib(h[i]) << 4 | nib(h[i + 1])));
    return out;
}

// ---- AES-256-GCM (CNG) against the GCM specification's test cases 13-16 (McGrew / Viega).
struct GcmCase {
    const char *key, *iv, *pt, *aad, *ct, *tag;
};
const GcmCase kGcm[] = {
    {"0000000000000000000000000000000000000000000000000000000000000000", "000000000000000000000000", "", "", "",
     "530f8afbc74536b9a963b4f1c4cb738b"},
    {"0000000000000000000000000000000000000000000000000000000000000000", "000000000000000000000000",
     "00000000000000000000000000000000", "", "cea7403d4d606b6e074ec5d3baf39d18", "d0d1c8a799996bf0265b98b5d48ab919"},
    {"feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308", "cafebabefacedbaddecaf888",
     "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255", "",
     "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662898015ad",
     "b094dac5d93471bdec1a502270e3cc6c"},
    {"feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308", "cafebabefacedbaddecaf888",
     "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39",
     "feedfacedeadbeeffeedfacedeadbeefabaddad2",
     "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662",
     "76fc6ece0f4e1768cddf8853bb2d551b"},
};

void TestGcmVectors() {
    for (const GcmCase& c : kGcm) {
        const auto key = Hex(c.key), iv = Hex(c.iv), pt = Hex(c.pt), aad = Hex(c.aad), ct = Hex(c.ct), tag = Hex(c.tag);
        std::uint8_t k[lk::kSealKeyBytes];
        std::memcpy(k, key.data(), sizeof(k));
        std::uint8_t nonce[lk::kSealNonceSize];
        std::memcpy(nonce, iv.data(), sizeof(nonce));
        lk::Aead a;
        CHECK(a.Init(k) && a.ready());
        std::vector<std::uint8_t> out(pt.size() + 1, 0xEE);
        std::uint8_t t[lk::kSealTagSize] = {};
        CHECK(a.Encrypt(nonce, aad.empty() ? nullptr : aad.data(), aad.size(), pt.data(), pt.size(), out.data(), t));
        CHECK(std::memcmp(out.data(), ct.data(), ct.size()) == 0);
        CHECK(std::memcmp(t, tag.data(), sizeof(t)) == 0);
        std::vector<std::uint8_t> back(ct.size() + 1, 0);
        std::uint8_t good_tag[lk::kSealTagSize];
        std::memcpy(good_tag, tag.data(), sizeof(good_tag));
        CHECK(a.Decrypt(nonce, aad.empty() ? nullptr : aad.data(), aad.size(), ct.data(), ct.size(), back.data(), good_tag));
        CHECK(std::memcmp(back.data(), pt.data(), pt.size()) == 0);
        good_tag[0] ^= 1;  // a changed tag never opens
        CHECK(!a.Decrypt(nonce, aad.empty() ? nullptr : aad.data(), aad.size(), ct.data(), ct.size(), back.data(), good_tag));
    }
    lk::Aead none;
    std::uint8_t n[lk::kSealNonceSize] = {}, t[lk::kSealTagSize] = {}, b[4] = {};
    CHECK(!none.ready() && !none.Encrypt(n, nullptr, 0, b, sizeof(b), b, t));
}

// ---- The channel seal.
void Keys(std::uint8_t seed, std::uint8_t (&a)[lk::kSealKeyBytes], std::uint8_t (&b)[lk::kSealKeyBytes]) {
    for (unsigned i = 0; i < lk::kSealKeyBytes; ++i) a[i] = static_cast<std::uint8_t>(seed + i), b[i] = static_cast<std::uint8_t>(seed * 3 + 7 * i);
}

void TestChannelSeal() {
    std::uint8_t g2h[lk::kSealKeyBytes], h2g[lk::kSealKeyBytes];
    Keys(5, g2h, h2g);
    lk::ChannelSeal host, guest;
    CHECK(host.Start(h2g, g2h, true, 4) && host.active());
    CHECK(guest.Start(g2h, h2g, false, 4) && guest.active());
    static_assert(lk::kSealOverhead == 24, "24 bytes a sealed message");

    std::uint8_t msg[998];
    for (unsigned i = 0; i < sizeof(msg); ++i) msg[i] = static_cast<std::uint8_t>(i * 7);
    std::uint8_t sealed1[lk::kMaxReliableMessage], sealed2[lk::kMaxReliableMessage], plain[lk::kMaxReliableMessage];
    const std::size_t n1 = host.Seal(msg, sizeof(msg), sealed1, sizeof(sealed1));
    const std::size_t n2 = host.Seal(msg, sizeof(msg), sealed2, sizeof(sealed2));
    CHECK(n1 == sizeof(msg) + 24 && n2 == n1 && n1 <= lk::kMaxReliableMessage);
    CHECK(std::memcmp(sealed1 + 8, msg, 16) != 0);                      // not in the clear
    CHECK(std::memcmp(sealed1 + 8, sealed2 + 8, n1 - 8) != 0);          // the same message twice: another counter, other bytes
    CHECK(sealed1[0] == 0 && sealed2[0] == 1);                          // counters 0, 1
    std::size_t size = 0;
    CHECK(guest.Open(sealed1, n1, plain, sizeof(plain), size) == lk::OpenResult::ok && size == sizeof(msg) &&
          std::memcmp(plain, msg, size) == 0);
    CHECK(guest.Open(sealed1, n1, plain, sizeof(plain), size) == lk::OpenResult::replay && size == 0);  // no replay
    CHECK(guest.Open(sealed2, n2, plain, sizeof(plain), size) == lk::OpenResult::ok && size == sizeof(msg));
    // Tampering: any byte (counter, body, tag).
    const std::size_t n3 = host.Seal(msg, 100, sealed1, sizeof(sealed1));
    for (std::size_t at : {std::size_t{0}, std::size_t{9}, n3 - 1}) {
        std::uint8_t bad[lk::kMaxReliableMessage];
        std::memcpy(bad, sealed1, n3);
        bad[at] ^= 0x40;
        const lk::OpenResult r = guest.Open(bad, n3, plain, sizeof(plain), size);
        CHECK(r == lk::OpenResult::bad_tag || r == lk::OpenResult::replay);
    }
    CHECK(guest.Open(sealed1, n3, plain, sizeof(plain), size) == lk::OpenResult::ok && size == 100);
    // A message never opens with its own direction (the host cannot open what it sealed) nor with another session's keys.
    const std::size_t n4 = host.Seal(msg, 50, sealed1, sizeof(sealed1));
    CHECK(host.Open(sealed1, n4, plain, sizeof(plain), size) == lk::OpenResult::bad_tag);
    lk::ChannelSeal other;
    std::uint8_t o1[lk::kSealKeyBytes], o2[lk::kSealKeyBytes];
    Keys(9, o1, o2);
    CHECK(other.Start(o1, o2, false, 4));
    CHECK(other.Open(sealed1, n4, plain, sizeof(plain), size) == lk::OpenResult::bad_tag);
    // Another channel number (AAD) does not open either.
    lk::ChannelSeal ch5;
    CHECK(ch5.Start(g2h, h2g, false, 5));
    CHECK(ch5.Open(sealed1, n4, plain, sizeof(plain), size) == lk::OpenResult::bad_tag);
    // Sizes: too short, a cap too small, 1001 bytes do not fit 1024 once sealed.
    CHECK(guest.Open(sealed1, 23, plain, sizeof(plain), size) == lk::OpenResult::too_short);
    CHECK(guest.Open(sealed1, n4, plain, 10, size) == lk::OpenResult::too_large);
    std::uint8_t big[1001] = {};
    CHECK(host.Seal(big, sizeof(big), sealed1, sizeof(sealed1)) == 0);
    CHECK(host.Seal(big, 1000, sealed1, sizeof(sealed1)) == 1024);
    // Gaps are fine (a counter used by a message that was never queued); a later counter opens, an older one not.
    const std::size_t a = host.Seal(msg, 10, sealed1, sizeof(sealed1));
    const std::size_t b = host.Seal(msg, 10, sealed2, sizeof(sealed2));
    CHECK(guest.Open(sealed2, b, plain, sizeof(plain), size) == lk::OpenResult::ok);
    CHECK(guest.Open(sealed1, a, plain, sizeof(plain), size) == lk::OpenResult::replay);
    CHECK(host.sealed() >= 7 && guest.opened() == 4 && guest.failed() == 7);
    // A restart (new session) starts the counters again with new keys.
    host.Stop();
    CHECK(!host.active() && host.Seal(msg, 10, sealed1, sizeof(sealed1)) == 0);
    lk::ChannelSeal stopped;
    CHECK(stopped.Open(sealed1, 40, plain, sizeof(plain), size) == lk::OpenResult::not_started);
}

void TestSealKeySchedule() {
    char secret[lk::kSecretChars];
    std::memcpy(secret, lk::kLabSecret, lk::kSecretChars);
    lk::HmacKey psk{};
    lk::DerivePsk(secret, psk);
    std::uint8_t ng[lk::kNonceSize], nh[lk::kNonceSize];
    for (unsigned i = 0; i < lk::kNonceSize; ++i) ng[i] = static_cast<std::uint8_t>(i), nh[i] = static_cast<std::uint8_t>(0xA0 + i);
    lk::SessionKeys k{};
    lk::DeriveSessionKeys(psk, ng, nh, k);
    std::uint8_t ctx[2 * lk::kNonceSize];
    std::memcpy(ctx, ng, lk::kNonceSize);
    std::memcpy(ctx + lk::kNonceSize, nh, lk::kNonceSize);
    std::uint8_t want[lk::kSha256Size];
    lk::Kdf(psk, "seal-g2h", ctx, sizeof(ctx), want);
    CHECK(std::memcmp(want, k.seal_g2h, sizeof(want)) == 0);
    lk::Kdf(psk, "seal-h2g", ctx, sizeof(ctx), want);
    CHECK(std::memcmp(want, k.seal_h2g, sizeof(want)) == 0);
    CHECK(std::memcmp(k.seal_g2h, k.seal_h2g, lk::kSealKeyBytes) != 0);
    lk::SessionKeys k2{};
    nh[0] ^= 1;  // another session's nonce: other keys
    lk::DeriveSessionKeys(psk, ng, nh, k2);
    CHECK(std::memcmp(k.seal_g2h, k2.seal_g2h, lk::kSealKeyBytes) != 0 && std::memcmp(k.seal_h2g, k2.seal_h2g, lk::kSealKeyBytes) != 0);
}

// ---- Pinning: one host, two guests (A and B, the same code), routed by endpoint.
using stcoop::lab::Endpoint;
const Endpoint kHost{0x0A000001, 1000};
const Endpoint kA{0x0A000002, 2000};
const Endpoint kB{0x0A000003, 3000};
struct Packet {
    std::vector<std::uint8_t> bytes;
    Endpoint from, to;
};
std::deque<Packet> g_net;
bool g_a_cut = false;  // A's packets are lost (A gone)

bool SendHost(void*, const Endpoint& to, const std::uint8_t* d, std::size_t n) noexcept {
    g_net.push_back({std::vector<std::uint8_t>(d, d + n), kHost, to});
    return true;
}
bool SendA(void*, const Endpoint& to, const std::uint8_t* d, std::size_t n) noexcept {
    if (!g_a_cut) g_net.push_back({std::vector<std::uint8_t>(d, d + n), kA, to});
    return true;
}
bool SendB(void*, const Endpoint& to, const std::uint8_t* d, std::size_t n) noexcept {
    g_net.push_back({std::vector<std::uint8_t>(d, d + n), kB, to});
    return true;
}
bool Rand(void*, std::uint8_t* out, std::size_t n) noexcept {
    static std::uint32_t s = 777;
    for (std::size_t i = 0; i < n; ++i) {
        s = s * 1664525u + 1013904223u;
        out[i] = static_cast<std::uint8_t>(s >> 24);
    }
    return true;
}

struct Net {
    lk::Session host, a, b;
    bool a_on = true, b_on = false;
    std::uint64_t now = 1000;
    std::vector<lk::Event> host_events;
    void Step(unsigned ms) {
        for (unsigned t = 0; t < ms; t += 10) {
            now += 10;
            host.OnTimer(now);
            if (a_on) a.OnTimer(now);
            if (b_on) b.OnTimer(now);
            while (!g_net.empty()) {
                Packet p = g_net.front();
                g_net.pop_front();
                if (stcoop::lab::SameEndpoint(p.to, kHost)) host.OnDatagram(p.bytes.data(), p.bytes.size(), p.from, now);
                else if (stcoop::lab::SameEndpoint(p.to, kA) && a_on && !g_a_cut) a.OnDatagram(p.bytes.data(), p.bytes.size(), p.from, now);
                else if (stcoop::lab::SameEndpoint(p.to, kB) && b_on) b.OnDatagram(p.bytes.data(), p.bytes.size(), p.from, now);
            }
            lk::Event e{};
            while (host.PopEvent(e)) host_events.push_back(e);
            while (a.PopEvent(e)) {
            }
            while (b.PopEvent(e)) {
            }
        }
    }
    unsigned HostEvents(lk::EventKind k) const {
        unsigned n = 0;
        for (const auto& e : host_events) n += e.kind == k;
        return n;
    }
};

void RunPin(bool pin) {
    g_net.clear();
    g_a_cut = false;
    Net net;
    char secret[lk::kSecretChars];
    std::memcpy(secret, lk::kLabSecret, lk::kSecretChars);
    lk::SessionConfig hc{}, gc{};
    hc.role = lk::Role::host;
    hc.play = true;
    hc.exact_filter = false;
    hc.pin_first_peer = pin;
    std::strncpy(hc.build, "test", lk::kBuildSize);
    lk::DerivePsk(secret, hc.psk);
    gc = hc;
    gc.role = lk::Role::guest;
    gc.peer = kHost;
    gc.pin_first_peer = false;
    net.host.Start(hc, lk::SessionIo{nullptr, &SendHost, &Rand}, net.now);
    net.a.Start(gc, lk::SessionIo{nullptr, &SendA, &Rand}, net.now);
    net.Step(1500);
    CHECK(net.host.state() == lk::LinkState::connected && net.a.state() == lk::LinkState::connected);
    CHECK(net.host.pinned() == pin);
    CHECK(net.HostEvents(lk::EventKind::pinned) == (pin ? 1u : 0u));
    if (pin) CHECK(stcoop::lab::SameEndpoint(net.host.pinned_peer(), kA));
    // Both ends hold the same seal keys crosswise.
    std::uint8_t htx[lk::kSealKeyBytes], hrx[lk::kSealKeyBytes], gtx[lk::kSealKeyBytes], grx[lk::kSealKeyBytes];
    CHECK(net.host.SealKeys(htx, hrx) && net.a.SealKeys(gtx, grx));
    CHECK(std::memcmp(htx, grx, sizeof(htx)) == 0 && std::memcmp(hrx, gtx, sizeof(hrx)) == 0 && std::memcmp(htx, hrx, sizeof(htx)) != 0);
    // B (same code) while A is connected: busy, or pinned with the pin.
    net.b.Start(gc, lk::SessionIo{nullptr, &SendB, &Rand}, net.now);
    net.b_on = true;
    net.Step(1500);
    CHECK(net.b.state() == lk::LinkState::rejected);
    CHECK(net.b.reject_reason() == (pin ? lk::RejectReason::pinned : lk::RejectReason::busy) && net.b.reject_verified());
    CHECK(net.host.state() == lk::LinkState::connected);
    // A goes away (her PC offline): the host loses her; B tries again.
    g_a_cut = true;
    net.a_on = false;
    net.Step(lk::kHostLostMs + 7000);
    if (pin) {
        CHECK(net.host.state() != lk::LinkState::connected);
        CHECK(net.b.state() == lk::LinkState::rejected && net.b.reject_reason() == lk::RejectReason::pinned);
        CHECK(net.host.stats().pin_refused >= 2);
        CHECK(net.HostEvents(lk::EventKind::pin_refused) >= 1 && net.HostEvents(lk::EventKind::pin_refused) <= 2);  // <= 1 per 10 s
        // A comes back (same endpoint): taken again.
        net.b_on = false;
        g_a_cut = false;
        net.a_on = true;
        net.Step(5000);
        CHECK(net.host.state() == lk::LinkState::connected && net.a.state() == lk::LinkState::connected);
        CHECK(stcoop::lab::SameEndpoint(net.host.peer(), kA));
    } else {
        // Without the pin the old way: B takes the free slot.
        CHECK(net.host.state() == lk::LinkState::connected && stcoop::lab::SameEndpoint(net.host.peer(), kB));
        CHECK(net.b.state() == lk::LinkState::connected);
    }
    CHECK(std::strcmp(lk::RejectReasonName(lk::RejectReason::pinned), "pinned") == 0);
}

void TestPinning() {
    RunPin(true);
    RunPin(false);
}

// ---- Friendly visits: the host's per-visit key and pin (link.cpp VisitBegin / VisitEnd), the visitor's Stop.
// A is the first visitor, B the second; F the friend (the hosting session's own code) is played by B's session with the friend
// key. Every guest is a fresh Session started with the key it holds.
void TestVisitRekey() {
    g_net.clear();
    g_a_cut = false;
    Net net;
    char friend_secret[lk::kSecretChars], visit1[lk::kSecretChars], visit2[lk::kSecretChars];
    std::memcpy(friend_secret, lk::kLabSecret, lk::kSecretChars);
    std::memcpy(visit1, "ABCDEFGHJKMNPQRSTVWX", lk::kSecretChars);
    std::memcpy(visit2, "0123456789ABCDEFGHJK", lk::kSecretChars);
    lk::HmacKey kf{}, k1{}, k2{};
    lk::DerivePsk(friend_secret, kf);
    lk::DerivePsk(visit1, k1);
    lk::DerivePsk(visit2, k2);
    lk::SessionConfig hc{};
    hc.role = lk::Role::host;
    hc.play = true;
    hc.exact_filter = false;
    hc.pin_first_peer = false;  // a UDP host: no pin of its own
    std::strncpy(hc.build, "test", lk::kBuildSize);
    hc.psk = kf;
    lk::SessionConfig gc = hc;
    gc.role = lk::Role::guest;
    gc.peer = kHost;
    net.host.Start(hc, lk::SessionIo{nullptr, &SendHost, &Rand}, net.now);
    // The visit begins: the per-visit key, the visitor pinned on its commit.
    net.host.Rekey(k1);
    net.host.Unpin(true);
    CHECK(net.host.pin_first() && !net.host.pinned());
    // The friend's code (the old key) is refused while the visit runs: unauthenticated bad_code.
    lk::SessionConfig fc = gc;
    fc.psk = kf;
    net.b.Start(fc, lk::SessionIo{nullptr, &SendB, &Rand}, net.now);
    net.b_on = true;
    net.a_on = false;
    net.Step(1500);
    CHECK(net.b.state() != lk::LinkState::connected && net.host.state() != lk::LinkState::connected);
    CHECK(net.b.reject_reason() == lk::RejectReason::bad_code);
    net.b_on = false;
    // Visitor A with the per-visit key: connected and pinned.
    lk::SessionConfig ac = gc;
    ac.psk = k1;
    net.a.Start(ac, lk::SessionIo{nullptr, &SendA, &Rand}, net.now);
    net.a_on = true;
    net.Step(1500);
    CHECK(net.host.state() == lk::LinkState::connected && net.a.state() == lk::LinkState::connected);
    CHECK(net.host.pinned() && stcoop::lab::SameEndpoint(net.host.pinned_peer(), kA));
    // Another account with the same per-visit key (a leaked code): pinned out.
    lk::SessionConfig bc = gc;
    bc.psk = k1;
    net.b.Start(bc, lk::SessionIo{nullptr, &SendB, &Rand}, net.now);
    net.b_on = true;
    net.Step(1500);
    CHECK(net.b.state() == lk::LinkState::rejected && net.b.reject_reason() == lk::RejectReason::pinned);
    net.b_on = false;
    // The visit ends: the visitor's session is cut, the pin cleared, the friend key back.
    const std::size_t lost_before = net.HostEvents(lk::EventKind::lost);
    CHECK(net.host.EndCurrent(net.now));
    CHECK(!net.host.EndCurrent(net.now));  // only once
    net.host.Unpin(false);
    net.host.Rekey(kf);
    CHECK(net.host.state() == lk::LinkState::listening && !net.host.live() && !net.host.pinned());
    net.Step(20);
    CHECK(net.HostEvents(lk::EventKind::lost) == lost_before + 1);
    // The old visitor's session is gone (its DATA is wrong_session) and its reconnect with the old visit key is refused.
    const std::uint64_t wrong_before = net.host.stats().drops[static_cast<unsigned>(lk::DropReason::wrong_session)];
    net.Step(lk::kGuestReconnectMs + 3000);
    CHECK(net.host.stats().drops[static_cast<unsigned>(lk::DropReason::wrong_session)] > wrong_before);
    CHECK(net.host.state() != lk::LinkState::connected);
    CHECK(net.a.state() != lk::LinkState::connected);
    // The visitor parks (its visit is over): silent.
    net.a.Stop();
    CHECK(net.a.state() == lk::LinkState::off);
    const std::uint64_t a_tx = net.a.stats().tx_packets;
    net.Step(3000);
    CHECK(net.a.stats().tx_packets == a_tx);
    net.a_on = false;
    // The friend's code works again after the visit.
    net.b.Start(fc, lk::SessionIo{nullptr, &SendB, &Rand}, net.now);
    net.b_on = true;
    net.Step(1500);
    CHECK(net.host.state() == lk::LinkState::connected && net.b.state() == lk::LinkState::connected);
    CHECK(!net.host.pinned());  // a UDP host without its own pin: nothing pinned
    CHECK(net.host.EndCurrent(net.now));
    net.b_on = false;
    net.Step(lk::kGuestReconnectMs + 1000);
    // A second visit with a second key: a second visitor (A's endpoint again, a new game run) is accepted; the first visit's
    // key is refused now.
    net.host.Rekey(k2);
    net.host.Unpin(true);
    net.a.Start(ac, lk::SessionIo{nullptr, &SendA, &Rand}, net.now);  // the old key
    net.a_on = true;
    net.Step(1500);
    CHECK(net.a.state() != lk::LinkState::connected && net.a.reject_reason() == lk::RejectReason::bad_code);
    lk::SessionConfig a2 = gc;
    a2.psk = k2;
    net.a.Start(a2, lk::SessionIo{nullptr, &SendA, &Rand}, net.now);
    net.Step(1500);
    CHECK(net.host.state() == lk::LinkState::connected && net.a.state() == lk::LinkState::connected && net.host.pinned());
    // Rekey drops pending handshakes made under the old key, never the current session.
    net.host.Rekey(kf);
    net.Step(1500);
    CHECK(net.host.state() == lk::LinkState::connected && net.a.state() == lk::LinkState::connected);
}

// ---- Redaction.
std::string Red(const char* in) {
    char buf[512];
    std::snprintf(buf, sizeof(buf), "%s", in);
    const std::size_t n = st::redact::RedactLine(buf, std::strlen(buf));
    CHECK(n == std::strlen(buf));
    return buf;
}

void TestRedaction() {
    namespace rd = st::redact;
    CHECK(Red("[steam] ready: self=76561198012345678 persona") == "[steam] ready: self=7656119XXXXXX5678 persona");
    CHECK(Red("ids 76561198000000001,76561197960265729.") == "ids 7656119XXXXXX0001,7656119XXXXXX5729.");
    // An account id >= 2039734272 gives a SteamID64 starting 765612: masked too (the launcher's IsIndividualSteamId64).
    CHECK(Red("[steam] ready: self=76561200012345678 persona") == "[steam] ready: self=7656120XXXXXX5678 persona");
    CHECK(Red("peer=76561202255233023") == "peer=7656120XXXXXX3023");
    CHECK(Red("not an id 76561202255233024 or 12345678901234567") == "not an id 76561202255233024 or 12345678901234567");
    CHECK(Red("an 18-digit 765611980123456789 run and 12345678901234567") == "an 18-digit 765611980123456789 run and 12345678901234567");
    CHECK(Red("peer=81.2.69.160:27555 lan=192.168.1.20:27556 lo 127.0.0.1") == "peer=81.2.x.x:27555 lan=192.168.1.20:27556 lo 127.0.0.1");
    CHECK(Red("vpn 100.64.1.2 ts 100.127.255.1 radmin 26.1.2.3 pub 100.128.0.1 10.0.0.9 172.16.4.4 172.32.0.1") ==
          "vpn 100.64.1.2 ts 100.127.255.1 radmin 26.1.2.3 pub 100.128.x.x 10.0.0.9 172.16.4.4 172.32.x.x");
    CHECK(Red("pos (1.25, 3.5, 4.0) build 0.51.0 win 10.0.26300.1 v1.2.3.4.5 999.1.1.1") ==
          "pos (1.25, 3.5, 4.0) build 0.51.0 win 10.0.26300.1 v1.2.3.4.5 999.1.1.1");
    CHECK(Red("code DST1-ABCDE-FGHJK-MNPQR-STVWX-YZ@76561198012345678 end") == "code DST1-<redacted> end");
    CHECK(Red("+stranded_join DST1-ABCDE-FGHJK") == "+stranded_join DST1-<redacted>");
    CHECK(Red("DST1 alone and DST1-AB short") == "DST1 alone and DST1-AB short");
    CHECK(Red("") == "");
    char s[24];
    rd::FormatSteam(76561198012345678ull, s, sizeof(s));
    CHECK(std::strcmp(s, "steam:...5678") == 0);
    rd::FormatSteam(76561198000000001ull, s, sizeof(s));
    CHECK(std::strcmp(s, "steam:...0001") == 0);
    rd::FormatSteam(0, s, sizeof(s));
    CHECK(std::strcmp(s, "steam:none") == 0);
    char ip[32];
    rd::FormatIpv4(0x7F000001u, 27556, ip, sizeof(ip));
    CHECK(std::strcmp(ip, "127.0.0.1:27556") == 0);
    rd::FormatIpv4(0x510245A0u, 27555, ip, sizeof(ip));
    CHECK(std::strcmp(ip, "81.2.x.x:27555") == 0);
    rd::FormatIpv4(0xC0A80114u, 0, ip, sizeof(ip));
    CHECK(std::strcmp(ip, "192.168.1.20") == 0);
    // The launcher's mask for the same address agrees ("81.2.x.x").
    CHECK(!rd::ShownIpv4(0x08080808u) && rd::ShownIpv4(0x0A000001u) && rd::ShownIpv4(0xAC1F0001u) && !rd::ShownIpv4(0xAC200001u));
}

// ---- Invite rules.
void TestInviteRules() {
    namespace iv = st::invite;
    iv::PresenceIn in;
    CHECK(iv::DesiredPresence(in).status == nullptr && !iv::DesiredPresence(in).connect);  // off
    in.enabled = in.steam = in.steam_ready = in.host = true;
    iv::Presence p = iv::DesiredPresence(in);
    CHECK(p.status == iv::kStatusHosting && !p.connect);  // no code yet
    in.have_code = true;
    p = iv::DesiredPresence(in);
    CHECK(p.status == iv::kStatusHosting && p.connect);  // waiting for the first guest: Join Game
    in.connected = true;
    p = iv::DesiredPresence(in);
    CHECK(p.status == iv::kStatusHostPlaying && !p.connect);  // she is here: the code comes down
    in.connected = false;
    in.pinned = true;
    p = iv::DesiredPresence(in);
    CHECK(p.status == iv::kStatusHosting && !p.connect);  // she dropped: still pinned, the code stays down
    in.pinned = false;
    in.stopped = true;
    CHECK(iv::DesiredPresence(in).status == nullptr && !iv::DesiredPresence(in).connect);
    in.stopped = false;
    // A host of more than two players: Join Game stays up while a place is free, whoever is here or pinned.
    in.star = in.free_slot = in.connected = in.pinned = true;
    p = iv::DesiredPresence(in);
    CHECK(p.status == iv::kStatusHostPlaying && p.connect);
    in.free_slot = false;  // full
    p = iv::DesiredPresence(in);
    CHECK(p.status == iv::kStatusHostPlaying && !p.connect);
    in.connected = in.pinned = false;  // free_slot decides, not these
    CHECK(!iv::DesiredPresence(in).connect);
    in.free_slot = true;
    in.have_code = false;
    CHECK(!iv::DesiredPresence(in).connect);
    in.have_code = true;
    in.star = in.free_slot = false;  // two players: free_slot is not looked at
    CHECK(iv::DesiredPresence(in).connect);
    in.steam = false;  // UDP: nothing
    CHECK(iv::DesiredPresence(in).status == nullptr);
    in.steam = true;
    in.enabled = false;  // steam_invite=0: nothing
    CHECK(iv::DesiredPresence(in).status == nullptr && !iv::DesiredPresence(in).connect);
    in.enabled = true;
    in.host = false;  // a guest: status only
    p = iv::DesiredPresence(in);
    CHECK(p.status == iv::kStatusGuest && !p.connect);
    CHECK(iv::SamePresence(p, iv::DesiredPresence(in)) && !iv::SamePresence(p, iv::Presence{}));

    const std::uint64_t self = 76561198000000009ull, host = 76561198000000001ull, other = 76561198000000002ull;
    CHECK(iv::DecideJoin(false, true, host, self, host) == iv::JoinAction::refuse);
    CHECK(iv::DecideJoin(true, true, host, self, host) == iv::JoinAction::already_joined);
    CHECK(iv::DecideJoin(true, true, host, self, other) == iv::JoinAction::relay);
    CHECK(iv::DecideJoin(true, false, 0, self, other) == iv::JoinAction::relay);  // a host clicking Join on a friend
    CHECK(iv::DecideJoin(true, false, 0, self, self) == iv::JoinAction::own_code);
    CHECK(std::strcmp(iv::JoinActionName(iv::JoinAction::relay), "relay") == 0);

    char text[160];
    CHECK(iv::FormatJoinRequest("+stranded_join DST1-AAAAA", 1700000000123ll, text, sizeof(text)));
    CHECK(std::strcmp(text, "+stranded_join DST1-AAAAA\r\nutc_ms=1700000000123\r\n") == 0);
    CHECK(!iv::FormatJoinRequest("DST1-AAAAA", 1, text, sizeof(text)));            // not an invite string
    CHECK(!iv::FormatJoinRequest("+stranded_join A\nB", 1, text, sizeof(text)));   // control characters
    CHECK(!iv::FormatJoinRequest("+stranded_join DST1-AAAAA", 1, text, 20));        // does not fit

    CHECK(iv::DecideStartup(false, false, false) == iv::StartupAction::none);
    CHECK(iv::DecideStartup(true, false, false) == iv::StartupAction::ignore_bad);
    CHECK(iv::DecideStartup(true, true, true) == iv::StartupAction::relay_and_exit);
    CHECK(iv::DecideStartup(true, true, false) == iv::StartupAction::relay_failed_keep_running);

    // What Steam's Join Game puts on ds.exe's command line, as the start-up relay reads it.
    char secret[lk::kSecretChars];
    std::memcpy(secret, "ABCDEFGHJKMNPQRSTVWX", lk::kSecretChars);
    char invite[stcoop::steam_code::kInviteBuffer];
    CHECK(stcoop::steam_code::FormatInvite(secret, host, invite, sizeof(invite)));
    std::wstring cl = L"\"C:\\Games\\DS\\ds.exe\" ";
    for (const char* c = invite; *c; ++c) cl.push_back(static_cast<wchar_t>(*c));
    stcoop::steam_code::Code code{};
    stcoop::steam_code::Status st{};
    CHECK(stcoop::steam_code::ExtractCommandLineJoin(cl.c_str(), code, st) == stcoop::steam_code::CommandLineStatus::ok);
    CHECK(code.host == host && std::memcmp(code.secret, secret, lk::kSecretChars) == 0);
    CHECK(stcoop::steam_code::ExtractCommandLineJoin(L"\"ds.exe\" -windowed", code, st) == stcoop::steam_code::CommandLineStatus::none);
    // The 337 payload of a friend's Join Game.
    stcoop::steam_code::Code jc{};
    const auto jr = stcoop::steam_code::ParseJoinRequest(host, invite, sizeof(invite), jc);
    CHECK(jr.status == stcoop::steam_code::JoinStatus::ok && jc.host == host);
    const auto wrong = stcoop::steam_code::ParseJoinRequest(other, invite, sizeof(invite), jc);  // the code names another host
    CHECK(wrong.status != stcoop::steam_code::JoinStatus::ok);
}

// session.ini writes the bare 20-character secret (the launcher's `secret=` value); link-secret.txt
// carries the same characters followed by a newline. Both forms must parse.
void TestSecretText() {
    char out[lk::kSecretChars];
    const char* bare = "YTSJ1FZNZSHX3SEQ0CV0";
    CHECK(lk::ParseSecretText(bare, std::strlen(bare), out) == lk::SecretStatus::ok);
    CHECK(std::memcmp(out, bare, lk::kSecretChars) == 0);
    const char with_lf[] = "YTSJ1FZNZSHX3SEQ0CV0\n";
    CHECK(lk::ParseSecretText(with_lf, sizeof(with_lf) - 1, out) == lk::SecretStatus::ok);
    const char with_crlf[] = "YTSJ1FZNZSHX3SEQ0CV0\r\n";
    CHECK(lk::ParseSecretText(with_crlf, sizeof(with_crlf) - 1, out) == lk::SecretStatus::ok);
    CHECK(lk::ParseSecretText(bare, lk::kSecretChars - 1, out) == lk::SecretStatus::bad_length);
    CHECK(lk::ParseSecretText(bare, lk::kSecretChars + 3, out) == lk::SecretStatus::bad_length);
    const char bad_crockford[] = "YTSJ1FZNZSHX3SEQ0CVI";  // I is not a Crockford character
    CHECK(lk::ParseSecretText(bad_crockford, sizeof(bad_crockford) - 1, out) == lk::SecretStatus::bad_char);
    const char bad_tail[] = "YTSJ1FZNZSHX3SEQ0CV0X";      // 21 bytes but not a newline
    CHECK(lk::ParseSecretText(bad_tail, sizeof(bad_tail) - 1, out) == lk::SecretStatus::bad_char);
    CHECK(lk::ParseSecretText(nullptr, lk::kSecretChars, out) == lk::SecretStatus::bad_length);
}

}  // namespace

int main() {
    TestGcmVectors();
    TestChannelSeal();
    TestSealKeySchedule();
    TestSecretText();
    TestPinning();
    TestVisitRekey();
    TestRedaction();
    TestInviteRules();
    if (g_fail) {
        std::printf("%d of %d check(s) failed\n", g_fail, g_checks);
        return 1;
    }
    std::printf("link security tests: all %d checks passed\n", g_checks);
    return 0;
}
