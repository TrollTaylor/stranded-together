// More than two players: the real link (native/mod/link.cpp, over loopback UDP) as a host with fake guests made of the net
// library's sessions. link.cpp is one host per process, so each scenario is a run of its own (CMakeLists.txt):
//   two    max_players 2: the two-player path. The ordered application messages of every channel, both ways, are compared with
//          a transcript recorded from the link before the further guests got queues of their own (v1.0.18): the messages, not
//          the datagrams, because acknowledgement timing and retransmissions change those from run to run.
//   three  max_players 3, eight  max_players 8: the further guests.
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
    bool on_ = false, hold_ = false;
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
}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "two";
    const bool print = argc > 2 && std::strcmp(argv[2], "--print") == 0;
    if (argc > 2 && std::strcmp(argv[2], "--log") == 0) st::LogToStdout(true);
    if (mode == "two") RunTwo(print);
    else return 2;
    L::Shutdown();
    Sleep(50);
    if (!print) std::printf("link_star_tests %s: %d checks, %d failures\n", mode.c_str(), g_checks, g_fail);
    return g_fail ? 1 : 0;
}
