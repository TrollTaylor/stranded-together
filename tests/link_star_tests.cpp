// More than two players: the real link (native/mod/link.cpp, over loopback UDP) as a host with fake guests made of the net
// library's sessions. link.cpp is one host per process, so each scenario is a run of its own (CMakeLists.txt):
//   two    max_players 2: the two-player path. The ordered application messages of every channel, both ways, are compared with
//          a transcript recorded from the link before the further guests got queues of their own (v1.0.18): the messages, not
//          the datagrams, because acknowledgement timing and retransmissions change those from run to run.
//   three  max_players 3, the further guests as this version ships them; open  max_players 4, every part of players_rules.hpp's
//          tables open; eight  max_players 8, everybody to everybody and the thinned relay.
// No game.
#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>

#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "config.hpp"
#include "link.hpp"
#include "log.hpp"
#include "players_rules.hpp"
#include "pose_wire.hpp"
#include "stcoop/link_protocol.hpp"
#include "stcoop/link_seal.hpp"
#include "stcoop/link_session.hpp"
#include "stcoop/udp_transport.hpp"

// link.cpp tells a refusal in the game's info log; there is no game here.
namespace st::nativeui {
bool Post(const char*) noexcept { return false; }
}  // namespace st::nativeui

namespace lk = stcoop::link;
namespace lab = stcoop::lab;
namespace L = st::link;
namespace W = st::wire;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            std::fflush(stdout);                                     \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

using Bytes = std::vector<std::uint8_t>;

template <class F>
bool WaitFor(F f, unsigned ms) {
    const ULONGLONG until = GetTickCount64() + ms;
    for (;;) {
        if (f()) return true;
        if (GetTickCount64() >= until) return false;
        Sleep(2);
    }
}

// A message: its magic, the type bytes where the kind has them, then a serial number the tests read back.
Bytes Msg(const char* magic, std::uint8_t b4, std::uint8_t b5, std::uint32_t serial, std::size_t size = 32) {
    Bytes b(size, 0);
    std::memcpy(b.data(), magic, 4);
    b[4] = b4;
    b[5] = b5;
    std::memcpy(b.data() + size - 4, &serial, 4);
    return b;
}
// An SCN1 message of `type` (version 1): the types' own sizes do not matter to the link.
Bytes Scn(std::uint8_t type, std::uint32_t serial, std::size_t size = 32) { return Msg("SCN1", 1, type, serial, size); }
std::uint32_t Serial(const Bytes& b) {
    std::uint32_t s = 0;
    if (b.size() >= 4) std::memcpy(&s, b.data() + b.size() - 4, 4);
    return s;
}
bool Is(const Bytes& b, const char* magic) { return b.size() >= 4 && std::memcmp(b.data(), magic, 4) == 0; }

// ---------------------------------------------------------------- a fake guest
constexpr unsigned kFrameCh = 0, kRelayedCh = 100;  // Got::ch: 0 a FRAME, 1..6 a reliable channel, 100 + origin a RELAYED frame
struct Got {
    unsigned ch;
    Bytes b;
};

class Guest {
public:
    explicit Guest(std::uint16_t host_port) : port_(host_port) {}
    ~Guest() { Stop(); }
    bool Start() {
        if (!sock_) {
            sock_ = std::make_unique<lab::UdpTransport>();
            lab::TransportConfig t{};
            t.listen_port = 0;
            t.allow_ephemeral = true;
            t.peer_port = port_;
            t.idle_interval_ms = 10;
            lab::DatagramSink sink{};
            sink.on_datagram = &OnDatagram;
            sink.on_idle = &OnIdle;
            sink.ctx = this;
            if (!sock_->start(t, sink)) return false;
        }
        lk::SessionConfig c{};
        c.role = lk::Role::guest;
        c.play = true;
        c.exact_filter = false;
        c.peer = lab::Endpoint{0x7F000001, port_};
        std::strncpy(c.build, ST_BUILD_ID, lk::kBuildSize);
        char secret[lk::kSecretChars];
        std::memcpy(secret, lk::kLabSecret, lk::kSecretChars);
        lk::DerivePsk(secret, c.psk);
        AcquireSRWLockExclusive(&lock_);
        ResetChannels();
        s_.Start(c, lk::SessionIo{this, &Send, &Random}, L::NowMs());
        on_ = true;
        ReleaseSRWLockExclusive(&lock_);
        return true;
    }
    // Gone without a goodbye (a crash, a cut line).
    void Vanish() {
        AcquireSRWLockExclusive(&lock_);
        on_ = false;
        s_.Stop();
        ReleaseSRWLockExclusive(&lock_);
    }
    // Leaves with a CLOSE.
    void Leave() {
        AcquireSRWLockExclusive(&lock_);
        lk::BodyWriter w(body_, sizeof(body_));
        if (w.Add(lk::MsgType::close, nullptr, 0)) s_.SendData(body_, w.size(), L::NowMs());
        on_ = false;
        s_.Stop();
        ReleaseSRWLockExclusive(&lock_);
    }
    void Stop() {
        if (sock_) sock_->stop();
        sock_.reset();
    }
    bool Up() {
        AcquireSRWLockExclusive(&lock_);
        const bool up = s_.state() == lk::LinkState::connected;
        ReleaseSRWLockExclusive(&lock_);
        return up;
    }
    lk::RejectReason Rejected() {
        AcquireSRWLockExclusive(&lock_);
        const lk::RejectReason r = s_.state() == lk::LinkState::rejected ? s_.reject_reason() : lk::RejectReason::none;
        ReleaseSRWLockExclusive(&lock_);
        return r;
    }
    // While on, reliable messages from the host are not taken (nor acknowledged): a guest whose line is slow.
    void Hold(bool on) {
        AcquireSRWLockExclusive(&lock_);
        hold_ = on;
        ReleaseSRWLockExclusive(&lock_);
    }
    // While on, nothing of hers reaches the host, and she hears him: his side loses her, her own session stays as it is.
    void Mute(bool on) {
        AcquireSRWLockExclusive(&lock_);
        mute_ = on;
        ReleaseSRWLockExclusive(&lock_);
    }
    bool SendReliable(unsigned ch, const Bytes& b) {
        AcquireSRWLockExclusive(&lock_);
        bool ok = false;
        if (s_.CanSendData()) {
            if (ch == lk::kSaveChannel) {
                std::uint8_t sealed[lk::kMaxReliableMessage];
                if (tx_[ch].queued() < lk::kReliableWindow) {
                    const std::size_t n = seal_.Seal(b.data(), b.size(), sealed, sizeof(sealed));
                    ok = n && tx_[ch].Queue(sealed, n, lk::ReliableMode::append) == lk::ReliableResult::queued;
                }
            } else {
                ok = tx_[ch].Queue(b.data(), b.size(), lk::ReliableMode::append) == lk::ReliableResult::queued;
            }
        }
        ReleaseSRWLockExclusive(&lock_);
        return ok;
    }
    unsigned Unacked(unsigned ch) {
        AcquireSRWLockExclusive(&lock_);
        const unsigned n = tx_[ch].queued();
        ReleaseSRWLockExclusive(&lock_);
        return n;
    }
    bool SendFrame(const Bytes& b) {
        AcquireSRWLockExclusive(&lock_);
        lk::BodyWriter w(body_, sizeof(body_));
        const bool ok = s_.CanSendData() && w.Add(lk::MsgType::frame, b.data(), b.size()) && s_.SendData(body_, w.size(), L::NowMs());
        ReleaseSRWLockExclusive(&lock_);
        return ok;
    }
    bool SendPose(std::uint32_t seq, double x, double y, double z) {
        W::Pose p;
        p.seq = seq;
        p.sender_ms = static_cast<std::uint32_t>(L::NowMs());
        p.flags = W::kPoseValid;
        p.x = x, p.y = y, p.z = z;
        std::uint8_t f[W::kPoseFrameSize];
        const std::size_t n = W::EncodePose(p, f);
        return n && SendFrame(Bytes(f, f + n));
    }
    std::vector<Got> Take() {
        AcquireSRWLockExclusive(&lock_);
        std::vector<Got> out;
        out.swap(got_);
        ReleaseSRWLockExclusive(&lock_);
        return out;
    }
    // How many messages of a channel (and magic; nullptr: any) wait in Take's list.
    unsigned Count(unsigned ch, const char* magic = nullptr) {
        AcquireSRWLockExclusive(&lock_);
        unsigned n = 0;
        for (const Got& g : got_) n += g.ch == ch && (!magic || Is(g.b, magic)) ? 1u : 0u;
        ReleaseSRWLockExclusive(&lock_);
        return n;
    }

private:
    void ResetChannels() {
        for (auto& t : tx_) t.Reset();
        for (auto& r : rx_) r.Reset();
        seal_.Stop();
    }
    static bool Send(void* ctx, const lab::Endpoint& to, const std::uint8_t* d, std::size_t n) noexcept {
        const lab::WireChunk c{d, n};
        if (static_cast<Guest*>(ctx)->mute_) return true;
        return static_cast<Guest*>(ctx)->sock_->transmit_to(to, &c, 1, true);
    }
    static bool Random(void*, std::uint8_t* out, std::size_t n) noexcept {
        return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, out, static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    }
    static void OnDatagram(void* ctx, const std::uint8_t* d, std::size_t n, const lab::Endpoint& from) noexcept {
        static_cast<Guest*>(ctx)->Datagram(d, n, from);
    }
    static void OnIdle(void* ctx) noexcept { static_cast<Guest*>(ctx)->Idle(); }
    void Datagram(const std::uint8_t* data, std::size_t size, const lab::Endpoint& from) {
        const std::uint64_t now = L::NowMs();
        AcquireSRWLockExclusive(&lock_);
        if (on_) {
            const lk::Delivery d = s_.OnDatagram(data, size, from, now);
            if (d.new_session) {
                ResetChannels();
                std::uint8_t tx[lk::kSealKeyBytes], rx[lk::kSealKeyBytes];
                if (s_.SealKeys(tx, rx)) seal_.Start(tx, rx, false, static_cast<std::uint8_t>(lk::kSaveChannel));
            }
            unsigned messages = 0;
            if (d.data && lk::ValidateBody(d.body, d.size, messages)) {
                lk::MessageReader r(d.body, d.size);
                lk::Message m{};
                while (r.Next(m)) {
                    lk::ReliableMsg rel{};
                    lk::RelAckMsg ack{};
                    lk::RelayedMsg rm{};
                    if (m.type == static_cast<std::uint8_t>(lk::MsgType::frame)) got_.push_back({kFrameCh, Bytes(m.data, m.data + m.size)});
                    else if (lk::DecodeRelayed(m, rm)) got_.push_back({kRelayedCh + rm.origin, Bytes(rm.frame, rm.frame + rm.size)});
                    else if (m.type == static_cast<std::uint8_t>(lk::MsgType::reliable) && !hold_ && lk::DecodeReliable(m, rel) && rel.channel < lk::kReliableChannels)
                        rx_[rel.channel].Accept(rel.id, rel.payload, rel.size, now);
                    else if (m.type == static_cast<std::uint8_t>(lk::MsgType::relack) && lk::DecodeRelAck(m, ack) && ack.channel < lk::kReliableChannels)
                        tx_[ack.channel].OnRelAck(ack.next_expected, ack.bits, ack.free_slots, now);
                    else if (m.type == static_cast<std::uint8_t>(lk::MsgType::close)) s_.OnPeerClose(now);
                }
            }
            std::uint8_t buf[lk::kMaxReliableMessage], plain[lk::kMaxReliableMessage];
            std::size_t n = 0, pn = 0;
            for (unsigned ch = 1; ch < lk::kReliableChannels; ++ch)
                while (rx_[ch].Drain(buf, sizeof(buf), n, now)) {
                    if (ch != lk::kSaveChannel) got_.push_back({ch, Bytes(buf, buf + n)});
                    else if (seal_.Open(buf, n, plain, sizeof(plain), pn) == lk::OpenResult::ok) got_.push_back({ch, Bytes(plain, plain + pn)});
                }
        }
        ReleaseSRWLockExclusive(&lock_);
    }
    void Idle() {
        const std::uint64_t now = L::NowMs();
        AcquireSRWLockExclusive(&lock_);
        if (on_) {
            if (s_.CanSendData()) {
                std::size_t budget = lk::kRetransmitBudgetBytes;
                const std::uint32_t rto = s_.rtt().rto_ms();
                for (unsigned p = 0; p < 8; ++p) {
                    const bool due = lk::ReliableDue(tx_, now, rto, budget);
                    lk::RelAckState acks[lk::kReliableChannels]{};
                    bool any = false;
                    for (unsigned ch = 1; ch < lk::kReliableChannels; ++ch) {
                        if (!rx_[ch].dirty()) continue;
                        acks[ch].due = any = true;
                        rx_[ch].AckState(acks[ch].next_expected, acks[ch].bits, acks[ch].free_slots);
                        rx_[ch].ClearDirty();
                    }
                    if (!due && !any) break;
                    lk::BodyWriter w(body_, sizeof(body_));
                    lk::PackBody(w, nullptr, 0, acks, tx_, now, rto, budget);
                    if (!w.size() || !s_.SendData(body_, w.size(), now)) break;
                }
            }
            s_.OnTimer(now);
            lk::Event e{};
            while (s_.PopEvent(e)) {
            }
        }
        ReleaseSRWLockExclusive(&lock_);
    }

    std::uint16_t port_;
    std::unique_ptr<lab::UdpTransport> sock_;
    SRWLOCK lock_ = SRWLOCK_INIT;
    lk::Session s_{};
    lk::ReliableSender tx_[lk::kReliableChannels];
    lk::ReliableReceiver rx_[lk::kReliableChannels];
    lk::ChannelSeal seal_;
    std::uint8_t body_[lk::kLinkMaxBody];
    bool on_ = false, hold_ = false, mute_ = false;
    std::vector<Got> got_;
};

// A UDP port nobody uses (the mod's link takes no ephemeral one).
std::uint16_t FreePort() {
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    int len = sizeof(a);
    std::uint16_t port = 0;
    if (s != INVALID_SOCKET && bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0 && getsockname(s, reinterpret_cast<sockaddr*>(&a), &len) == 0)
        port = ntohs(a.sin_port);
    if (s != INVALID_SOCKET) closesocket(s);
    return port;
}

std::uint16_t StartHost(int max_players) {
    const std::uint16_t port = FreePort();
    st::Config c;
    c.present = true;
    c.role = st::Role::host;
    c.transport = st::Transport::udp;
    c.udp_port_local = port;
    c.udp_port_peer = 1;
    c.max_players = max_players;
    CHECK(port != 0 && L::Start(c));
    return port;
}

// The Pop* of the mod's queues that take raw bytes, under one signature.
using PopFn = bool (*)(std::uint8_t*, std::size_t, std::size_t&, std::uint32_t&) noexcept;
struct Popped {
    Bytes b;
    std::uint32_t gen;
};
std::vector<Popped> PopAll(PopFn pop) {
    std::vector<Popped> out;
    std::uint8_t buf[1200];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (pop(buf, sizeof(buf), n, gen)) out.push_back({Bytes(buf, buf + n), gen});
    return out;
}
std::vector<Popped> PopFrames(L::CombatFrame k) {
    std::vector<Popped> out;
    std::uint8_t buf[1200];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (L::PopCombatFrame(k, buf, sizeof(buf), n, gen)) out.push_back({Bytes(buf, buf + n), gen});
    return out;
}

// ---------------------------------------------------------------- two players: the transcript
struct Fnv {
    std::uint64_t h = 0xCBF29CE484222325ull;
    unsigned n = 0;
    void Add(const std::uint8_t* d, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) h = (h ^ d[i]) * 0x100000001B3ull;
        for (int i = 0; i < 4; ++i) h = (h ^ ((size >> (8 * i)) & 0xFF)) * 0x100000001B3ull;
        ++n;
    }
    void Add(const Bytes& b) { Add(b.data(), b.size()); }
};
struct Row {
    const char* what;
    unsigned n;
    std::uint64_t h;
};
// Recorded with `st_link_star_tests two --print` from v1.0.18's link.cpp.
const Row kRecorded[] = {
#include "fixtures/link-two-player-transcript.inc"
    {nullptr, 0, 0}};

struct QueueRow {
    const char* magic;
    PopFn pop;
};
const QueueRow kQueues[] = {{"SCB1", &L::PopCombat}, {"SOD1", &L::PopOdradek}, {"BTS1", &L::PopBtMessage}, {"BHT1", &L::PopBossHit}, {"BST1", &L::PopBoss},
                            {"ORD1", &L::PopOrders}, {"SUB1", &L::PopSub}, {"PNG1", &L::PopPing}, {"BOT1", &L::PopBot}, {"BAG1", &L::PopWorldCargo},
                            {"HEY1", &L::PopHey}, {"VIS1", &L::PopVisit}, {"THR1", &L::PopThrow}, {"LDG1", &L::PopLedger}, {"BBS1", &L::PopBb}, {"SCN1", &L::PopScene}};

int RunTwo(bool print) {
    std::vector<Row> rows;
    const auto row = [&](const char* what, const Fnv& f) { rows.push_back({what, f.n, f.h}); };
    const std::uint16_t port = StartHost(2);
    // Nobody is there: nothing is taken.
    const Bytes any = Scn(1, 1);
    CHECK(!L::SendCombat(any.data(), any.size()) && !L::SendWorldEvent(any.data(), any.size()) && !L::SendVehicleEvent(any.data(), any.size()));
    CHECK(!L::SendSave(any.data(), any.size()) && !L::SendAsset(any.data(), any.size()));
    L::SetLocalName("Host", true);
    W::Pose pose;
    pose.flags = W::kPoseValid;
    CHECK(!L::SendPose(pose));

    auto g = std::make_unique<Guest>(port);
    CHECK(g->Start());
    CHECK(WaitFor([&] { return g->Up() && L::GetInfo().connected; }, 5000));
    CHECK(L::Generation() == 1);

    // Host -> guest: every channel, every kind of channel 6 and every SCN1 type, mixed.
    std::uint32_t serial = 0;
    std::vector<Bytes> six;
    for (std::uint8_t t = 0; t < 24; ++t) six.push_back(Scn(t, ++serial, t == 17 || t == 14 || t == 11 ? 16 : 32));
    for (const QueueRow& q : kQueues)
        if (std::strcmp(q.magic, "SCN1") != 0)
            for (std::uint8_t t = 1; t < 21; ++t) six.push_back(Msg(q.magic, t, 1, ++serial, 32));
    const auto put = [&](bool (*send)(const void*, std::size_t) noexcept, const Bytes& b) {
        CHECK(WaitFor([&] { return send(b.data(), b.size()); }, 3000));
    };
    for (std::size_t i = 0; i < six.size(); ++i) {
        put(&L::SendCombat, six[i]);
        if (i % 3 == 0) put(&L::SendWorldEvent, Msg("SWS1", static_cast<std::uint8_t>(1 + i % 16), 1, ++serial, 40 + i));
        if (i % 4 == 0) put(&L::SendVehicleEvent, Msg("SVM1", static_cast<std::uint8_t>(1 + i % 20), 1, ++serial, 60 + i));
        if (i % 5 == 0) put(&L::SendSave, Msg("STX1", 1, 1, ++serial, 200));
        if (i % 7 == 0) put(&L::SendAsset, Msg("STT1", 1, 1, ++serial, 900));
        if (i % 6 == 0) {
            W::Speech s;
            s.n = 1;
            s.seq = static_cast<std::uint32_t>(i + 1);
            s.guid[0][0] = 7;
            CHECK(WaitFor([&] { return L::SendSpeech(s); }, 3000));
        }
        pose.seq = static_cast<std::uint32_t>(i + 1);
        pose.x = static_cast<double>(i);
        CHECK(L::SendPose(pose));
        const Bytes beacon = Msg("SEH1", 1, 0xFF, ++serial, 24);
        CHECK(L::SendCombatFrame(beacon.data(), beacon.size()));
        const Bytes drive = Msg("STD1", 1, 1, ++serial, 124);
        CHECK(L::SendDrive(drive.data(), drive.size()));
        if (i % 16 == 0) Sleep(5);
    }
    CHECK(WaitFor([&] { return !L::CombatQueued() && !L::WorldEventsQueued() && !L::VehicleEventsQueued() && !L::SaveQueued() && !L::AssetsQueued(); }, 8000));
    CHECK(WaitFor([&] { return g->Count(kFrameCh, "STD1") == six.size() && g->Count(lk::kCombatChannel) == six.size(); }, 3000));
    // A guest who takes nothing: the window's 32, then a refusal; and all of them once she is back.
    g->Hold(true);
    unsigned taken = 0;
    while (taken < 100) {
        const Bytes b = Msg("SCB1", 6, 1, ++serial, 64);
        if (!L::SendCombat(b.data(), b.size())) break;
        ++taken;
    }
    CHECK(taken == lk::kReliableWindow && L::CombatQueued() == lk::kReliableWindow);
    Sleep(60);
    g->Hold(false);
    CHECK(WaitFor([&] { return L::CombatQueued() == 0; }, 8000));
    CHECK(WaitFor([&] { return g->Count(lk::kCombatChannel) == six.size() + lk::kReliableWindow; }, 3000));
    {
        const std::vector<Got> got = g->Take();
        static const char* const kNames[] = {"to guest: frames", "to guest: 1 world", "to guest: 2 speech", "to guest: 3 vehicles", "to guest: 4 save",
                                             "to guest: 5 assets", "to guest: 6 combat"};
        for (unsigned ch = 0; ch < 7; ++ch) {
            Fnv f;
            for (const Got& m : got)
                if (m.ch == ch) f.Add(m.b);
            row(kNames[ch], f);
        }
        for (const Got& m : got) CHECK(m.ch < 7);  // a two-player host relays nothing
    }

    // Guest -> host: three of every kind, then more than a queue holds (the oldest go).
    const auto up = [&](unsigned ch, const Bytes& b) { CHECK(WaitFor([&] { return g->SendReliable(ch, b); }, 3000)); };
    const auto settled = [&] { CHECK(WaitFor([&] { return !g->Unacked(1) && !g->Unacked(3) && !g->Unacked(4) && !g->Unacked(5) && !g->Unacked(6); }, 8000)); };
    for (unsigned r = 0; r < 3; ++r)
        for (const QueueRow& q : kQueues) up(lk::kCombatChannel, std::strcmp(q.magic, "SCN1") == 0 ? Scn(static_cast<std::uint8_t>(r), ++serial) : Msg(q.magic, static_cast<std::uint8_t>(1 + r), 1, ++serial, 16));
    settled();
    for (const QueueRow& q : kQueues) {
        Fnv f;
        for (const Popped& p : PopAll(q.pop)) {
            CHECK(Is(p.b, q.magic) && p.gen == 1);
            f.Add(p.b);
        }
        CHECK(f.n == 3);
        row(q.magic, f);
    }
    for (unsigned i = 0; i < 20; ++i) up(lk::kCombatChannel, Scn(1, 5000 + i));
    for (unsigned i = 0; i < 9; ++i) up(lk::kCombatChannel, Msg("ORD1", 1, 1, 6000 + i));
    settled();
    {
        const std::vector<Popped> s = PopAll(&L::PopScene), o = PopAll(&L::PopOrders);
        CHECK(s.size() == 16 && Serial(s.front().b) == 5004 && Serial(s.back().b) == 5019);
        CHECK(o.size() == 4 && Serial(o.front().b) == 6005 && Serial(o.back().b) == 6008);
    }
    for (unsigned i = 0; i < 30; ++i) {
        up(1, Msg("SWS1", static_cast<std::uint8_t>(1 + i % 16), 1, 7000 + i, 50 + i));
        up(3, Msg("SVM1", static_cast<std::uint8_t>(1 + i % 20), 1, 8000 + i, 50 + i));
        up(4, Msg("STX1", 1, 1, 9000 + i, 100));
        up(5, Msg("STT1", 1, 1, 9500 + i, 100));
    }
    settled();
    {
        const struct { const char* what; PopFn pop; } four[] = {{"from guest: world", &L::PopWorldEvent}, {"from guest: vehicles", &L::PopVehicleEvent},
                                                               {"from guest: save", &L::PopSave}, {"from guest: assets", &L::PopAsset}};
        for (const auto& q : four) {
            Fnv f;
            for (const Popped& p : PopAll(q.pop)) f.Add(p.b);
            CHECK(f.n == 30);
            row(q.what, f);
        }
    }
    for (unsigned i = 0; i < 6; ++i) {
        CHECK(g->SendFrame(Msg("SEH1", 1, 0xFF, 100 + i, 24)));
        CHECK(g->SendFrame(Msg("SEN1", 1, 1, 200 + i, 80)));
        CHECK(g->SendFrame(Msg("STD1", 1, 1, 300 + i, 124)));
        CHECK(g->SendPose(i + 1, i, 0, 0));
        Sleep(5);
    }
    std::uint64_t rx = 0;
    CHECK(WaitFor([&] { L::DriveCounts(nullptr, &rx, nullptr); return rx == 6 && L::GetInfo().rx_frames == 6; }, 3000));
    {
        const std::vector<Popped> h = PopFrames(L::CombatFrame::beacon), e = PopFrames(L::CombatFrame::enemies), d = PopAll(&L::PopDrive);
        CHECK(h.size() == 2 && Serial(h[0].b) == 104 && Serial(h[1].b) == 105);
        CHECK(e.size() == 6 && d.size() == 6 && Serial(d[5].b) == 305);
        W::Pose p;
        std::uint64_t ms = 0;
        std::uint32_t gen = 0;
        unsigned n = 0;
        while (L::PopPose(p, ms, gen)) CHECK(p.seq == ++n && gen == 1);
        CHECK(n == 6);
    }
    // A new session: what waited is gone (the partner's tables start over), and the channels work again.
    up(1, Msg("SWS1", 1, 1, 1));
    up(3, Msg("SVM1", 1, 1, 2));
    up(6, Msg("LDG1", 1, 1, 3));
    settled();
    g->Leave();
    CHECK(WaitFor([] { return !L::GetInfo().connected; }, 3000));
    CHECK(g->Start());
    CHECK(WaitFor([&] { return g->Up() && L::Generation() == 2; }, 5000));
    CHECK(PopAll(&L::PopWorldEvent).empty() && PopAll(&L::PopVehicleEvent).empty() && PopAll(&L::PopLedger).empty());
    up(1, Msg("SWS1", 2, 1, 4));
    settled();
    {
        const std::vector<Popped> w = PopAll(&L::PopWorldEvent);
        CHECK(w.size() == 1 && w[0].gen == 2 && Serial(w[0].b) == 4);
    }

    if (print) {
        for (const Row& r : rows) std::printf("    {\"%s\", %u, 0x%016llXull},\n", r.what, r.n, static_cast<unsigned long long>(r.h));
        return g_fail;
    }
    std::size_t i = 0;
    for (; kRecorded[i].what; ++i) {
        CHECK(i < rows.size());
        if (i >= rows.size()) break;
        const bool same = std::strcmp(rows[i].what, kRecorded[i].what) == 0 && rows[i].n == kRecorded[i].n && rows[i].h == kRecorded[i].h;
        if (!same) std::printf("  '%s': %u messages %016llX, recorded %u %016llX\n", rows[i].what, rows[i].n, static_cast<unsigned long long>(rows[i].h), kRecorded[i].n, static_cast<unsigned long long>(kRecorded[i].h));
        CHECK(same);
    }
    CHECK(i == rows.size());
    return g_fail;
}

// ---------------------------------------------------------------- more than two players
// Guests join one after the other, so guest i has slot i.
bool Join(Guest& g, unsigned slot) {
    return g.Start() && WaitFor([&] { return g.Up() && L::SlotUp(slot); }, 6000);
}
Bytes Capped(std::uint8_t scn_type, std::uint32_t caps) {  // HELLO (0), CAPS (11) or CAPS3 (17) with these bits at byte 8
    Bytes b = Scn(scn_type, 0, scn_type == 0 ? 12 : 16);
    for (int i = 0; i < (scn_type == 0 ? 2 : 4); ++i) b[8 + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(caps >> (8 * i));
    if (scn_type == 0) b[10] = 1;  // the host's role
    return b;
}
std::uint32_t CapsOf(const Bytes& b) {
    std::uint32_t c = 0;
    if (b.size() >= 12) std::memcpy(&c, b.data() + 8, b[5] == 0 ? 2 : 4);
    return c;
}
bool SendC(const Bytes& b) { return L::SendCombat(b.data(), b.size()); }
std::vector<Bytes> Take(Guest& g, unsigned ch, const char* magic) {
    std::vector<Bytes> out;
    for (const Got& m : g.Take())
        if (m.ch == ch && Is(m.b, magic)) out.push_back(m.b);
    return out;
}
// Pops until n came (or 3 s); each with the slot it is from.
struct Tagged {
    Bytes b;
    std::uint32_t gen;
    unsigned slot;
    bool current;
};
std::vector<Tagged> PopN(PopFn pop, std::size_t want, unsigned ms = 3000) {
    std::vector<Tagged> out;
    WaitFor([&] {
        std::uint8_t buf[1200];
        std::size_t n = 0;
        std::uint32_t gen = 0;
        while (pop(buf, sizeof(buf), n, gen)) out.push_back({Bytes(buf, buf + n), gen, L::RxSlot(), L::RxCurrent(gen)});
        return out.size() >= want;
    }, ms);
    return out;
}

// One STF1 of a guest: the host's Fun modes get it as player `p`'s, with that session's generation.
bool FunRound(Guest& g, unsigned p, std::uint32_t serial, std::uint32_t gen) {
    if (!g.SendFrame(Msg("STF1", 1, 1, serial, 48))) return false;
    std::uint8_t buf[256];
    std::size_t n = 0;
    unsigned from = 99;
    std::uint32_t got = 0;
    return WaitFor([&] { return L::PopFun(buf, sizeof(buf), &n, &from, &got); }, 2000) && from == p && got == gen && n == 48 && Serial(Bytes(buf, buf + n)) == serial;
}

// As shipped: the host's follow reaches a further guest, masked; of hers only what she takes and
// her ask for a resync reach the modules.
int RunThree() {
    const std::uint16_t port = StartHost(3);
    CHECK(L::Players() == 3 && L::Slots() == 2 && !L::AnyUp() && L::FreeSlot() && !L::SlotUp(0) && !L::SlotUp(1) && !L::SlotUp(2));
    CHECK(SendC(Capped(0, 0xFFFF)) == false);  // nobody there
    const auto pa = std::make_unique<Guest>(port), pb = std::make_unique<Guest>(port);  // too large for the stack
    Guest &a = *pa, &b = *pb;
    CHECK(Join(a, 0));
    CHECK(L::AnyUp() && L::FreeSlot());
    // What the host says before the second guest comes is kept for her: HELLO, CAPS, CAPS3 in their newest version, masked.
    CHECK(SendC(Capped(0, 0xFFFF)) && SendC(Capped(11, 0xFFFFFFFFu)) && SendC(Capped(17, 1)) && SendC(Capped(17, 0xFFFFFFFFu)) && SendC(Scn(9, 77)));
    CHECK(Join(b, 1));
    CHECK(!L::FreeSlot() && L::SlotGeneration(1) == 1 && L::SlotGeneration(0) == L::Generation());
    CHECK(SendC(Scn(9, 78)));   // NODE: every guest
    CHECK(SendC(Scn(16, 79)));  // CUTANS: the first guest only
    CHECK(SendC(Msg("ORD1", 1, 1, 80)) && SendC(Msg("SCB1", 6, 1, 81)) && SendC(Msg("BTS1", 1, 1, 82)));
    CHECK(SendC(Msg("SCB1", 5, 1, 83)));  // HITRES: the first guest's answer
    CHECK(WaitFor([&] { return a.Count(6) == 11 && b.Count(6) == 7; }, 3000));
    Sleep(100);
    {
        const std::vector<Bytes> got = Take(b, 6, "SCN1");
        CHECK(got.size() == 4);
        if (got.size() == 4) {
            CHECK(got[0][5] == 0 && CapsOf(got[0]) == st::players::LaterCaps(st::players::kOpen));
            CHECK(got[1][5] == 11 && CapsOf(got[1]) == st::players::LaterCaps2(st::players::kOpen));  // not CutRelay (he drops her question)
            CHECK(got[2][5] == 17 && CapsOf(got[2]) == st::players::kLaterCaps3);
            CHECK(got[3][5] == 9 && Serial(got[3]) == 78);
        }
        unsigned full = 0;
        for (const Bytes& m : Take(a, 6, "SCN1")) full += m[5] == 0 && CapsOf(m) == 0xFFFF ? 1u : m[5] == 11 && CapsOf(m) == 0xFFFFFFFFu ? 1u : 0u;
        CHECK(full == 2);  // the first guest's are whole
    }
    // The second guest's messages are taken off the line and dropped; the first guest's arrive, from slot 0.
    for (unsigned i = 0; i < 100; ++i) {
        CHECK(WaitFor([&] { return b.SendReliable(6, Scn(1, i)); }, 3000));
        CHECK(WaitFor([&] { return b.SendReliable(3, Msg("SVM1", 19, 1, i)); }, 3000));  // a RELEASE: she never owns a vehicle
    }
    CHECK(WaitFor([&] { return !b.Unacked(6) && !b.Unacked(3); }, 5000));
    CHECK(a.SendReliable(6, Scn(1, 500)) && a.SendReliable(1, Msg("SWS1", 8, 1, 501)));
    {
        const std::vector<Tagged> s = PopN(&L::PopScene, 1), w = PopN(&L::PopWorldEvent, 1);
        CHECK(s.size() == 1 && Serial(s[0].b) == 500 && s[0].slot == 0 && s[0].current);
        CHECK(w.size() == 1 && Serial(w[0].b) == 501 && w[0].slot == 0);
        std::uint8_t raw[1100];
        std::size_t size = 0;
        std::uint32_t gen = 0;
        CHECK(!L::PopVehicleEvent(raw, sizeof(raw), size, gen));
    }
    // Her structures and spends are the game's: hers, by her slot.
    CHECK(b.SendReliable(1, Msg("SWS1", 8, 1, 510)) && b.SendReliable(6, Msg("LDG1", 1, 1, 511)));
    {
        const std::vector<Tagged> w = PopN(&L::PopWorldEvent, 1), l = PopN(&L::PopLedger, 1);
        CHECK(w.size() == 1 && Serial(w[0].b) == 510 && w[0].slot == 1 && w[0].current && l.size() == 1 && Serial(l[0].b) == 511 && l[0].slot == 1);
    }
    // Her claim of a vehicle is hers, the answer goes to her alone, and so does the host's view of a vehicle; a frame of hers about one
    // reaches nobody.
    {
        CHECK(b.SendReliable(3, Msg("SVM1", 16, 1, 512)));
        const std::vector<Tagged> v = PopN(&L::PopVehicleEvent, 1);
        CHECK(v.size() == 1 && Serial(v[0].b) == 512 && v[0].slot == 1 && v[0].current);
        const Bytes deny = Msg("SVM1", 18, 1, 513), drive = Msg("STD1", 1, 1, 514, 172), park = Msg("STD1", 1, 2, 515, 124), odd = Msg("STD1", 1, 1, 516, 100);
        CHECK(L::SendVehicleTo(1, deny.data(), deny.size()));
        CHECK(L::SendDriveTo(1, drive.data(), drive.size()) && L::SendDriveTo(0, park.data(), park.size()));
        CHECK(!L::SendDriveTo(2, drive.data(), drive.size()) && !L::SendDriveTo(9, drive.data(), drive.size()) && !L::SendDriveTo(1, odd.data(), odd.size()));
        CHECK(WaitFor([&] { return b.Count(3, "SVM1") == 1 && b.Count(kFrameCh, "STD1") == 1 && a.Count(kFrameCh, "STD1") == 1; }, 3000));
        CHECK(a.Count(3, "SVM1") == 0);
        const std::vector<Bytes> fb = Take(b, kFrameCh, "STD1"), fa = Take(a, kFrameCh, "STD1");
        CHECK(fb.size() == 1 && Serial(fb[0]) == 514 && fa.size() == 1 && Serial(fa[0]) == 515);
        CHECK(b.SendFrame(drive));
        Sleep(100);
        std::uint8_t raw[256];
        std::size_t size = 0;
        std::uint32_t gen = 0;
        CHECK(!L::PopDrive(raw, sizeof(raw), size, gen));
    }
    CHECK(b.SendReliable(6, Capped(0, 0x1234)) && b.SendReliable(6, Capped(11, 7)) && b.SendReliable(6, Scn(18, 502)) && b.SendReliable(6, Scn(20, 503)));
    {
        const std::vector<Tagged> s = PopN(&L::PopScene, 3);  // HELLO, CAPS and RESYNC; not her ask for the facts
        CHECK(s.size() == 3);
        for (const Tagged& t : s) CHECK(t.slot == 1 && t.current && t.gen == 1);
        if (s.size() == 3) CHECK(s[0].b[5] == 0 && CapsOf(s[0].b) == 0x1234 && s[1].b[5] == 11 && Serial(s[2].b) == 503);
    }
    // Her beacon and her hits come with her slot; an answer goes to her alone; the host's beacon reaches both, hers without what only the
    // first guest may do (ownership, tie-ups).
    {
        CHECK(b.SendFrame(Msg("SEH1", 1, 1, 520, 24)) && b.SendReliable(6, Msg("SCB1", 4, 1, 521)));
        std::uint8_t raw[1100];
        std::size_t size = 0;
        std::uint32_t gen = 0;
        CHECK(WaitFor([&] { return L::PopCombatFrame(L::CombatFrame::beacon, raw, sizeof(raw), size, gen); }, 2000) && L::RxSlot() == 1 && L::RxCurrent(gen));
        const std::vector<Tagged> h = PopN(&L::PopCombat, 1);
        CHECK(h.size() == 1 && Serial(h[0].b) == 521 && h[0].slot == 1 && h[0].current);
        const unsigned was = a.Count(6, "SCB1");
        const Bytes answer = Msg("SCB1", 5, 1, 522), beacon = Msg("SEH1", 1, 0xFF, 523, 24);
        CHECK(L::SendCombatTo(1, answer.data(), answer.size()));
        CHECK(WaitFor([&] { return b.Count(6, "SCB1") == 1; }, 3000) && a.Count(6, "SCB1") == was);
        CHECK(L::SendCombatFrame(beacon.data(), beacon.size()));
        CHECK(WaitFor([&] { return a.Count(kFrameCh, "SEH1") == 1 && b.Count(kFrameCh, "SEH1") == 1; }, 3000));
        const std::vector<Bytes> fa = Take(a, kFrameCh, "SEH1"), fb = Take(b, kFrameCh, "SEH1");
        CHECK(fa.size() == 1 && fb.size() == 1 && fa[0][5] == 0xFF && fb[0][5] == static_cast<std::uint8_t>(0xFF & ~st::players::kLaterBeaconClear));
    }
    // Presence: hers on the host (player 2) and at the first guest (RELAYED, origin 2), his at hers (origin 1), nobody her own.
    CHECK(L::FirstExtra() == 0 && L::GetExtraInfo(2).origin == -1);
    for (unsigned i = 1; i <= 5; ++i) {
        CHECK(b.SendPose(i, i, 0, 0) && a.SendPose(i, 0, i, 0));
        Sleep(15);
    }
    CHECK(b.SendFrame(Msg("STC1", 1, 1, 42, 300)));
    CHECK(WaitFor([&] { return a.Count(kRelayedCh + 2) == 6 && b.Count(kRelayedCh + 1) == 5 && L::GetExtraInfo(2).poses == 5; }, 3000));
    CHECK(a.Count(kRelayedCh + 1) == 0 && b.Count(kRelayedCh + 2) == 0);
    {
        double at[3] = {};
        CHECK(L::GuestPlace(0, at) && at[1] == 5 && L::GuestPlace(1, at) && at[0] == 5 && !L::GuestPlace(2, at) && !L::GuestPlace(9, at));
    }
    CHECK(L::FirstExtra() == 2 && L::GetExtraInfo(2).origin == 2 && L::GetExtraInfo(1).origin == -1 && L::GetExtraInfo(3).origin == -1);
    std::uint32_t epoch = 0;
    {
        W::Pose p;
        std::uint64_t ms = 0;
        std::uint32_t gen = 0;
        unsigned n = 0;
        while (L::PopExtraPose(2, p, ms, gen)) CHECK(p.seq == ++n && p.x == n && gen == L::GetExtraInfo(2).epoch);
        CHECK(n == 5 && !L::PopExtraPose(1, p, ms, gen) && !L::PopExtraPose(9, p, ms, gen));
        epoch = gen;
        std::uint8_t raw[1200];
        std::size_t size = 0;
        CHECK(WaitFor([&] { return L::PopExtraRaw(2, raw, sizeof(raw), size, gen); }, 2000) && size == 300 && gen == epoch);
        CHECK(!L::PopExtraRaw(2, raw, sizeof(raw), size, gen));
        // her backpack's pose comes in the same queue, a held item's pose (flags 1) does not
        std::vector<std::uint8_t> held = Msg("STK1", 1, 1, 7, 100), pack = Msg("STK1", 1, 1, 8, 200);
        held[13] = 1;
        pack[13] = 0;
        CHECK(b.SendFrame(held) && b.SendFrame(pack));
        CHECK(WaitFor([&] { return L::PopExtraRaw(2, raw, sizeof(raw), size, gen); }, 2000) && size == 200 && raw[2] == 'K');
        CHECK(!L::PopExtraRaw(2, raw, sizeof(raw), size, gen));
        CHECK(WaitFor([&] { return a.Count(kRelayedCh + 2) == 8; }, 2000));  // both are relayed as before
    }
    // The Fun modes' state: hers on the host as player 2's and at the first guest (RELAYED, origin 2); the host's own at both.
    CHECK(FunRound(a, 1, 1, L::Generation()) && FunRound(b, 2, 2, L::SlotGeneration(1)));
    CHECK(WaitFor([&] { return a.Count(kRelayedCh + 2, "STF1") == 1 && b.Count(kRelayedCh + 1, "STF1") == 1; }, 3000));
    {
        const Bytes f = Msg("STF1", 1, 1, 3, 48);
        CHECK(L::SendFun(f.data(), f.size()));
        CHECK(WaitFor([&] { return a.Count(kFrameCh, "STF1") == 1 && b.Count(kFrameCh, "STF1") == 1; }, 3000));
    }
    // The first guest's window full: the caller calls again every tick; the second guest gets the message once.
    a.Hold(true);
    (void)b.Take();
    unsigned ok = 0;
    for (unsigned i = 0; i < 40; ++i) ok += SendC(Scn(9, 1000 + i)) ? 1u : 0u;
    CHECK(ok == lk::kReliableWindow);
    Sleep(150);
    CHECK(b.Count(6, "SCN1") == ok);
    a.Hold(false);
    CHECK(WaitFor([&] { return SendC(Scn(9, 1040)); }, 5000));
    CHECK(WaitFor([&] { return b.Count(6, "SCN1") == ok + 1; }, 3000));
    // The first guest leaves: his follow still goes to the second one, and says so.
    a.Leave();
    CHECK(WaitFor([] { return !L::SlotUp(0); }, 3000));
    CHECK(L::AnyUp() && L::SlotUp(1) && L::FreeSlot());
    (void)b.Take();
    for (unsigned i = 0; i < 20; ++i) CHECK(SendC(Scn(9, 2000 + i)));
    CHECK(!SendC(Scn(16, 2100)));  // for the first guest only: nobody took it
    CHECK(WaitFor([&] { return b.Count(6, "SCN1") == 20; }, 3000));
    // The second guest's new game: a new session of hers, a new epoch of her presence, everything again.
    const std::uint32_t resync = L::ResyncEpoch(1);
    b.Leave();
    CHECK(WaitFor([] { return !L::AnyUp(); }, 3000));
    Sleep(2100);  // a slot takes one new session in 2 s
    CHECK(Join(b, 1));
    CHECK(L::SlotGeneration(1) == 2 && L::ResyncEpoch(1) == resync + 1 && L::Generation() == 1);
    CHECK(b.SendPose(1, 0, 0, 0));
    CHECK(WaitFor([&] { return L::GetExtraInfo(2).poses == 6; }, 2000) && L::GetExtraInfo(2).epoch != epoch);
    CHECK(FunRound(b, 2, 4, 2));  // her Fun state too: another generation, so her seq may start over
    return g_fail;
}

// Every part open (as the later milestones leave it): whose message, her own queues, sending to one guest, falling behind.
int RunOpen() {
    const std::uint16_t port = StartHost(4);
    L::TestOpenStar();
    const auto pa = std::make_unique<Guest>(port), pb = std::make_unique<Guest>(port), pc = std::make_unique<Guest>(port);
    Guest &a = *pa, &b = *pb, &c = *pc;
    CHECK(Join(a, 0) && Join(b, 1));
    // A BT hello and weather: the hello comes first for whoever joins later.
    Bytes bt = Msg("BTS1", 1, 1, 0, 20);
    bt[14] = bt[15] = 0xFF, bt[16] = 7;
    CHECK(SendC(bt) && SendC(Capped(0, 0xFFFF)));
    CHECK(Join(c, 2));
    CHECK(SendC(Msg("BTS1", 9, 1, 5)));
    CHECK(WaitFor([&] { return c.Count(6, "BTS1") == 2 && b.Count(6, "BTS1") == 2; }, 3000));
    {
        const std::vector<Bytes> m = Take(c, 6, "BTS1");
        CHECK(m.size() == 2 && m[0][4] == 1 && m[0][14] == 0 && m[0][15] == 3 && m[0][16] == 0 && m[1][4] == 9);
        (void)b.Take();
    }
    // Messages of all three: each with its slot; the first guest's first, each guest's own order kept.
    for (unsigned i = 0; i < 10; ++i) {
        CHECK(a.SendReliable(1, Msg("SWS1", 8, 1, 100 + i)) && b.SendReliable(1, Msg("SWS1", 8, 1, 200 + i)) && c.SendReliable(1, Msg("SWS1", 8, 1, 300 + i)));
        CHECK(b.SendReliable(6, Msg("LDG1", 1, 1, 400 + i)) && b.SendReliable(6, Msg("SCB1", 4, 1, 500 + i)));
    }
    CHECK(b.SendReliable(1, Msg("SWS1", 7, 1, 999)) && b.SendReliable(6, Msg("BAG1", 1, 1, 999)));  // what only a host sends; what only the first guest may
    CHECK(WaitFor([&] { return !a.Unacked(1) && !b.Unacked(1) && !c.Unacked(1) && !b.Unacked(6); }, 5000));
    Sleep(50);
    {
        const std::vector<Tagged> w = PopN(&L::PopWorldEvent, 30);
        CHECK(w.size() == 30);
        unsigned next[3] = {};
        for (std::size_t i = 0; i < w.size(); ++i) {
            CHECK(w[i].slot < 3 && w[i].current && Serial(w[i].b) == 100 * (w[i].slot + 1) + next[w[i].slot % 3]++);
            CHECK((i < 10) == (w[i].slot == 0));
            if (i > 10) CHECK(w[i].slot != w[i - 1].slot);  // in turn
        }
        const std::vector<Tagged> l = PopN(&L::PopLedger, 10), s = PopN(&L::PopCombat, 10);
        CHECK(l.size() == 10 && l.front().slot == 1 && Serial(l.front().b) == 400 && Serial(l.back().b) == 409);
        CHECK(s.size() == 10 && s.front().slot == 1 && Serial(s.front().b) == 500 && Serial(s.back().b) == 509);
        CHECK(PopAll(&L::PopWorldCargo).empty());
    }
    // A beacon of hers.
    CHECK(b.SendFrame(Msg("SEH1", 1, 0xFF, 7, 24)));
    std::vector<Popped> beacon;
    CHECK(WaitFor([&] { beacon = PopFrames(L::CombatFrame::beacon); return !beacon.empty(); }, 2000) && beacon.size() == 1 && L::RxSlot() == 0);
    // The first guest's connection drops while the others' messages wait: they are still there afterwards, his are gone.
    CHECK(a.SendReliable(1, Msg("SWS1", 8, 1, 1)) && b.SendReliable(1, Msg("SWS1", 8, 1, 2)) && c.SendReliable(6, Msg("LDG1", 1, 1, 3)));
    CHECK(WaitFor([&] { return !a.Unacked(1) && !b.Unacked(1) && !c.Unacked(6); }, 3000));
    a.Leave();
    Sleep(2100);
    CHECK(Join(a, 0) && L::Generation() == 2);
    {
        const std::vector<Tagged> w = PopN(&L::PopWorldEvent, 1), l = PopN(&L::PopLedger, 1);
        CHECK(w.size() == 1 && w[0].slot == 1 && Serial(w[0].b) == 2 && w[0].current);
        CHECK(l.size() == 1 && l[0].slot == 2 && Serial(l[0].b) == 3);
    }
    // Hers go with her: a new session of slot 1 clears slot 1 only.
    CHECK(b.SendReliable(1, Msg("SWS1", 8, 1, 4)) && c.SendReliable(1, Msg("SWS1", 8, 1, 5)));
    CHECK(WaitFor([&] { return !b.Unacked(1) && !c.Unacked(1); }, 3000));
    b.Leave();
    Sleep(2100);
    CHECK(Join(b, 1) && L::SlotGeneration(1) == 2);
    {
        const std::vector<Tagged> w = PopN(&L::PopWorldEvent, 1);
        CHECK(w.size() == 1 && w[0].slot == 2 && Serial(w[0].b) == 5);
    }
    // Nobody pops: her messages wait in the channel, none is lost.
    std::uint32_t sent = 0;
    while (sent < 200 && WaitFor([&] { return b.SendReliable(1, Msg("SWS1", 8, 1, 10000 + sent)); }, 300)) ++sent;
    CHECK(sent >= 48 + lk::kReliableWindow && sent < 200);
    {
        const std::vector<Tagged> w = PopN(&L::PopWorldEvent, sent, 5000);
        CHECK(w.size() == sent);
        for (std::size_t i = 0; i < w.size(); ++i) CHECK(Serial(w[i].b) == 10000 + i && w[i].slot == 1);
    }
    // To one guest.
    (void)a.Take(), (void)b.Take(), (void)c.Take();
    const Bytes one = Msg("SWS1", 7, 1, 61), two = Msg("SVM1", 2, 1, 62), three = Msg("LDG1", 2, 1, 63), four = Msg("SEH1", 1, 0xFF, 64, 24);
    CHECK(L::SendWorldTo(2, one.data(), one.size()) && L::SendVehicleTo(2, two.data(), two.size()) && L::SendCombatTo(2, three.data(), three.size()) &&
          L::SendCombatFrameTo(2, four.data(), four.size()));
    CHECK(L::SendCombatTo(0, Scn(9, 65).data(), 32));  // a follow message to the first guest alone
    CHECK(WaitFor([&] { return c.Count(1) == 1 && c.Count(3) == 1 && c.Count(6) == 1 && c.Count(0, "SEH1") == 1 && a.Count(6) == 1; }, 3000));
    Sleep(60);
    CHECK(b.Count(1) + b.Count(3) + b.Count(6) == 0 && a.Count(1) + a.Count(3) == 0 && c.Count(6) == 1);
    for (const Got& m : c.Take())
        if (m.ch == 0 && Is(m.b, "SEH1")) CHECK(m.b[5] == (0xFF & ~(8 | 32 | 128)));  // her beacon is masked
    CHECK(!L::SendWorldTo(3, one.data(), one.size()) && !L::SendWorldTo(9, one.data(), one.size()) && L::WorldQueuedTo(3) >= lk::kReliableWindow);
    // Falling behind: a guest who takes nothing while the host talks to everybody. 32 + 256 wait for her, the rest is missed; the others
    // get all of it; when she is back she gets what waited, then the kept messages, and only her resync epoch moves.
    (void)a.Take(), (void)b.Take(), (void)c.Take();
    const std::uint32_t rb = L::ResyncEpoch(1), rc = L::ResyncEpoch(2);
    c.Hold(true);
    constexpr unsigned kMany = 400, kWaits = lk::kReliableWindow + 256;
    for (unsigned i = 0; i < kMany; ++i) CHECK(WaitFor([&] { return SendC(Scn(9, 20000 + i)); }, 3000));
    CHECK(WaitFor([&] { return a.Count(6) == kMany && b.Count(6) == kMany; }, 8000));
    CHECK(L::CombatQueuedTo(2) == kWaits && L::ResyncEpoch(2) == rc);
    CHECK(!L::SendCombatTo(2, three.data(), three.size()));  // the caller keeps it
    c.Hold(false);
    CHECK(WaitFor([&] { return L::ResyncEpoch(2) == rc + 1; }, 10000));
    CHECK(WaitFor([&] { return L::CombatQueuedTo(2) == 0; }, 5000));
    CHECK(SendC(Scn(9, 30000)));
    CHECK(WaitFor([&] { return c.Count(6) >= kWaits + 3; }, 5000));
    {
        std::vector<Bytes> m;
        for (const Got& g : c.Take())
            if (g.ch == 6) m.push_back(g.b);
        CHECK(m.size() == kWaits + 3);
        for (std::size_t i = 0; i < kWaits && i < m.size(); ++i) CHECK(Serial(m[i]) == 20000 + i);
        if (m.size() == kWaits + 3) CHECK(m[kWaits][5] == 0 && Is(m[kWaits + 1], "BTS1") && Serial(m[kWaits + 2]) == 30000);
    }
    CHECK(L::ResyncEpoch(1) == rb && L::ResyncEpoch(0) == L::Generation());
    // A line that is away for some seconds and comes back in the same session: what the others were told meanwhile is missing there, and
    // her epoch says so. The first guest, then a further one; nobody else's epoch moves.
    for (unsigned k = 0; k < 2; ++k) {
        Guest &gone = k ? b : a, &other = k ? a : b;
        (void)gone.Take(), (void)other.Take();
        std::uint32_t was[3], gen[3];
        for (unsigned i = 0; i < 3; ++i) was[i] = L::ResyncEpoch(i), gen[i] = L::SlotGeneration(i);
        gone.Mute(true);
        CHECK(WaitFor([&] { return !L::SlotUp(k); }, 6000));
        CHECK(SendC(Scn(9, 40000 + k)));
        CHECK(WaitFor([&] { return other.Count(6, "SCN1") == 1; }, 3000));
        CHECK(L::ResyncEpoch(k) == was[k]);  // not yet: she is not there
        gone.Mute(false);
        CHECK(WaitFor([&] { return L::SlotUp(k) && L::ResyncEpoch(k) == was[k] + 1; }, 3000));
        CHECK(L::SlotGeneration(k) == gen[k]);  // the old session, no new handshake
        for (unsigned i = 0; i < 3; ++i) CHECK(i == k || L::ResyncEpoch(i) == was[i]);
        Sleep(100);
        CHECK(L::ResyncEpoch(k) == was[k] + 1);  // once
        // a line that was away with nothing said meanwhile: nothing is missing
        if (k) continue;
        gone.Mute(true);
        CHECK(WaitFor([&] { return !L::SlotUp(k); }, 6000));
        gone.Mute(false);
        CHECK(WaitFor([&] { return L::SlotUp(k); }, 3000));
        Sleep(100);
        CHECK(L::ResyncEpoch(k) == was[k] + 1);
    }
    return g_fail;
}

// The host and seven guests: everybody sees everybody else; far away players get fewer joint frames.
int RunEight() {
    const std::uint16_t port = StartHost(8);
    CHECK(L::Players() == 8 && L::Slots() == 7);
    std::vector<std::unique_ptr<Guest>> g;
    for (unsigned i = 0; i < 7; ++i) {
        g.push_back(std::make_unique<Guest>(port));
        CHECK(L::FreeSlot() && Join(*g[i], i));
    }
    CHECK(!L::FreeSlot() && L::GetInfo().peers[6].connected);
    const auto pe = std::make_unique<Guest>(port);
    Guest& extra = *pe;
    CHECK(extra.Start() && WaitFor([&] { return extra.Rejected() == lk::RejectReason::busy; }, 4000));
    CHECK(SendC(Scn(9, 5)));
    CHECK(WaitFor([&] { for (auto& x : g) if (x->Count(6) != 1) return false; return true; }, 3000));
    // Everybody at the same place but guest 7, who is 200 m away, and guest 6, 1 km. A small joint frame each time.
    W::JointFrame jf;
    jf.joint_count = 1;
    std::uint8_t jb[W::kMaxJointFrameSize];
    constexpr unsigned kRounds = 64;
    for (auto& x : g) (void)x->Take();
    for (unsigned r = 0; r <= kRounds; ++r) {
        for (unsigned i = 0; i < 7; ++i) {
            CHECK(g[i]->SendPose(r + 1, i == 6 ? 200 : i == 5 ? 1000 : 0, 0, 0));
            if (!r) continue;  // the first round only tells where everybody is
            jf.seq = r;
            jf.sender_ms = r * 33;
            const std::size_t n = W::EncodeJoints(jf, jb, sizeof(jb));
            CHECK(n && g[i]->SendFrame(Bytes(jb, jb + n)));
        }
        Sleep(r ? 5 : 100);
    }
    Sleep(300);
    for (unsigned i = 0; i < 7; ++i) {
        unsigned poses[8] = {}, joints[8] = {};
        for (const Got& m : g[i]->Take())
            if (m.ch >= kRelayedCh && m.ch < kRelayedCh + 8) ++(Is(m.b, "STJ1") ? joints : poses)[m.ch - kRelayedCh];
        for (unsigned o = 0; o < 8; ++o) {
            if (o == 0 || o == i + 1) {
                CHECK(poses[o] == 0 && joints[o] == 0);
                continue;
            }
            CHECK(poses[o] == kRounds + 1);  // poses always
            const unsigned from = o - 1;
            const unsigned want = i == 5 || from == 5 ? kRounds / 16 : i == 6 || from == 6 ? kRounds / 4 : kRounds;
            CHECK(joints[o] == want);
        }
    }
    for (unsigned p = 2; p < 8; ++p) CHECK(L::GetExtraInfo(p).poses == kRounds + 1 && L::GetExtraInfo(p).joints == kRounds && L::GetExtraInfo(p).joint_period_ms == 33);
    CHECK(L::FirstExtra() == 2);
    // A guest in the middle leaves: her place is free, nobody else notices.
    g[3]->Leave();
    CHECK(WaitFor([] { return !L::SlotUp(3) && L::FreeSlot(); }, 3000));
    for (unsigned s = 0; s < 7; ++s) CHECK(L::SlotUp(s) == (s != 3));
    return g_fail;
}
}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "two";
    const bool print = argc > 2 && std::strcmp(argv[2], "--print") == 0;
    if (argc > 2 && std::strcmp(argv[2], "--log") == 0) st::LogToStdout(true);
    if (mode == "two") RunTwo(print);
    else if (mode == "three") RunThree();
    else if (mode == "open") RunOpen();
    else if (mode == "eight") RunEight();
    else return 2;
    L::Shutdown();
    Sleep(50);
    if (!print) std::printf("link_star_tests %s: %d checks, %d failures\n", mode.c_str(), g_checks, g_fail);
    return g_fail ? 1 : 0;
}
