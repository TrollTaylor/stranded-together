#include "fake_guest.hpp"

#include <bcrypt.h>

#include <algorithm>
#include <cstdarg>

#include "enemy_wire.hpp"
#include "ledger_rules.hpp"
#include "scene_rules.hpp"
#include "world_wire.hpp"

namespace lk = stcoop::link;
namespace lab = stcoop::lab;

namespace st::fake {
namespace {
constexpr std::size_t kInMax = 8192;  // what may wait for Tick; more is counted and dropped (a caller that does not tick)

struct Lock {
    explicit Lock(SRWLOCK& l) : l_(l) { AcquireSRWLockExclusive(&l_); }
    ~Lock() { ReleaseSRWLockExclusive(&l_); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    SRWLOCK& l_;
};
}  // namespace

FakeGuest::FakeGuest(const Options& o, unsigned n, std::uint32_t host_addr, std::uint16_t host_port, std::uint16_t port, const char (&secret)[lk::kSecretChars])
    : o_(o), n_(n), host_{host_addr, host_port}, port_(port), name_(NameOf(o, n)), body_id_(BodyOf(o, n)) {
    std::memcpy(secret_, secret, sizeof(secret_));
    Random(nullptr, reinterpret_cast<std::uint8_t*>(&nonce_), sizeof(nonce_));
    nonce_ |= 1u;
}

void FakeGuest::Say(const char* fmt, ...) {
    char b[700];
    va_list va;
    va_start(va, fmt);
    std::vsnprintf(b, sizeof(b), fmt, va);
    va_end(va);
    std::printf("[fake %u] %s\n", n_, b);
    std::fflush(stdout);
}

// ---------------------------------------------------------------- the session
bool FakeGuest::SendTo(void* ctx, const lab::Endpoint& to, const std::uint8_t* d, std::size_t n) noexcept {
    const lab::WireChunk c{d, n};
    return static_cast<FakeGuest*>(ctx)->sock_->transmit_to(to, &c, 1, true);
}
bool FakeGuest::Random(void*, std::uint8_t* out, std::size_t n) noexcept {
    return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, out, static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}
void FakeGuest::OnDatagram(void* ctx, const std::uint8_t* d, std::size_t n, const lab::Endpoint& from) noexcept { static_cast<FakeGuest*>(ctx)->Datagram(d, n, from); }
void FakeGuest::OnIdle(void* ctx) noexcept { static_cast<FakeGuest*>(ctx)->Idle(); }

void FakeGuest::Begin() {
    lk::SessionConfig c{};
    c.role = lk::Role::guest;
    c.play = true;
    c.exact_filter = false;
    c.peer = host_;
    std::strncpy(c.build, ST_BUILD_ID, lk::kBuildSize);
    lk::DerivePsk(secret_, c.psk);
    for (auto& t : tx_) t.Reset();
    for (auto& r : rx_) r.Reset();
    seal_.Stop();
    s_.Start(c, lk::SessionIo{this, &SendTo, &Random}, GetTickCount64());
    on_ = true;
}

bool FakeGuest::Start() {
    if (!sock_) {
        sock_ = std::make_unique<lab::UdpTransport>();
        lab::TransportConfig t{};
        t.listen_port = port_;
        t.allow_ephemeral = port_ == 0;
        t.bind_address = host_.address == 0x7F000001 ? 0x7F000001 : 0;
        t.peer_address = host_.address;
        t.peer_port = host_.port;
        t.idle_interval_ms = 10;
        lab::DatagramSink sink{};
        sink.on_datagram = &OnDatagram;
        sink.on_idle = &OnIdle;
        sink.ctx = this;
        if (!sock_->start(t, sink)) {
            sock_.reset();
            return false;
        }
    }
    Lock l(lock_);
    Begin();
    return true;
}
void FakeGuest::Leave() {
    Lock l(lock_);
    if (!on_) return;
    lk::BodyWriter w(body_, sizeof(body_));
    if (s_.CanSendData() && w.Add(lk::MsgType::close, nullptr, 0)) s_.SendData(body_, w.size(), GetTickCount64());
    on_ = false;
    s_.Stop();
}
void FakeGuest::Close() {
    Leave();
    if (sock_) sock_->stop();
    sock_.reset();
}
bool FakeGuest::Connected() {
    Lock l(lock_);
    return on_ && s_.state() == lk::LinkState::connected;
}

void FakeGuest::Push(In&& in) {
    if (in_.size() >= kInMax) return void(++dropped_);
    in_.push_back(std::move(in));
}

void FakeGuest::Datagram(const std::uint8_t* data, std::size_t size, const lab::Endpoint& from) {
    const std::uint64_t now = GetTickCount64();
    Lock l(lock_);
    if (!on_) return;
    const lk::Delivery d = s_.OnDatagram(data, size, from, now);
    if (d.new_session) {
        for (auto& t : tx_) t.Reset();
        for (auto& r : rx_) r.Reset();
        seal_.Stop();
        in_.clear();  // of the session before
        ++session_no_;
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
            if (m.type == static_cast<std::uint8_t>(lk::MsgType::frame)) Push(In{0, 0, now, {m.data, m.data + m.size}});
            else if (lk::DecodeRelayed(m, rm)) Push(In{0, rm.origin, now, {rm.frame, rm.frame + rm.size}});
            else if (m.type == static_cast<std::uint8_t>(lk::MsgType::reliable) && lk::DecodeReliable(m, rel) && rel.channel < lk::kReliableChannels)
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
            if (ch != lk::kSaveChannel) Push(In{ch, 0, now, {buf, buf + n}});
            else if (seal_.Open(buf, n, plain, sizeof(plain), pn) == lk::OpenResult::ok) Push(In{ch, 0, now, {plain, plain + pn}});
            else trouble_ = "a save message that does not open";
        }
}

void FakeGuest::Idle() {
    const std::uint64_t now = GetTickCount64();
    Lock l(lock_);
    if (!on_) return;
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
    while (s_.PopEvent(e))
        if (e.kind == lk::EventKind::rejected) trouble_ = std::string("refused by the host: ") + lk::RejectReasonName(s_.reject_reason());
}

// ---------------------------------------------------------------- sending
bool FakeGuest::SendFrames(const std::vector<std::vector<std::uint8_t>>& frames) {
    Lock l(lock_);
    if (!on_ || !s_.CanSendData()) return false;
    const std::uint64_t now = GetTickCount64();
    lk::BodyWriter w(body_, sizeof(body_));
    bool ok = true;
    for (const auto& f : frames) {
        if (w.Add(lk::MsgType::frame, f.data(), f.size())) continue;
        if (w.size()) ok = s_.SendData(body_, w.size(), now) && ok;  // full: the rest in the next one
        w = lk::BodyWriter(body_, sizeof(body_));
        ok = w.Add(lk::MsgType::frame, f.data(), f.size()) && ok;
    }
    return (!w.size() || s_.SendData(body_, w.size(), now)) && ok;
}
bool FakeGuest::SendReliable(unsigned ch, const std::uint8_t* d, std::size_t n) {
    Lock l(lock_);
    if (!on_ || !n || !s_.CanSendData() || ch == 0 || ch >= lk::kReliableChannels) return false;
    if (ch != lk::kSaveChannel) return tx_[ch].Queue(d, n, lk::ReliableMode::append) == lk::ReliableResult::queued;
    std::uint8_t sealed[lk::kMaxReliableMessage];
    if (tx_[ch].queued() >= lk::kReliableWindow) return false;  // before Seal: its counter must not skip
    const std::size_t s = seal_.Seal(d, n, sealed, sizeof(sealed));
    return s && tx_[ch].Queue(sealed, s, lk::ReliableMode::append) == lk::ReliableResult::queued;
}

// ---------------------------------------------------------------- what arrives
void FakeGuest::Take(const In& in, std::uint64_t now) {
    const std::uint8_t* const d = in.b.data();
    const std::size_t n = in.b.size();
    if (in.ch) report_.Message(in.ch, d, n);
    if (in.ch == lk::kSaveChannel) return TakeSave(in, now);
    if (in.ch) {
        FunRule r;
        if (ReadFunRule(d, n, &r)) {
            if (!have_rule_ || r.epoch != rule_.epoch) Say("the host's Fun rule: modes 0x%X, epoch %08X, rope %u m", r.modes, r.epoch, r.rope_m);
            rule_ = r, have_rule_ = true;
        } else if (n >= 16 && std::memcmp(d, "SCB1", 4) == 0) {
            guids_fp_ = Get32(d + 8);  // the world both games share: a hit without it is refused
        } else if (n >= wwire::kHeaderSize && std::memcmp(d, "SWS1", 4) == 0) {
            wwire::Header h;
            if (wwire::ReadHeader(d, n, &h)) host_world_ = h.host_world;
        }
        return;
    }
    report_.Frame(in.origin, d, n, in.ms);
    if (in.origin || n < 4 || d[0] != 'S') return;
    wire::Pose p;
    if (wire::DecodePose(d, n, p)) {
        if (!(p.flags & wire::kPoseValid) || (p.flags & wire::kPoseHidden)) return;
        host_pose_ = p;
        have_host_ = true;
        trail_.Add(p.x, p.y, p.z);
        return;
    }
    if (o_.joints && d[2] == 'J') {
        if (wire::DecodeJoints(d, n, host_joints_)) have_joints_ = true;
        return;
    }
    if (!o_.gear || gear_out_.size() >= 32) return;
    if (d[2] == 'C') {
        static wire::GearFrame g;
        std::uint8_t out[wire::kMaxGearWireSize];
        if (!wire::DecodeGear(d, n, g)) return;
        g.seq = ++gear_seq_;
        if (const std::size_t k = wire::EncodeGear(g, out, sizeof(out))) gear_out_.push_back({out, out + k});
    } else if (d[2] == 'R' || d[2] == 'V') {
        gear_out_.push_back(in.b);
    }
}

void FakeGuest::TakeSave(const In& in, std::uint64_t now) {
    stx::Message m;
    if (!o_.world || !stx::Decode(in.b.data(), in.b.size(), m)) return;
    if (m.h.kind == stx::Kind::state || m.h.kind == stx::Kind::offer) {
        // The same game as the host's, whatever that is: this fake only keeps the bytes.
        const stx::GameVersion& v = m.h.kind == stx::Kind::state ? m.state.version : m.offer.version;
        if (!saw_host_state_ || !stx::SameVersion(v, version_)) next_version_ms_ = 0;
        version_ = v;
        save_.SetLocalVersion(v);
        if (!saw_host_state_) next_gstate_ms_ = 0;
        saw_host_state_ = true;
    }
    if (m.h.kind == stx::Kind::offer) Say("the host offers %s (load #%u, %u bytes, %s)", m.offer.slot_name, m.offer.load_counter, m.offer.size, stx::ReasonName(m.offer.reason));
    save_.OnMessage(m);
    std::vector<std::uint8_t> bytes;
    stx::Offer offer;
    if (save_.TakeComplete(bytes, offer)) {
        Say("the host's save is here: %zu bytes, sha256 %s, not written anywhere; 'loading' for %.1f s", bytes.size(), stx::ShaHex(offer.sha).substr(0, 8).c_str(), o_.load_s);
        load_done_ms_ = now + static_cast<std::uint64_t>(o_.load_s * 1000.0) + 1;
    }
}

void FakeGuest::SaveTick(std::uint64_t now) {
    if (!o_.world || !saw_host_state_) return;
    if (load_done_ms_ && now >= load_done_ms_) {
        load_done_ms_ = 0;
        save_.LoadDone(stx::ResultCode::ok);
        ++saves_loaded_;
        Say("in the host's world (load #%u)", save_.Status().loaded_load_counter);
    }
    std::uint8_t buf[stx::kMaxMessage];
    std::size_t n = 0;
    while ((n = save_.Build(buf, sizeof(buf))) != 0 && SendReliable(lk::kSaveChannel, buf, n)) save_.Advance();
    const stx::GState g = save_.Status();
    if (now >= next_gstate_ms_ || g.phase != told_phase_ || g.loaded_load_counter != told_load_) {
        n = stx::EncodeGState(g, buf, sizeof(buf));
        if (n && SendReliable(lk::kSaveChannel, buf, n)) next_gstate_ms_ = now + 1000, told_phase_ = g.phase, told_load_ = g.loaded_load_counter;
    }
    if (now >= next_version_ms_) {
        stx::State v;
        v.version = version_;
        n = stx::EncodeState(v, buf, sizeof(buf));
        if (n && SendReliable(lk::kSaveChannel, buf, n)) next_version_ms_ = now + 5000;
    }
}

// ---------------------------------------------------------------- his body
void FakeGuest::PoseTick(std::uint64_t now) {
    // In the world: the host's save is loaded. A host who has none to give (no host-held save) says no state: then at once.
    const bool world = !o_.world || (saw_host_state_ ? save_.Status().phase == stx::GuestPhase::world : now - session_ms_ >= 3000);
    if (world && !in_world_) world_ms_ = now;
    in_world_ = world;
    const bool hidden = !world || now < hide_until_;
    if (hidden) {
        if (!placed_ || now < next_hidden_ms_) return;  // never seen yet: nothing to hide
        next_hidden_ms_ = now + 500;
        wire::Pose p;
        p.seq = ++seq_;
        p.sender_ms = static_cast<std::uint32_t>(now);
        p.flags = wire::kPoseHidden;
        std::uint8_t f[wire::kPoseFrameSize];
        if (const std::size_t n = wire::EncodePose(p, f)) SendFrames({{f, f + n}});
        return;
    }
    if (!have_host_) return;
    if (o_.path.path == Path::follow) {
        trail_.At(o_.path.gap_m * n_, &at_);
        at_.speed = host_pose_.speed;
    } else {
        at_ = PlaceAt(o_.path, n_ - 1, o_.of, static_cast<double>(now - t0_) / 1000.0, host_pose_.x, host_pose_.y, host_pose_.z);
    }
    placed_ = true;
    wire::Pose p;
    p.seq = ++seq_;
    p.sender_ms = static_cast<std::uint32_t>(now);
    p.flags = wire::kPoseValid;
    p.x = at_.x, p.y = at_.y, p.z = at_.z;
    p.rot = Facing(at_.heading);
    p.speed = static_cast<float>(at_.speed);
    std::vector<std::vector<std::uint8_t>> out;
    std::uint8_t f[wire::kPoseFrameSize];
    if (const std::size_t n = wire::EncodePose(p, f)) out.push_back({f, f + n});
    const bool joints = have_joints_;
    if (joints) {
        host_joints_.seq = p.seq;
        host_joints_.sender_ms = p.sender_ms;
        host_joints_.body_id = body_id_;
        std::uint8_t j[wire::kMaxJointFrameSize];
        if (const std::size_t n = wire::EncodeJoints(host_joints_, j, sizeof(j))) out.push_back({j, j + n});
    }
    if (now >= next_name_ms_) {
        next_name_ms_ = now + 2000;
        wire::NameFrame nf;
        nf.len = static_cast<std::uint8_t>(wire::SanitizeName(name_.data(), name_.size(), nf.name, sizeof(nf.name)));
        std::uint8_t b[wire::kMaxNameFrameSize];
        if (const std::size_t n = wire::EncodeName(nf, b, sizeof(b))) out.push_back({b, b + n});
    }
    if (SendFrames(out)) ++tx_poses_, tx_joints_ += joints ? 1 : 0;
    if (!gear_out_.empty()) {
        SendFrames(gear_out_);
        gear_out_.clear();
    }
}

void FakeGuest::FunTick(std::uint64_t now) {
    if (o_.fun == Effort::off || !have_rule_ || !rule_.modes || !in_world_ || !placed_ || now < hide_until_) return;
    const bool event = now < event_until_;
    const double t = static_cast<double>(now), every = event ? (std::min)(100.0, FunPeriodMs(rule_)) : FunPeriodMs(rule_);
    if (t < next_fun_ms_) return;
    next_fun_ms_ = t - next_fun_ms_ > every ? t + every : next_fun_ms_ + every;
    FunState s;
    s.seq = ++fun_seq_;
    s.effort = o_.fun;
    s.pull = PullOf(o_.fun, o_.mass);
    const double dx = at_.x - host_pose_.x, dy = at_.y - host_pose_.y, dz = at_.z - host_pose_.z;
    s.gap_m = std::sqrt(dx * dx + dy * dy + dz * dz);
    std::uint8_t f[kStfHeader + kStfEvent];
    const std::size_t n = EncodeStf(s, rule_, event ? &event_ : nullptr, f);
    if (n && SendFrames({{f, f + n}})) ++tx_fun_;
}

// ---------------------------------------------------------------- his script
bool FakeGuest::WorldHello(std::uint64_t) {
    wwire::Header h;
    h.host_world = host_world_;
    wwire::Hello b;
    b.on = 1, b.parts = 7, b.ready = 1, b.world = 1, b.sender = nonce_;
    std::uint8_t m[wwire::kMaxMessage];
    h.type = static_cast<std::uint8_t>(wwire::Msg::hello);
    h.seq = ++sws_seq_;
    bool ok = SendReliable(1, m, wwire::EncodeHello(h, b, m, sizeof(m)));
    wwire::SnapReq r;
    r.guest_world = 1;
    h.type = static_cast<std::uint8_t>(wwire::Msg::snap_req);
    h.seq = ++sws_seq_;
    ok = SendReliable(1, m, wwire::EncodeSnapReq(h, r, m, sizeof(m))) && ok;
    said_world_hello_ = ok;
    return ok;
}

void FakeGuest::Do(const Action& a, std::uint64_t now) {
    bool ok = false;
    std::string note;
    double v[3] = {};
    const auto num = [&](std::size_t i, double lo, double hi) { return i < a.args.size() && Number(a.args[i], lo, hi, &v[i]); };
    std::uint8_t m[lk::kMaxReliableMessage];
    if (a.verb == "hello") {
        ok = WorldHello(now);
    } else if (a.verb == "build") {
        if (num(0, 0, 45) && (a.args.size() == 1 || (num(1, -50, 50) && num(2, -50, 50))) && placed_ && (said_world_hello_ || WorldHello(now))) {
            wwire::Header h;
            h.type = static_cast<std::uint8_t>(wwire::Msg::gbuild);
            h.host_world = host_world_;
            h.seq = ++sws_seq_;
            wwire::GBuild b;
            b.req.nonce = nonce_;
            b.req.n = ++req_n_;
            b.body[0] = at_.x, b.body[1] = at_.y, b.body[2] = at_.z;
            std::uint8_t info[wwire::kInfoSize] = {};
            info[0] = static_cast<std::uint8_t>(v[0]);
            const double pos[3] = {at_.x + v[1], at_.y + v[2], at_.z};
            const float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            std::memcpy(info + 0x08, pos, sizeof(pos));
            std::memcpy(info + 0x20, rot, sizeof(rot));
            // the placement check's snapped transform: the same place
            std::memcpy(info + 0x680, pos, sizeof(pos));
            std::memcpy(info + 0x698, rot, sizeof(rot));
            wwire::RecordFromInfo(info, &b.rec);
            ok = SendReliable(1, m, wwire::EncodeGBuild(h, b, m, sizeof(m)));
            char t[96];
            std::snprintf(t, sizeof(t), "type %.0f at (%.1f, %.1f, %.1f), request %08X:%u", v[0], pos[0], pos[1], pos[2], b.req.nonce, b.req.n);
            note = t;
        }
    } else if (a.verb == "spend") {
        if (num(0, 0, ledgerrules::kRes - 1) && num(1, 1, ledgerrules::kMaxAmount)) {
            ledgerrules::Spend s;
            s.nonce = nonce_, s.seq = ++spend_seq_, s.kind = ledgerrules::Kind::contribution;
            s.a[static_cast<int>(v[0])] = static_cast<std::int32_t>(v[1]);
            ok = SendReliable(6, m, ledgerrules::EncodeSpend(s, m, sizeof(m)));
            note = std::string(ledgerrules::ResName(static_cast<int>(v[0]))) + ", spend " + std::to_string(s.seq);
        }
    } else if (a.verb == "hit") {
        char* end = nullptr;
        const unsigned long key = std::strtoul(a.args[0].c_str(), &end, 16);
        if (key && end && !*end && num(1, 0, 10000)) {
            ewire::ScbHeader h;
            h.type = ewire::kScbHit, h.n = 1, h.guids_fp = guids_fp_, h.seq = ++scb_seq_;
            ewire::Hit t;
            t.key = static_cast<std::uint32_t>(key), t.hit_seq = ++hit_seq_, t.attack = 1, t.kind = ewire::kKindTest, t.flags = ewire::kHitAttackerSam;
            t.amount = static_cast<float>(v[1]), t.t_ms = static_cast<std::uint32_t>(now), t.her_dist_m = 5.0f;
            ok = SendReliable(6, m, ewire::EncodeHits(h, &t, 1, m, sizeof(m)));
            note = guids_fp_ ? "" : "the host has not said which world: he will refuse it";
        }
    } else if (a.verb == "hide") {
        if (num(0, 0, 3600)) ok = true, hide_until_ = now + static_cast<std::uint64_t>(v[0] * 1000.0), next_hidden_ms_ = 0;
    } else if (a.verb == "leave") {
        Leave();
        ok = true;
    } else if (a.verb == "vanish") {
        Lock l(lock_);
        on_ = false;
        s_.Stop();
        ok = true;
    } else if (a.verb == "join") {
        Lock l(lock_);
        if (!on_) Begin();
        ok = true;
    } else if (a.verb == "body") {
        const std::uint8_t id = BodyId(a.args[0]);
        if (id) ok = true, body_id_ = id;
    } else if (a.verb == "name") {
        name_.clear();
        for (const std::string& w : a.args) name_ += (name_.empty() ? "" : " ") + w;
        next_name_ms_ = 0;
        ok = true;
    } else if (a.verb == "path") {
        ok = ParsePath(a.args[0], &o_.path.path);
        t0_ = now;
    } else if (a.verb == "fun") {
        ok = ParseEffort(a.args[0], &o_.fun);
    } else if (a.verb == "bonk" || a.verb == "pain") {
        const bool bonk = a.verb == "bonk";
        if (num(0, bonk ? 0 : 1, bonk ? kMaxFakes : 100)) {
            event_ = FunEvent{};
            event_.id = event_id_ = static_cast<std::uint16_t>(event_id_ == 0xFFFF ? 1 : event_id_ + 1);
            event_.kind = bonk ? 1 : 2;
            if (bonk) {
                event_.target = static_cast<std::uint8_t>(v[0]);
                event_.a[0] = static_cast<std::int16_t>(std::lround(std::cos(at_.heading) * 100.0));
                event_.a[1] = static_cast<std::int16_t>(std::lround(std::sin(at_.heading) * 100.0));
            } else {
                event_.arg = static_cast<std::uint32_t>(v[0] * 100.0 + 0.5);
            }
            event_until_ = now + 2000;  // sent again and again for 2 s, as a real game does
            if (o_.fun == Effort::off) o_.fun = Effort::stand;
            ok = have_rule_;
            if (!ok) note = "the host has sent no Fun rule";
        }
    } else if (a.verb == "raw") {
        std::vector<std::uint8_t> b;
        if (num(0, 0, 6) && ParseHex(a.args[1], &b)) ok = v[0] == 0 ? SendFrames({b}) : SendReliable(static_cast<unsigned>(v[0]), b.data(), b.size());
    }
    Say("%s -> %s%s%s", a.text.c_str(), ok ? "done" : "NOT done", note.empty() ? "" : ": ", note.c_str());
}

// ----------------------------------------------------------------
void FakeGuest::Tick(std::uint64_t now) {
    if (!t0_) t0_ = report_ms_ = session_ms_ = now;
    std::vector<In> in;
    std::uint32_t session = 0;
    std::string trouble;
    bool up = false;
    {
        Lock l(lock_);
        in.swap(in_);
        session = session_no_;
        trouble.swap(trouble_);
        up = on_ && s_.state() == lk::LinkState::connected;
    }
    if (!trouble.empty()) Say("%s", trouble.c_str());
    if (session != seen_session_) {
        seen_session_ = session;
        session_ms_ = now;
        save_.NewSession();
        saw_host_state_ = said_hello_ = said_world_hello_ = have_rule_ = false;
        next_gstate_ms_ = next_version_ms_ = next_name_ms_ = 0;
        report_.Restart();
        Say("connected (link session %u) as '%s', %s", session, name_.c_str(), BodyKey(body_id_));
    }
    for (const In& i : in) Take(i, now);
    if (!up) return;
    if (!said_hello_) {
        // A guest without any of the optional parts: the host sends her what everybody gets, and waits for no answer.
        namespace R = scenerules;
        std::uint8_t b[R::kScnMax];
        R::HelloMsg h;
        h.role = 2;
        said_hello_ = SendReliable(6, b, R::EncodeHello(++scn_seq_, h, b, sizeof(b))) && SendReliable(6, b, R::EncodeCaps(++scn_seq_, 0, b, sizeof(b))) &&
                      SendReliable(6, b, R::EncodeCaps3(++scn_seq_, 0, b, sizeof(b)));
    }
    SaveTick(now);
    PoseTick(now);
    FunTick(now);
    while (Playing() && script_at_ < o_.script.size()) {
        const Action& a = o_.script[script_at_];
        if (a.who == 0 || a.who == n_) {
            if (static_cast<double>(now - world_ms_) < a.at_s * 1000.0) break;
            Do(a, now);
        }
        ++script_at_;
    }
}

std::string FakeGuest::StatusLine(double seconds, std::uint64_t now) {
    const char* state = "";
    std::uint32_t rtt = 0;
    {
        Lock l(lock_);
        state = on_ ? lk::LinkStateName(s_.state()) : "gone";
        rtt = s_.rtt().srtt_ms();
    }
    const double dx = at_.x - host_pose_.x, dy = at_.y - host_pose_.y, dz = at_.z - host_pose_.z;
    const double k = seconds > 0.01 ? 1.0 / seconds : 1.0;
    char b[400];
    std::snprintf(b, sizeof(b), "[fake %u] '%s' %s link %s rtt %u ms, %s, at (%.1f, %.1f, %.1f), %.1f m from the host; sends %.0f/%.0f fun %llu dropped %llu; hears ", n_, name_.c_str(),
                  BodyKey(body_id_), state, rtt, !in_world_ ? "not in the world" : placed_ ? "in the world" : "in the world, the host not seen yet", at_.x, at_.y, at_.z,
                  placed_ ? std::sqrt(dx * dx + dy * dy + dz * dz) : 0.0, static_cast<double>(tx_poses_ - last_line_poses_) * k, static_cast<double>(tx_joints_ - last_line_joints_) * k,
                  static_cast<unsigned long long>(tx_fun_), static_cast<unsigned long long>(dropped_));
    last_line_poses_ = tx_poses_, last_line_joints_ = tx_joints_;
    return b + report_.Line(seconds, now);
}

}  // namespace st::fake
