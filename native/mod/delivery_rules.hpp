// Round 43 (M9 G67 + G74, docs/coop-session.md "Deliveries"): her delivery of the host's order cargo completed in HIS world, the
// pure part.
//
// The guest carries a proxy of one of the host's pieces (the hand-over, handover_rules.hpp, G69). When her terminal's delivery
// evaluation (the game's 0x1433B28E0) would consume that proxy, delivery.cpp's detour takes the proxy's order entry out of that
// delivery (nothing of hers is consumed, her order does not complete in her sandbox) and sends the host a delivery request (BAG1
// type 6) with an id of hers. The host checks it (his hold of that piece, carried by her; the same NameCode; his order running),
// then delivers HIS piece (it still lies where he put it) through the game's own terminal path (the terminal's request builder 0x1433BD3B0,
// the evaluation 0x1433B28E0, the post 0x1433B5ED0 that deletes the delivered piece; the order's success comes through the game's
// own delivery queue) and answers (BAG1 type 7). Exactly once per delivery id: the host's ledger answers a resend from its record,
// never runs it again; his hold of the piece ends at the delivery (no second delivery of that sid). Unit-tested in
// tests/delivery_rules_tests.cpp. No game.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "world_cargo_rules.hpp"

namespace st::dlvrules {

inline constexpr std::uint8_t kTypeReq = 6, kTypeAns = 7;
inline constexpr std::size_t kReqSize = 32, kAnsSize = 28;
inline constexpr unsigned kLedger = 32;        // the host's delivery ids remembered (answers to resends)
inline constexpr unsigned kMaxPending = 8;     // her deliveries waiting for the host's answer (r15 B3: 4 -> 8)
inline constexpr double kResendMs = 2000.0;    // her request again while no answer came
inline constexpr double kAskMs = 5000.0;       // ... and while the host said "accepted" (his final answer is in his ledger)
inline constexpr double kGiveUpMs = 120000.0;  // no answer at all in this long (link time only): she stops asking, nothing changes
                                               // (r15 B3, F11: only before "accepted"; an accepted delivery is the host's to end)
inline constexpr double kJobMs = 120000.0;     // r15 B3 (F11): the host drops a job his game did not run in this long (answered failed)
inline constexpr double kWatchMs = 20000.0;    // the host watches his order this long after his game took the piece
inline constexpr std::uint8_t kOrderCompleted = 4;  // DSMissionInfo +0x2A (story_rules.hpp kOrderCompleted)

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { on = 0, off_solo, off_switch, off_host_save, off_handover };
inline Gate GateOf(int role, bool host_save, bool delivery, bool handover_on) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (!delivery) return Gate::off_switch;
    if (!host_save) return Gate::off_host_save;
    if (!handover_on) return Gate::off_handover;
    return Gate::on;
}
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (solo)";
        case Gate::off_switch: return "off (delivery=0)";
        case Gate::off_host_save: return "off (host_save=0: each game plays its own save)";
        case Gate::off_handover: return "off (the hand-over is off: she carries no piece of his)";
    }
    return "?";
}

// ---------------------------------------------------------------- verdicts
enum class Verdict : std::uint8_t { accepted = 1, completed, delivered, refused, failed };
inline const char* VerdictText(Verdict v) noexcept {
    switch (v) {
        case Verdict::accepted: return "accepted (his game delivers it now)";
        case Verdict::completed: return "completed (his game took the piece, his order is completed)";
        case Verdict::delivered: return "delivered (his game took the piece; his order is not completed yet)";
        case Verdict::refused: return "refused (nothing changed)";
        case Verdict::failed: return "failed (his game did not take the piece; nothing changed)";
    }
    return "?";
}
// Final: the guest's delivery is over (completed / delivered: her proxy leaves her; refused / failed: she keeps it).
inline bool Final(Verdict v) noexcept { return v != Verdict::accepted; }
inline bool Consumed(Verdict v) noexcept { return v == Verdict::completed || v == Verdict::delivered; }

enum class Why : std::uint8_t {
    ok = 0,
    gate_off,
    not_ready,
    busy,
    no_hold,
    not_carried,
    wrong_code,
    not_order,
    piece_gone,
    order_done,
    order_not_running,
    no_point,
    not_deliverable,
    not_taken,
    fault,
    watch_timeout,
    not_terminal,  // the order's destination is not a delivery point (a story order whose cargo a scene of its own takes)
    wants_more,    // the order's delivery wants more pieces than hers (his own of that order are never delivered for him)
    cargo_elsewhere,  // pieces of that order lie elsewhere in his world (the order's completion would delete them: never lost)
    // round 43 review fixes
    dev_on_real_save,  // a dev request (no terminal of hers) while the host's game plays his real save or his dev tools are off
    wrong_point,       // her terminal's point is not his order's delivery point
    wrong_order,       // her terminal's entry is another order than the one his piece belongs to
    // r15 B3 (DLV2 answers only: an older guest never gets these)
    carries_rest,      // his Sam carries pieces of that order and is not at its delivery point (30 m)
    job_timeout,       // his game did not run the delivery in 120 s (his own delivery held the terminal's lists)
    kind_off,          // a DLV2 kind this host does not run (lost cargo mode 1, her relayed order: not built)
};
inline constexpr Why kWhyLast = Why::wrong_order;  // the last why DLV1 carries (an older guest drops an answer past its own last)
inline constexpr Why kWhyLast2 = Why::kind_off;    // r15 B3: the last why DLV2 carries
inline const char* WhyText(Why w) noexcept {
    switch (w) {
        case Why::ok: return "ok";
        case Why::gate_off: return "the host's delivery is off";
        case Why::not_ready: return "the host is not in his world";
        case Why::busy: return "the host's game is delivering another piece (asked again)";
        case Why::no_hold: return "no hand-over of that piece is open on the host";
        case Why::not_carried: return "her proxy of that piece is not made yet";
        case Why::wrong_code: return "the piece's NameCode is not the host's";
        case Why::not_order: return "the host's piece has no order";
        case Why::piece_gone: return "the host's piece is not where he put it";
        case Why::order_done: return "the host's order is completed already";
        case Why::order_not_running: return "the host's order is not running";
        case Why::no_point: return "the order's delivery point was not read";
        case Why::not_deliverable: return "the host's game does not take that piece for its order here";
        case Why::not_taken: return "the host's game evaluated the delivery but did not take the piece";
        case Why::fault: return "the host's game faulted (caught)";
        case Why::watch_timeout: return "the host's order did not report completed in 20 s";
        case Why::not_terminal: return "the host's order is not delivered at a terminal (a story scene of its own takes its cargo)";
        case Why::wants_more: return "the host's order wants more pieces in one delivery than she brings (his other pieces are not delivered for him)";
        case Why::cargo_elsewhere: return "more of the host's order cargo is elsewhere in his world (the order's completion would delete it): not delivered";
        case Why::dev_on_real_save: return "a dev delivery is refused by the host: his game plays his real save or his dev tools are off";
        case Why::wrong_point: return "her terminal is not the host's order's delivery point";
        case Why::wrong_order: return "her terminal's delivery is for another order than the host's piece";
        case Why::carries_rest: return "the host's Sam carries more of that order's cargo away from its delivery point (deliver it together at the terminal)";
        case Why::job_timeout: return "the host's game did not run the delivery in 120 s (its own delivery held the terminal)";
        case Why::kind_off: return "the host does not run that kind of delivery";
    }
    return "?";
}
// A refusal she asks again for (the host's game is busy or not in the world yet).
inline bool Retry(Why w) noexcept { return w == Why::busy || w == Why::not_ready; }

// ---------------------------------------------------------------- the wire (BAG1 types 6 / 7)
struct Req {
    std::uint8_t flags = 0;  // kReqDev: a dev op's request (no terminal of hers)
    std::uint32_t dlv = 0;
    std::uint16_t sid = 0, her_slot = 0xFFFF;
    std::uint32_t code = 0, order = 0, point = 0xFFFFFFFFu;
    std::uint8_t life = 0xFF, coat = 0xFF, attempt = 1;
};
inline constexpr std::uint8_t kReqDev = 1;
struct Ans {
    Verdict verdict = Verdict::refused;
    Why why = Why::ok;
    std::uint32_t dlv = 0;
    std::uint16_t sid = 0;
    std::uint32_t code = 0, order = 0;
    std::uint8_t ostate = 0;
};

namespace detail = wcargorules::detail;
inline std::size_t EncodeReq(const Req& r, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kReqSize || r.dlv == 0 || r.sid == 0 || r.code == 0 || (r.flags & ~kReqDev)) return 0;
    std::size_t at = 0;
    out[0] = 'B', out[1] = 'A', out[2] = 'G', out[3] = '1';
    at = 4;
    detail::P8(out, at, wcargorules::kVersion), detail::P8(out, at, kTypeReq), detail::P8(out, at, r.flags), detail::P8(out, at, r.attempt);
    detail::P32(out, at, r.dlv), detail::P16(out, at, r.sid), detail::P16(out, at, r.her_slot), detail::P32(out, at, r.code);
    detail::P32(out, at, r.order), detail::P32(out, at, r.point), detail::P8(out, at, r.life), detail::P8(out, at, r.coat), detail::P16(out, at, 0);
    return at;
}
inline bool DecodeReq(const std::uint8_t* d, std::size_t size, Req& r) noexcept {
    if (wcargorules::TypeOf(d, size) != kTypeReq || size != kReqSize) return false;
    std::size_t at = 6;
    Req t;
    t.flags = detail::G8(d, at), t.attempt = detail::G8(d, at);
    if (t.flags & ~kReqDev) return false;
    t.dlv = detail::G32(d, at), t.sid = detail::G16(d, at), t.her_slot = detail::G16(d, at), t.code = detail::G32(d, at);
    t.order = detail::G32(d, at), t.point = detail::G32(d, at), t.life = detail::G8(d, at), t.coat = detail::G8(d, at);
    if (t.dlv == 0 || t.sid == 0 || t.code == 0) return false;
    r = t;
    return true;
}
inline std::size_t EncodeAns(const Ans& a, std::uint8_t* out, std::size_t cap) noexcept {
    const auto v = static_cast<std::uint8_t>(a.verdict), w = static_cast<std::uint8_t>(a.why);
    if (!out || cap < kAnsSize || a.dlv == 0 || v < 1 || v > 5 || w > static_cast<std::uint8_t>(kWhyLast)) return 0;
    std::size_t at = 0;
    out[0] = 'B', out[1] = 'A', out[2] = 'G', out[3] = '1';
    at = 4;
    detail::P8(out, at, wcargorules::kVersion), detail::P8(out, at, kTypeAns), detail::P8(out, at, v), detail::P8(out, at, w);
    detail::P32(out, at, a.dlv), detail::P16(out, at, a.sid), detail::P16(out, at, 0), detail::P32(out, at, a.code);
    detail::P32(out, at, a.order), detail::P8(out, at, a.ostate), detail::P8(out, at, 0), detail::P16(out, at, 0);
    return at;
}
inline bool DecodeAns(const std::uint8_t* d, std::size_t size, Ans& a) noexcept {
    if (wcargorules::TypeOf(d, size) != kTypeAns || size != kAnsSize) return false;
    std::size_t at = 6;
    const std::uint8_t v = detail::G8(d, at), w = detail::G8(d, at);
    if (v < 1 || v > 5 || w > static_cast<std::uint8_t>(kWhyLast)) return false;
    Ans t;
    t.verdict = static_cast<Verdict>(v), t.why = static_cast<Why>(w);
    t.dlv = detail::G32(d, at), t.sid = detail::G16(d, at);
    detail::G16(d, at);
    t.code = detail::G32(d, at), t.order = detail::G32(d, at), t.ostate = detail::G8(d, at);
    if (t.dlv == 0) return false;
    a = t;
    return true;
}

// ---------------------------------------------------------------- the host: is this delivery his to run?
struct HostIn {
    bool on = false;            // his gate
    bool world_ready = false;
    bool busy = false;          // another delivery of hers runs on his game now
    bool hold_found = false;    // an open hand-over of that sid
    bool hold_carried = false;  // ... her proxy reported made
    std::uint32_t hold_code = 0, req_code = 0;
    std::uint32_t hold_order = 0;
    bool piece_read = false;    // his piece read at the hold's slot, the same NameCode
    bool info_read = false;     // his order's info read
    std::uint8_t ostate = 0;    // his order's state (+0x2A)
    bool running = false;       // his order's attempt runs (story_rules AttemptRunning)
    bool terminal = false;      // his order's resource is a terminal delivery (kind 3) and its delivery point was read
    // round 43 review fixes
    bool dev = false;           // a dev op's request (kReqDev: no terminal of hers)
    bool dev_allowed = false;   // his dev tools are on and his game runs on a sandboxed save (dev::HostRefusesGuestDev, SavesRedirected)
    std::uint32_t req_order = 0;                // the order of her terminal's entry (the dev op: her proxy's order)
    std::uint32_t req_point = 0xFFFFFFFFu;      // her terminal's delivery point
    std::uint32_t order_point = 0xFFFFFFFFu;    // his order's delivery point (read with `terminal`)
};
// A dev request on his real save is refused before anything else (final: never retried, nothing of his changes); a real
// request at another point than his order's, or for another order than his piece's, is refused (final; she keeps her proxy).
inline Why DecideDelivery(const HostIn& in) noexcept {
    if (!in.on) return Why::gate_off;
    if (in.dev && !in.dev_allowed) return Why::dev_on_real_save;
    if (!in.world_ready) return Why::not_ready;
    if (in.busy) return Why::busy;
    if (!in.hold_found) return Why::no_hold;
    if (!in.hold_carried) return Why::not_carried;
    if (in.hold_code != in.req_code) return Why::wrong_code;
    if (in.hold_order == 0) return Why::not_order;
    if (in.req_order != in.hold_order) return Why::wrong_order;
    if (!in.piece_read) return Why::piece_gone;
    if (!in.info_read) return Why::order_not_running;
    if (in.ostate == kOrderCompleted) return Why::order_done;
    if (!in.running) return Why::order_not_running;
    if (!in.terminal) return Why::not_terminal;
    if (!in.dev && in.req_point != in.order_point) return Why::wrong_point;
    return Why::ok;
}

// Her detour (round 43 review fix): an entry of her terminal's request is taken out for her proxy only when the entry is the
// proxy's own order (the order key at the entry's +0, the order id); a proxy in another order's entry (her own sandbox order) is
// only deselected there, so that order keeps its own delivery and his piece's proxy is never consumed by it.
enum class EntryAct : std::uint8_t { take_out = 0, deselect };
inline EntryAct EntryActFor(std::uint64_t entry_key, std::uint32_t proxy_order) noexcept {
    return proxy_order != 0 && entry_key == static_cast<std::uint64_t>(proxy_order) ? EntryAct::take_out : EntryAct::deselect;
}

// ---------------------------------------------------------------- the host's ledger (exactly once per delivery id)
struct Record {
    bool used = false;
    std::uint32_t dlv = 0;
    std::uint16_t sid = 0;
    std::uint32_t code = 0, order = 0;
    Verdict verdict = Verdict::accepted;
    Why why = Why::ok;
    std::uint8_t ostate = 0;
    double t = 0;
    bool group = false;          // r15 B3: a DLV2 (her group): answered with BAG1 22
    std::uint16_t likes = 0;     // ... the Likes his game's completion counted
    std::uint8_t done = 0;       // ... the pieces his game took
};
enum class LedgerAct : std::uint8_t { run = 0, answer_again };
struct Ledger {
    Record r[kLedger];
    unsigned next = 0, runs = 0, again = 0;
    Record* Find(std::uint32_t dlv) noexcept {
        if (!dlv) return nullptr;
        for (Record& x : r)
            if (x.used && x.dlv == dlv) return &x;
        return nullptr;
    }
    // A request with id `dlv`: run it (a new record, verdict accepted) or answer it again from its record.
    LedgerAct Check(std::uint32_t dlv, std::uint16_t sid, std::uint32_t code, std::uint32_t order, double now, Record** out) noexcept {
        if (Record* x = Find(dlv)) {
            ++again;
            *out = x;
            return LedgerAct::answer_again;
        }
        // the oldest slot (a ring): a final record only, never one that still runs
        Record* x = nullptr;
        for (unsigned k = 0; k < kLedger && !x; ++k) {
            Record& c = r[(next + k) % kLedger];
            if (!c.used || Final(c.verdict)) x = &c, next = (next + k + 1) % kLedger;
        }
        if (!x) x = &r[next], next = (next + 1) % kLedger;  // 32 running at once cannot happen (one job at a time)
        *x = Record{};
        x->used = true, x->dlv = dlv, x->sid = sid, x->code = code, x->order = order, x->t = now;
        ++runs;
        *out = x;
        return LedgerAct::run;
    }
    unsigned Count(Verdict v) const noexcept {
        unsigned n = 0;
        for (const Record& x : r) n += x.used && x.verdict == v ? 1u : 0u;
        return n;
    }
};

// The host's watch of his order after his game took the piece.
inline Verdict WatchStep(double now, double t_taken, bool info_read, std::uint8_t ostate, Why* why) noexcept {
    if (info_read && ostate == kOrderCompleted) return *why = Why::ok, Verdict::completed;
    if (now - t_taken >= kWatchMs) return *why = Why::watch_timeout, Verdict::delivered;
    return *why = Why::ok, Verdict::accepted;
}

// ---------------------------------------------------------------- the guest: her deliveries waiting for the host
enum class PendState : std::uint8_t { free = 0, asking, accepted };
struct Pending {
    PendState st = PendState::free;
    Req req;
    double t_first = 0, t_sent = 0, waited = 0, t_last_tick = 0;
    unsigned sent = 0;
};
enum class PendAct : std::uint8_t { none = 0, send, give_up };
// One tick of one delivery: send (again), or give up after kGiveUpMs of link time. `peer_up`: the host takes the delivery now.
inline PendAct StepPending(Pending& p, bool peer_up, double now) noexcept {
    if (p.st == PendState::free) return PendAct::none;
    const double dt = p.t_last_tick > 0 && now > p.t_last_tick ? now - p.t_last_tick : 0;
    p.t_last_tick = now;
    if (!peer_up) return PendAct::none;  // the link is down: the wait does not count, nothing is sent
    p.waited += dt;
    if (p.waited >= kGiveUpMs && p.st == PendState::asking) return PendAct::give_up;  // r15 B3 (F11): never after "accepted"
    const double every = p.st == PendState::accepted ? kAskMs : kResendMs;
    if (p.sent == 0 || now - p.t_sent >= every) {
        p.t_sent = now, ++p.sent;
        p.req.attempt = static_cast<std::uint8_t>(p.sent > 255 ? 255 : p.sent);
        return PendAct::send;
    }
    return PendAct::none;
}
struct Pendings {
    Pending p[kMaxPending];
    unsigned sent = 0, completed = 0, delivered = 0, refused = 0, failed = 0, given_up = 0;
    Pending* Find(std::uint32_t dlv) noexcept {
        if (!dlv) return nullptr;
        for (Pending& x : p)
            if (x.st != PendState::free && x.req.dlv == dlv) return &x;
        return nullptr;
    }
    Pending* BySid(std::uint16_t sid) noexcept {
        if (!sid) return nullptr;
        for (Pending& x : p)
            if (x.st != PendState::free && x.req.sid == sid) return &x;
        return nullptr;
    }
    Pending* New() noexcept {
        for (Pending& x : p)
            if (x.st == PendState::free) {
                x = Pending{};
                return &x;
            }
        return nullptr;
    }
    unsigned Active() const noexcept {
        unsigned n = 0;
        for (const Pending& x : p) n += x.st != PendState::free ? 1u : 0u;
        return n;
    }
};
// Her answer handling: what becomes of the pending delivery and of her proxy.
// r15 B3 (F11): a final "completed" / "delivered" answer with no delivery of hers waiting for it (she gave up before his answer
// came) still removes her proxy of that sid: his game consumed his piece (remove_stale).
enum class AnsAct : std::uint8_t { stale = 0, wait, keep_proxy, retry, remove_proxy, remove_stale };
inline AnsAct OnAnswer(Pending* p, const Ans& a) noexcept {
    if (!p || p->req.sid != a.sid) return Consumed(a.verdict) && a.sid ? AnsAct::remove_stale : AnsAct::stale;
    if (a.verdict == Verdict::accepted) {
        p->st = PendState::accepted;
        return AnsAct::wait;
    }
    if (a.verdict == Verdict::refused && Retry(a.why)) return AnsAct::retry;  // asked again on the next resend
    return Consumed(a.verdict) ? AnsAct::remove_proxy : AnsAct::keep_proxy;
}

// A delivery id of hers: never 0, distinct within a session (a base from her clock, then a counter).
inline std::uint32_t NextId(std::uint32_t base, std::uint32_t& counter) noexcept {
    std::uint32_t id = 0;
    do id = (base ^ 0x5A17D000u) + ++counter;
    while (id == 0);
    return id;
}

// ---------------------------------------------------------------- the info-log lines (native UI: the game's own info log)
// G74: once, on both games, after the host's answer: "<guest> delivered the cargo for <host>'s order". Round 50 (r14,
// delivery_likes_show=1 on the host): `likes` > 0 (what his game's completion counted) adds ": <n> Likes".
inline void DeliveredLine(const char* guest, const char* host, char* out, std::size_t cap, long long likes = -1) noexcept {
    if (!out || !cap) return;
    const char* g = guest && guest[0] ? guest : "The guest";
    const char* h = host && host[0] ? host : "the host";
    if (likes > 0) std::snprintf(out, cap, "%s delivered the cargo for %s's order: %lld Like%s", g, h, likes, likes == 1 ? "" : "s");
    else std::snprintf(out, cap, "%s delivered the cargo for %s's order", g, h);
}

// ---------------------------------------------------------------- round 50 (r14): the Likes his game's completion counted
// The order's completion 0x143348F70 adds the likes with flags 0 (no pop, no info-log line: the terminal's result screen, which
// the relayed delivery never opens, would show them) and pushes a result record (0x1432684B0, 0x238 B) to the results manager
// (UISystem + 0x288; +0x48 the count, +0x50 the array): +0x80 the bonus likes (i64), +0x88 a copy of the evaluation, whose likes
// 0x1433AAF50 sums: the i32 at +8 of each 0x20-byte entry, the count byte at +0x140 (at most 10). The record is the authority, the
// likes manager's counter delta (+0x18 + +0x20, before the delivery and after the completion) the check.
inline constexpr unsigned kEvalStride = 0x20, kEvalLikesAt = 8, kEvalCountAt = 0x140, kEvalMax = 10;
inline constexpr unsigned kRecBonus = 0x80, kRecEval = 0x88;
inline long long EvalLikes(const std::int32_t* likes, unsigned n) noexcept {
    long long s = 0;
    for (unsigned i = 0; likes && i < n && i < kEvalMax; ++i) s += likes[i];
    return s;
}
struct LikesSeen {
    bool counter_ok = false;  // the counter read before the delivery and after the completion
    long long before = 0, after = 0;
    bool record_ok = false;   // a new result record read (bonus + the evaluation's sum)
    long long record = 0;
};
enum class LikesFrom : std::uint8_t { none = 0, record, counter, counter_bad_record };
inline const char* LikesFromText(LikesFrom f) noexcept {
    return f == LikesFrom::record               ? "the result record"
           : f == LikesFrom::counter            ? "the counter's growth (no record read)"
           : f == LikesFrom::counter_bad_record ? "the counter's growth (the result record's count is not plausible)"
                                                : "nothing read";
}
// r16 (B3): a result record whose count is past this is not one of the layout read (run 20261217-135144: a lost-cargo
// completion's record read 6124726100831 while the counter grew by 60): the counter's growth decides when it was read.
inline constexpr long long kRecordLikesMax = 100000;
// r16 fixer (review): a lost job's Likes are the like counter's growth over a few seconds (its result record is another layout):
// more than one lost piece earns is shown as no count (another batch of likes landed in the same seconds).
inline constexpr long long kLostLikesMax = 2000;
inline long long LostLikesShown(long long n) noexcept { return n > 0 && n <= kLostLikesMax ? n : 0; }
// The likes to show (0: none or nothing read); `agree`: both read and equal (or only one read).
inline long long AwardedLikes(const LikesSeen& s, LikesFrom* from, bool* agree) noexcept {
    const long long delta = s.counter_ok ? s.after - s.before : 0;
    if (s.record_ok && s.record > kRecordLikesMax && s.counter_ok) {
        if (agree) *agree = false;
        if (from) *from = LikesFrom::counter_bad_record;
        return delta > 0 ? delta : 0;
    }
    if (agree) *agree = !(s.record_ok && s.counter_ok) || delta == s.record;
    if (s.record_ok) {
        if (from) *from = LikesFrom::record;
        return s.record > 0 ? s.record : 0;
    }
    if (s.counter_ok) {
        if (from) *from = LikesFrom::counter;
        return delta > 0 ? delta : 0;
    }
    if (from) *from = LikesFrom::none;
    return 0;
}
// Her terminal: the host's piece was taken out of her delivery (asked of his game).
inline void SentLine(const char* host, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%s's game delivers this cargo", host && host[0] ? host : "The host");
}
// Her refusal: the host's game did not complete it (she keeps the cargo).
inline void RefusedLine(const char* host, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%s's game did not take the delivery: you keep the cargo", host && host[0] ? host : "The host");
}

// Round 50 (r14, Discord "Entering a Prepper's region should highlight available deliverables on both players";
// deliverable_notice, both games). The game's own highlight (the carried cargo outlined in the destination's area: probe
// 20261213-222623, a teleport into the area raises it) belongs to the player who CARRIES the cargo; the cargo exists once, so the
// partner's game has nothing to outline. The notice: this player's Sam arrives near the delivery point of an order the OTHER
// player carries cargo for: one native info-log line, once per arrival and order (the shared native_ui rate limit).
inline constexpr double kNoticeInM = 40.0;    // arrived: within this of the order's delivery point (its DSDeliveryPointInfoResource +0x80)
inline constexpr double kNoticeOutM = 60.0;   // left: beyond this (the next arrival posts again)
inline constexpr unsigned kNoticeMax = 8;     // orders tracked at once
struct NoticeSlot {
    bool used = false;
    std::uint32_t order = 0;  // the order id as the wire carries it (ORD1 / the hold: the low 32 bits of the +0xB0 key)
    bool inside = false;      // posted for this arrival
    bool waiting = false;     // r14 fixer: this arrival's line was refused by the shared limit (logged once; tried again each tick)
    std::uint64_t key = 0;    // the full key found in this world (a standard order's key has bit 62 set), 0 not yet
    double retry_ms = 0;      // the next search for it
};
struct Notices {
    NoticeSlot s[kNoticeMax];
    NoticeSlot* Get(std::uint32_t order) noexcept {
        NoticeSlot* free_slot = nullptr;
        for (NoticeSlot& x : s) {
            if (x.used && x.order == order) return &x;
            if (!x.used && !free_slot) free_slot = &x;
        }
        if (free_slot) *free_slot = NoticeSlot{true, order, false, 0, 0};
        return free_slot;
    }
    void Clear() noexcept {
        for (NoticeSlot& x : s) x = NoticeSlot{};
    }
};
// One order's step: `dist` from this Sam to its delivery point (< 0 unknown: nothing changes). True: post the line now.
inline bool NoticeStep(NoticeSlot& x, double dist) noexcept {
    if (!(dist >= 0)) return false;
    if (!x.inside && dist <= kNoticeInM) return x.inside = true, true;
    if (x.inside && dist > kNoticeOutM) x.inside = false;
    return false;
}
// r14 fixer: the shared native line limit (one line per source per 10 s: all orders share "dlv-notice") refused this arrival's
// line: not inside yet, so the next 1 Hz tick tries again while this Sam is still within kNoticeInM (a second order for the same
// facility posts 10 s after the first instead of never). True the first time for this arrival (log it then).
inline bool NoticeNotPosted(NoticeSlot& x) noexcept {
    x.inside = false;
    const bool first = !x.waiting;
    x.waiting = true;
    return first;
}
inline void NoticePosted(NoticeSlot& x) noexcept { x.waiting = false; }
// The line (UTF-8, cut to `cap`): host side "<guest> carries your cargo for this facility: <order> (N)", guest side "<host>
// carries cargo for this facility: <order> (N)".
inline void NoticeLine(bool host_side, const char* partner, const char* order, unsigned n, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const char* p = partner && partner[0] ? partner : (host_side ? "The guest" : "The host");
    const char* o = order && order[0] ? order : "an order";
    if (n > 1) std::snprintf(out, cap, "%s carries %scargo for this facility: %s (%u)", p, host_side ? "your " : "", o, n);
    else std::snprintf(out, cap, "%s carries %scargo for this facility: %s", p, host_side ? "your " : "", o);
}

// ================================================================ r15 B3: the guest delivers (DLV2, groups, reasons, lost cargo)
// docs/coop-session.md "Deliveries (r15 B3)". delivery_group=1 (both games; CAPS3 kCap3DeliveryGroup): her terminal's selected
// entry that holds any proxy of his order is taken out WHOLE and sent as ONE request (DLV2, BAG1 21) with every piece of hers in
// it; the host runs ONE terminal request with every piece of his that order holds for her, joined by the pieces of that order on
// his Sam when his Sam is within kJoinM of the order's delivery point (both players at the terminal), and refuses only when a
// piece of the order is elsewhere in his world. The answer (BAG1 22) says completed (her pieces of the group deleted, his Likes),
// refused (she keeps everything, one native line that says why) or stale.
inline constexpr std::uint8_t kTypeDlv2 = 21, kTypeDlv2Ans = 22;
inline constexpr std::uint8_t kTypeOreq = 23, kTypeOans = 24;  // allocated to guest_order_relay (not built in r15 B3)
inline constexpr unsigned kGroupMax = 32;                       // pieces in one DLV2
inline constexpr std::size_t kDlv2Head = 28, kDlv2Piece = 8, kDlv2Max = kDlv2Head + kDlv2Piece * kGroupMax, kDlv2AnsSize = 20;
inline constexpr double kJoinM = 30.0;                          // his Sam's pieces join her delivery within this of the point
inline constexpr unsigned kGaveUpMax = 8;                       // her given-up groups remembered (a late "completed" still removes)

enum class Kind2 : std::uint8_t { his_order = 1, lost = 2, relayed = 3 };
inline const char* Kind2Text(Kind2 k) noexcept {
    return k == Kind2::his_order ? "his order" : k == Kind2::lost ? "lost cargo" : k == Kind2::relayed ? "her relayed order" : "?";
}
struct GPiece {
    std::uint16_t sid = 0;   // his piece's session id (her proxy's); 0: a copy of hers in the entry (F10: her kept copy)
    std::uint16_t slot = 0xFFFF;  // her slot
    std::uint32_t code = 0;
};
struct Dlv2 {
    Kind2 kind = Kind2::his_order;
    std::uint32_t dlv = 0, point = 0xFFFFFFFFu;
    std::uint64_t key = 0;          // the order key of her entry (his order: the same key in his world)
    std::uint32_t flags = 0;        // bits 0..7 her entry's flags (1 full, 2 partial), 8..15 her try, 16 a dev op's request
    std::uint8_t n = 0;
    GPiece p[kGroupMax];
    std::uint8_t Attempt() const noexcept { return static_cast<std::uint8_t>(flags >> 8); }
    bool Dev() const noexcept { return (flags & kDlv2Dev) != 0; }
    static constexpr std::uint32_t kDlv2Dev = 0x10000u;
    unsigned Proxies() const noexcept {
        unsigned k = 0;
        for (unsigned i = 0; i < n && i < kGroupMax; ++i) k += p[i].sid ? 1u : 0u;
        return k;
    }
};
inline constexpr std::uint32_t kDlv2Full = 1, kDlv2Part = 2, kDlv2FlagsKnown = 0x1FFFFu;
inline std::size_t EncodeDlv2(const Dlv2& r, std::uint8_t* out, std::size_t cap) noexcept {
    const auto k = static_cast<std::uint8_t>(r.kind);
    if (!out || r.dlv == 0 || r.key == 0 || r.n == 0 || r.n > kGroupMax || k < 1 || k > 3 || (r.flags & ~kDlv2FlagsKnown)) return 0;
    const std::size_t size = kDlv2Head + kDlv2Piece * r.n;
    if (cap < size) return 0;
    for (unsigned i = 0; i < r.n; ++i)
        if (r.p[i].code == 0) return 0;
    std::size_t at = 0;
    out[0] = 'B', out[1] = 'A', out[2] = 'G', out[3] = '1';
    at = 4;
    detail::P8(out, at, wcargorules::kVersion), detail::P8(out, at, kTypeDlv2), detail::P8(out, at, k), detail::P8(out, at, r.n);
    detail::P32(out, at, r.dlv), detail::P32(out, at, r.point);
    detail::P32(out, at, static_cast<std::uint32_t>(r.key)), detail::P32(out, at, static_cast<std::uint32_t>(r.key >> 32));
    detail::P32(out, at, r.flags);
    for (unsigned i = 0; i < r.n; ++i) detail::P16(out, at, r.p[i].sid), detail::P16(out, at, r.p[i].slot), detail::P32(out, at, r.p[i].code);
    return at;
}
inline bool DecodeDlv2(const std::uint8_t* d, std::size_t size, Dlv2& r) noexcept {
    if (wcargorules::TypeOf(d, size) != kTypeDlv2 || size < kDlv2Head) return false;
    std::size_t at = 6;
    Dlv2 t;
    const std::uint8_t k = detail::G8(d, at), n = detail::G8(d, at);
    if (k < 1 || k > 3 || n == 0 || n > kGroupMax || size != kDlv2Head + kDlv2Piece * n) return false;
    t.kind = static_cast<Kind2>(k), t.n = n;
    t.dlv = detail::G32(d, at), t.point = detail::G32(d, at);
    const std::uint32_t lo = detail::G32(d, at), hi = detail::G32(d, at);
    t.key = static_cast<std::uint64_t>(hi) << 32 | lo;
    t.flags = detail::G32(d, at);
    if (t.dlv == 0 || t.key == 0 || (t.flags & ~kDlv2FlagsKnown)) return false;
    for (unsigned i = 0; i < n; ++i) {
        t.p[i].sid = detail::G16(d, at), t.p[i].slot = detail::G16(d, at), t.p[i].code = detail::G32(d, at);
        if (t.p[i].code == 0) return false;
    }
    r = t;
    return true;
}
enum class Verdict2 : std::uint8_t { accepted = 1, completed, refused, stale };
inline const char* Verdict2Text(Verdict2 v) noexcept {
    switch (v) {
        case Verdict2::accepted: return "accepted (his game delivers it now)";
        case Verdict2::completed: return "completed (his game took every piece of the group)";
        case Verdict2::refused: return "refused (nothing changed: she keeps the cargo)";
        case Verdict2::stale: return "stale (no such delivery: nothing changed)";
    }
    return "?";
}
struct Dlv2Ans {
    Verdict2 verdict = Verdict2::refused;
    Why why = Why::ok;
    std::uint32_t dlv = 0, order = 0;
    std::uint16_t likes = 0;
    std::uint8_t done = 0;  // pieces his game took
};
inline std::size_t EncodeDlv2Ans(const Dlv2Ans& a, std::uint8_t* out, std::size_t cap) noexcept {
    const auto v = static_cast<std::uint8_t>(a.verdict), w = static_cast<std::uint8_t>(a.why);
    if (!out || cap < kDlv2AnsSize || a.dlv == 0 || v < 1 || v > 4 || w > static_cast<std::uint8_t>(kWhyLast2)) return 0;
    std::size_t at = 0;
    out[0] = 'B', out[1] = 'A', out[2] = 'G', out[3] = '1';
    at = 4;
    detail::P8(out, at, wcargorules::kVersion), detail::P8(out, at, kTypeDlv2Ans), detail::P8(out, at, v), detail::P8(out, at, w);
    detail::P32(out, at, a.dlv), detail::P32(out, at, a.order), detail::P16(out, at, a.likes), detail::P8(out, at, a.done), detail::P8(out, at, 0);
    return at;
}
inline bool DecodeDlv2Ans(const std::uint8_t* d, std::size_t size, Dlv2Ans& a) noexcept {
    if (wcargorules::TypeOf(d, size) != kTypeDlv2Ans || size != kDlv2AnsSize) return false;
    std::size_t at = 6;
    const std::uint8_t v = detail::G8(d, at), w = detail::G8(d, at);
    if (v < 1 || v > 4 || w > static_cast<std::uint8_t>(kWhyLast2)) return false;
    Dlv2Ans t;
    t.verdict = static_cast<Verdict2>(v), t.why = static_cast<Why>(w);
    t.dlv = detail::G32(d, at), t.order = detail::G32(d, at), t.likes = detail::G16(d, at), t.done = detail::G8(d, at);
    if (detail::G8(d, at) != 0 || t.dlv == 0) return false;
    a = t;
    return true;
}
// The DLV1 verdict a DLV2 record's answer says (the host keeps one ledger for both).
inline Verdict2 Verdict2Of(Verdict v) noexcept {
    switch (v) {
        case Verdict::accepted: return Verdict2::accepted;
        case Verdict::completed:
        case Verdict::delivered: return Verdict2::completed;
        case Verdict::refused:
        case Verdict::failed: return Verdict2::refused;
    }
    return Verdict2::refused;
}
// A DLV1 answer never carries a why past kWhyLast (an older guest drops it): the r15 whys are said as the nearest old one.
inline Why WhyForDlv1(Why w) noexcept {
    if (w == Why::job_timeout) return Why::not_taken;
    if (w == Why::carries_rest) return Why::wants_more;
    if (w == Why::kind_off) return Why::not_order;
    return w;
}

// ---------------------------------------------------------------- the host: may his game run her group?
// His pieces of the order, read in his world now (every in-use, undelivered slot whose order key is the group's).
struct JoinIn {
    unsigned listed = 0;        // her proxies in the group (sids)
    unsigned listed_ok = 0;     // ... each a hold of his, carried by her, the same NameCode and order, his piece read where it lies
    unsigned on_sam = 0;        // pieces of the order on his Sam (the builder adds them to the request)
    unsigned ground = 0;        // pieces of the order on his ground that are not hers to deliver (not in her group)
    unsigned held_unlisted = 0; // pieces he holds for her that are not in her group (she left them elsewhere in her world)
    unsigned other = 0;         // pieces of the order in his storage, a vehicle, a carrier, a post
    bool sam_near = false;      // his Sam within kJoinM of the order's delivery point
};
inline Why DecideJoin(const JoinIn& in) noexcept {
    if (in.listed == 0 || in.listed_ok < in.listed) return Why::no_hold;
    if (in.ground || in.held_unlisted || in.other) return Why::cargo_elsewhere;
    if (in.on_sam && !in.sam_near) return Why::carries_rest;
    return Why::ok;
}
// His order and her terminal (DecideDelivery's order part, for a group).
struct GroupIn {
    bool on = false, world_ready = false, busy = false;
    Kind2 kind = Kind2::his_order;
    bool dev = false, dev_allowed = false;
    bool info_read = false, running = false, terminal = false;
    std::uint8_t ostate = 0;
    std::uint32_t req_point = 0xFFFFFFFFu, order_point = 0xFFFFFFFFu;
};
inline Why DecideGroup(const GroupIn& in) noexcept {
    if (!in.on) return Why::gate_off;
    if (in.kind != Kind2::his_order) return Why::kind_off;
    if (in.dev && !in.dev_allowed) return Why::dev_on_real_save;
    if (!in.world_ready) return Why::not_ready;
    if (in.busy) return Why::busy;
    if (!in.info_read) return Why::order_not_running;
    if (in.ostate == kOrderCompleted) return Why::order_done;
    if (!in.running) return Why::order_not_running;
    if (!in.terminal) return Why::not_terminal;
    if (!in.dev && in.req_point != in.order_point) return Why::wrong_point;
    return Why::ok;
}
// Her try again (not final): the host's game is busy with another delivery or not in his world yet.
inline bool Retry2(Why w) noexcept { return w == Why::busy || w == Why::not_ready; }

// ---------------------------------------------------------------- the guest: what her evaluation detour does with one entry
// Lost cargo: the order key of a dynamic lost-cargo order (her pick-up gives her copy one: 0x2000000000xxxxxx).
inline bool IsLostKey(std::uint64_t key) noexcept { return (key >> 61) == 1; }
inline constexpr std::uint32_t kBagOnline = 0x800000;  // +0x204: a piece made from server data (another player's online lost cargo)
struct EntryIn {
    bool selected = false;       // +0x40 or +0x44 set (the evaluation runs it)
    unsigned proxies_own = 0;    // her proxies of HIS order whose order is this entry's key
    unsigned held = 0;           // pieces the host holds for her (lost_take twins) in the entry
    bool online = false;         // one of those is made from server data (+0x204 kBagOnline)
    bool group = false;          // delivery_group on here and the host's CAPS3 say kCap3DeliveryGroup
    int lost_mode = 0;           // delivery_lost (0 off, 2 her sandbox delivers, his held piece deleted; 3 the same on her side, his game delivers his)
    bool locked = false;         // the guest lock would refuse this order's success (a main / sub order): the evaluation would eat her cargo
};
enum class EntryDo : std::uint8_t {
    leave = 0,      // the evaluation runs it as the game would
    group,          // taken out whole: one DLV2 with every piece of hers in it (delivery_group)
    per_proxy,      // taken out: one DLV1 per proxy (an older host, or delivery_group=0: before r15)
    sandbox_lost,   // left in: her sandbox delivers her lost-cargo twins; each taken one is GONE 4 (his held piece deleted)
    refuse_lost,    // taken out, nothing asked: "<host> delivers this lost cargo" (online lost cargo: deleting his would leave the server's)
    deselect_lock,  // taken out, nothing asked: the lock would refuse its success after the evaluation consumed her cargo
};
inline const char* EntryDoText(EntryDo d) noexcept {
    switch (d) {
        case EntryDo::leave: return "left to her game";
        case EntryDo::group: return "taken out whole and asked of the host (one DLV2)";
        case EntryDo::per_proxy: return "taken out and asked of the host per proxy (DLV1)";
        case EntryDo::sandbox_lost: return "left in: her sandbox delivers the lost cargo, his held piece goes (delivery_lost=2)";
        case EntryDo::refuse_lost: return "taken out: online lost cargo the host holds for her (not delivered here)";
        case EntryDo::deselect_lock: return "taken out: the guest lock would refuse the order's completion after consuming her cargo";
    }
    return "?";
}
inline EntryDo DecideEntry(const EntryIn& in) noexcept {
    if (!in.selected) return EntryDo::leave;
    if (in.proxies_own) return in.group ? EntryDo::group : EntryDo::per_proxy;
    if (in.held) {
        if (in.lost_mode >= 2 && !in.online) return EntryDo::sandbox_lost;
        if (in.lost_mode >= 2 && in.online) return EntryDo::refuse_lost;
    }
    if (in.locked) return EntryDo::deselect_lock;
    return EntryDo::leave;
}

// ---------------------------------------------------------------- the guest: her groups waiting for the host
struct GPending {
    PendState st = PendState::free;
    Dlv2 req;
    double t_sent = 0, waited = 0, t_last_tick = 0;
    unsigned sent = 0;
    bool told_wait = false;  // the "isn't in the world" line was posted for this group
};
inline PendAct StepGroup(GPending& p, bool peer_up, double now) noexcept {
    if (p.st == PendState::free) return PendAct::none;
    const double dt = p.t_last_tick > 0 && now > p.t_last_tick ? now - p.t_last_tick : 0;
    p.t_last_tick = now;
    if (!peer_up) return PendAct::none;
    p.waited += dt;
    if (p.waited >= kGiveUpMs && p.st == PendState::asking) return PendAct::give_up;  // F11: never after "accepted"
    const double every = p.st == PendState::accepted ? kAskMs : kResendMs;
    if (p.sent == 0 || now - p.t_sent >= every) {
        p.t_sent = now, ++p.sent;
        p.req.flags = (p.req.flags & ~0xFF00u) | (static_cast<std::uint32_t>(p.sent > 255 ? 255 : p.sent) << 8);
        return PendAct::send;
    }
    return PendAct::none;
}
struct GPendings {
    GPending p[kMaxPending];
    Dlv2 gave_up[kGaveUpMax];  // r15 B3 (F11): a "completed" for one of these still deletes her pieces of it
    unsigned gave_up_next = 0;
    unsigned sent = 0, completed = 0, refused = 0, given_up = 0, stale_removed = 0;
    GPending* Find(std::uint32_t dlv) noexcept {
        if (!dlv) return nullptr;
        for (GPending& x : p)
            if (x.st != PendState::free && x.req.dlv == dlv) return &x;
        return nullptr;
    }
    // A group already waiting that names any of `sids` (her terminal asked twice): not asked again.
    GPending* Overlap(const Dlv2& r) noexcept {
        for (GPending& x : p) {
            if (x.st == PendState::free) continue;
            if (x.req.key == r.key) return &x;
            for (unsigned i = 0; i < x.req.n; ++i)
                for (unsigned j = 0; j < r.n; ++j)
                    if (x.req.p[i].sid && x.req.p[i].sid == r.p[j].sid) return &x;
        }
        return nullptr;
    }
    GPending* New() noexcept {
        for (GPending& x : p)
            if (x.st == PendState::free) {
                x = GPending{};
                return &x;
            }
        return nullptr;
    }
    void GiveUp(GPending& x) noexcept {
        gave_up[gave_up_next++ % kGaveUpMax] = x.req;
        ++given_up;
        x = GPending{};
    }
    const Dlv2* GaveUp(std::uint32_t dlv) const noexcept {
        for (const Dlv2& d : gave_up)
            if (d.dlv && d.dlv == dlv) return &d;
        return nullptr;
    }
    void ForgetGaveUp(std::uint32_t dlv) noexcept {
        for (Dlv2& d : gave_up)
            if (d.dlv == dlv) d = Dlv2{};
    }
    unsigned Active() const noexcept {
        unsigned n = 0;
        for (const GPending& x : p) n += x.st != PendState::free ? 1u : 0u;
        return n;
    }
};
enum class GAnsAct : std::uint8_t { stale = 0, wait, keep, retry, remove, remove_late };
inline GAnsAct OnGroupAnswer(GPending* p, bool gave_up_known, const Dlv2Ans& a) noexcept {
    if (!p) return a.verdict == Verdict2::completed && gave_up_known ? GAnsAct::remove_late : GAnsAct::stale;
    if (a.verdict == Verdict2::accepted) {
        p->st = PendState::accepted;
        return GAnsAct::wait;
    }
    if (a.verdict == Verdict2::refused && Retry2(a.why)) return GAnsAct::retry;
    if (a.verdict == Verdict2::completed) return GAnsAct::remove;
    return GAnsAct::keep;
}

// ---------------------------------------------------------------- the native lines (her screen; the shared native_ui limit)
enum class Reason : std::uint8_t { none = 0, carries_rest, needs_all, story_scene, destination, not_in_world, already_his, refused, lost_host, lock };
inline Reason ReasonOf(Why w) noexcept {
    switch (w) {
        case Why::carries_rest: return Reason::carries_rest;
        case Why::cargo_elsewhere:
        case Why::wants_more: return Reason::needs_all;
        case Why::not_terminal: return Reason::story_scene;
        case Why::wrong_point: return Reason::destination;
        case Why::not_ready: return Reason::not_in_world;
        case Why::ok: return Reason::none;
        default: return Reason::refused;
    }
}
inline void ReasonLine(Reason r, const char* host, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const char* h = host && host[0] ? host : "The host";
    switch (r) {
        case Reason::none: out[0] = 0; break;
        case Reason::carries_rest: std::snprintf(out, cap, "%s carries the rest of this order: deliver it together at the terminal", h); break;
        case Reason::needs_all: std::snprintf(out, cap, "%s's order needs all its cargo delivered together", h); break;
        case Reason::story_scene: std::snprintf(out, cap, "This order is delivered in a story scene: %s delivers it", h); break;
        case Reason::destination: std::snprintf(out, cap, "Deliver this at the order's destination"); break;
        case Reason::not_in_world: std::snprintf(out, cap, "%s isn't in the world right now", h); break;
        case Reason::already_his: std::snprintf(out, cap, "%s already has that order", h); break;
        case Reason::refused: std::snprintf(out, cap, "%s's game did not take the delivery: you keep the cargo", h); break;
        case Reason::lost_host: std::snprintf(out, cap, "%s delivers this lost cargo", h); break;
        case Reason::lock: std::snprintf(out, cap, "%s leads the story: %s delivers this order", h, h); break;
    }
}
// Discoverability (critique 23): her first proxy of an order of his: "<host>'s order: deliver it at <destination>". The order's
// name in the game reads "<order>: <destination>"; the part after the last ": " is the destination (else the whole name).
inline void OrderHintLine(const char* host, const char* order_name, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const char* h = host && host[0] ? host : "The host";
    const char* dest = nullptr;
    if (order_name)
        for (const char* c = order_name; *c; ++c)
            if (c[0] == ':' && c[1] == ' ' && c[2]) dest = c + 2;
    if (!dest) dest = order_name && order_name[0] ? order_name : "its destination";
    std::snprintf(out, cap, "%s's order: deliver it at %s", h, dest);
}
inline constexpr unsigned kHintMax = 16;  // orders hinted this session
struct Hints {
    std::uint32_t o[kHintMax] = {};
    unsigned n = 0;
    // True the first time `order` is seen (it is remembered; a full list forgets the oldest).
    bool Has(std::uint32_t order) const noexcept {
        for (unsigned i = 0; i < n && i < kHintMax; ++i)
            if (o[i] == order) return true;
        return false;
    }
    void Add(std::uint32_t order) noexcept {
        if (!order || Has(order)) return;
        o[n % kHintMax] = order;
        ++n;
    }
    bool First(std::uint32_t order) noexcept {
        if (!order || Has(order)) return false;
        Add(order);
        return true;
    }
};

// ---------------------------------------------------------------- F9: her proxy's order tag, retried
// TagOrder is retried every second until her proxy carries his order key and cargo id. Another piece of her world with that cargo
// id: cleared first when it is not on her Sam (a locker / shelf copy, a mirrored start's cargo: her terminal would list two),
// else the tag waits (her own copy on her Sam is that cargo: F10 joins it to the group).
enum class TagDo : std::uint8_t { tag = 0, clear_other_then_tag, wait_other_on_sam, no_cargo_slot, unread };
inline TagDo DecideTag(bool slot_read, bool cargo_known, int other, bool other_on_sam) noexcept {
    if (!cargo_known) return TagDo::no_cargo_slot;
    if (!slot_read) return TagDo::unread;
    if (other < 0) return TagDo::tag;
    return other_on_sam ? TagDo::wait_other_on_sam : TagDo::clear_other_then_tag;
}

// ================================================================ r16 (B3): delivery_lost=3, his game delivers her lost cargo
// The Discord report "Sam doesn't receive the delivery notification or any likes" (docs/coop-session.md "Deliveries (r16 B3)"):
// with delivery_lost=2 her sandbox delivered her copy and his held piece was DELETED: nothing completed in his world. Mode 3: on
// her GONE "delivered in her sandbox" for a piece he holds for her, his game delivers HIS held piece: his own dynamic lost-cargo
// order made by the game's own piece-taken handler 0x1433AF510 (MS, piece, 0) when his piece has none, then the terminal path
// at that order's own point (the builder in mode 1, the evaluation, the post, Settle), the leave's deletion. He gets the Likes
// (the pop, one native line), she gets the receipt. A refusal or failure before the evaluation took his piece shows it again
// where it lay (never deleted; with his order made, he can deliver it himself).
inline constexpr unsigned kLostQueue = 8;            // lost jobs waiting at once (the job slot is shared with DLV1 / DLV2: C6)
inline constexpr unsigned kLostSeen = 16;            // GONE ids remembered after their job: a re-sent GONE never makes a second job
inline constexpr double kLostOrderWaitMs = 5000;     // his order made: running with its point within this long, else the fallback
inline constexpr std::uint32_t kBagLost = 0x400000;  // +0x204: a lost-cargo piece of this world (local lost cargo)
inline constexpr std::uint32_t kBagOnlineLike = 0x2000000;  // +0x204 bit 25: 0x1433AF510 runs the online owner's like path (a server write)
inline constexpr std::uint32_t kBagTaken = 0x80;     // +0x204: delivered (the evaluation marked it)
inline constexpr std::uint16_t kBagType600 = 600;    // +0xC4: 0x1433AF510 skips a type-600 piece with a lost id

enum class LostWhy : std::uint8_t {
    ok = 0,
    not_read,      // his piece not read at its slot
    other_code,    // his slot is not that piece any more (another NameCode, or not in use)
    delivered,     // his piece is marked delivered already
    online,        // +0x204 0x800000: made from server data (another player's online lost cargo): never run (server writes)
    online_like,   // +0x204 0x2000000: 0x1433AF510 would run the online owner's like path: never run
    not_lost,      // +0x204 0x400000 clear: not a lost-cargo piece of his world
    not_lost_id,   // +0x18 is not a lost-cargo id (bit 61)
    type600,       // +0xC4 600: 0x1433AF510 skips it
    other_order,   // +0xB0 holds another order's key
    sites,         // 0x1433AF510's byte check failed
    order_not_made,  // the handler ran but +0xB0 is not his key (the registry had no destination for it)
    not_running,   // his order is not running with a delivery point within kLostOrderWaitMs
    no_hold,       // the hold went (he picked it up, his world reloaded, the link stayed down)
    not_ready,     // his world is not ready
    fault,         // a game call faulted (caught)
    not_built,     // the builder made no entry for it (mode 1)
    not_taken,     // the evaluation did not take his piece
    timeout,       // not run within kJobMs of her GONE (his own terminal held the lists)
    full,          // kLostQueue jobs wait already
    off,           // the delivery is off here (its byte checks), or mode 3 is not set
};
inline const char* LostWhyText(LostWhy w) noexcept {
    switch (w) {
        case LostWhy::ok: return "ok";
        case LostWhy::not_read: return "his piece was not read at its slot";
        case LostWhy::other_code: return "his slot holds another piece now";
        case LostWhy::delivered: return "his piece is marked delivered already";
        case LostWhy::online: return "online lost cargo (made from server data): his game never delivers it for her";
        case LostWhy::online_like: return "the piece carries the online like flag (0x2000000): never run";
        case LostWhy::not_lost: return "not a lost-cargo piece of his world (+0x204 0x400000 clear)";
        case LostWhy::not_lost_id: return "its cargo id is not a lost-cargo id";
        case LostWhy::type600: return "a type-600 piece (the game's handler skips it)";
        case LostWhy::other_order: return "his piece belongs to another order";
        case LostWhy::sites: return "the lost-cargo handler 0x1433AF510's byte check failed";
        case LostWhy::order_not_made: return "the game's handler made no lost-cargo order for it";
        case LostWhy::not_running: return "his lost-cargo order is not running with a delivery point";
        case LostWhy::no_hold: return "the hold went meanwhile";
        case LostWhy::not_ready: return "his world is not ready";
        case LostWhy::fault: return "a game call faulted (caught)";
        case LostWhy::not_built: return "the terminal's builder made no entry for it";
        case LostWhy::not_taken: return "the evaluation did not take his piece";
        case LostWhy::timeout: return "not run in 120 s (his own terminal held the lists)";
        case LostWhy::full: return "too many lost jobs wait";
        case LostWhy::off: return "delivery_lost=3 is not on here";
    }
    return "?";
}
// His held piece, read now (all with mem::Rd): may his game make its lost-cargo order and deliver it?
struct LostPieceIn {
    bool read = false, use = false;
    std::uint32_t code = 0, want_code = 0, flags = 0;  // flags: +0x204
    std::uint64_t cid = 0, mission = 0;                // +0x18 the cargo id, +0xB0 the order key
    std::uint16_t type = 0;                            // +0xC4
};
inline LostWhy LostPieceCheck(const LostPieceIn& in) noexcept {
    if (!in.read) return LostWhy::not_read;
    if (!in.use || in.code != in.want_code) return LostWhy::other_code;
    if (in.flags & kBagTaken) return LostWhy::delivered;
    if (in.flags & kBagOnline) return LostWhy::online;  // the host checks it himself (the gate is not installed on a real host)
    if (in.flags & kBagOnlineLike) return LostWhy::online_like;
    if (!(in.flags & kBagLost)) return LostWhy::not_lost;
    if (!IsLostKey(in.cid)) return LostWhy::not_lost_id;
    if (in.type == kBagType600) return LostWhy::type600;
    if (in.mission && in.mission != in.cid) return LostWhy::other_order;
    return LostWhy::ok;
}
// His order must be made first (0x1433AF510 makes it only when +0xB0 is 0; with +0xB0 set it does nothing more: static read of
// its entry, C17, so a second call never makes a second order).
inline bool LostNeedsOrder(std::uint64_t mission) noexcept { return mission == 0; }
// After the handler: made when +0xB0 reads his cargo id.
inline bool LostOrderMade(std::uint64_t mission_after, std::uint64_t cid) noexcept { return cid && mission_after == cid; }
// His order made: run now, wait (not running yet / no point), or give up after kLostOrderWaitMs.
enum class LostOrderStep : std::uint8_t { run = 0, wait, give_up };
inline LostOrderStep LostOrderNext(bool read, bool running, bool point_ok, double since_made_ms) noexcept {
    if (read && running && point_ok) return LostOrderStep::run;
    return since_made_ms >= kLostOrderWaitMs ? LostOrderStep::give_up : LostOrderStep::wait;
}
// How a job ends. `taken`: the evaluation marked his piece delivered (+0x204 0x80). Before that: his piece shown again where it
// lay (the slot still holds it). After it: never shown (a delivered-marked piece shown in his world is broken): the hold ends as
// delivered, whatever Settle or the completion did (C5b, C17).
enum class LostEnd : std::uint8_t { show = 0, delivered };
inline LostEnd LostEndOf(bool taken) noexcept { return taken ? LostEnd::delivered : LostEnd::show; }
// The next job's gate each tick: its 120 s from her GONE first (timeout: the fallback), then his world, the shared job slot (a
// DLV1 / DLV2 job runs: wait) and his terminal's lists (his own delivery open: wait).
enum class LostGate : std::uint8_t { run = 0, wait_world, wait_slot, wait_lists, timeout };
inline LostGate LostGateOf(bool expired, bool world_ready, bool slot_busy, bool lists_busy) noexcept {
    if (expired) return LostGate::timeout;
    if (!world_ready) return LostGate::wait_world;
    if (slot_busy) return LostGate::wait_slot;
    if (lists_busy) return LostGate::wait_lists;
    return LostGate::run;
}
// After his game took his piece: his lost-cargo order completed (read, state completed), or gone from the registry (a dynamic
// lost-cargo order may be dropped once completed: read again after kLostGoneMs), or not seen completed within kWatchMs.
inline constexpr double kLostGoneMs = 1500;
enum class LostWatch : std::uint8_t { wait = 0, completed, gone, timeout };
inline LostWatch LostWatchOf(double now, double t_taken, bool info_read, std::uint8_t ostate) noexcept {
    if (info_read && ostate == kOrderCompleted) return LostWatch::completed;
    if (!info_read && now - t_taken >= kLostGoneMs) return LostWatch::gone;
    if (now - t_taken >= kWatchMs) return LostWatch::timeout;
    return LostWatch::wait;
}
// r23: the orders of lost jobs whose result record has not come yet. The game frees such an order at once, so its record must not
// wait in his results list. Normally one key for one frame; an area change can hold the completion back past the job's end, so a key
// stays until its record comes, the job falls back, or another world is loaded. A key armed for too long costs one results page.
class LostRecordKeys {
public:
    void Arm(std::uint64_t key) noexcept {
        if (!IsLostKey(key) || Has(key)) return;
        for (auto& k : k_) {
            std::uint64_t none = 0;
            if (k.compare_exchange_strong(none, key)) return;
        }
        k_[next_++ % kKeys] = key;  // full: an early one makes room
    }
    // Is this record an armed order's own? Then its key is spent. One that was not read, or any other order's, is his.
    bool Take(bool read, std::uint64_t key) noexcept {
        if (!read || !IsLostKey(key)) return false;
        for (auto& k : k_) {
            std::uint64_t want = key;
            if (k.compare_exchange_strong(want, 0)) return true;
        }
        return false;
    }
    bool Has(std::uint64_t key) const noexcept {
        for (const auto& k : k_)
            if (key && k == key) return true;
        return false;
    }
    bool Any() const noexcept {
        for (const auto& k : k_)
            if (k) return true;
        return false;
    }
    void Clear() noexcept {
        for (auto& k : k_) k = 0;
    }

private:
    static constexpr unsigned kKeys = 8;
    std::atomic<std::uint64_t> k_[kKeys]{};
    unsigned next_ = 0;
};
// Another world than the one of load `then` is loaded and ready: he may have the piece again and deliver it himself. A world that is
// not ready says nothing (an area change is no load).
inline bool LostOtherWorld(std::uint32_t then, bool ready, std::uint32_t load) noexcept { return ready && load != then; }
// The lost order's route may be erased: still the world of load `then`, ready, nothing loading.
inline bool LostRouteEraseOk(std::uint32_t then, bool ready, std::uint32_t load, bool loading) noexcept { return ready && !loading && load == then; }
// delivery_lost's values: 0 off, 2 her sandbox delivers and his held piece is deleted, 3 her sandbox delivers and his game
// delivers his held piece (r16 B3); 1 is reserved (a DLV2-style "his game delivers, her terminal takes it out").
inline bool LostModeOk(int m) noexcept { return m == 0 || m == 2 || m == 3; }

// The FIFO (the job slot is shared with DLV1 / DLV2) and the once-per-GONE memory (C6: her GONE is re-sent until he answers).
struct LostJob {
    bool used = false;
    std::uint32_t gone = 0;   // her GONE's id
    std::uint16_t sid = 0, her_idx = 0;
    std::uint32_t code = 0;
    double t_gone = 0;        // the job's 120 s count from her GONE
};
enum class LostAdmit : std::uint8_t { queued = 0, duplicate, full };
struct LostQueue {
    LostJob q[kLostQueue];
    unsigned n = 0;
    std::uint32_t seen[kLostSeen] = {};
    unsigned seen_next = 0;
    unsigned queued = 0, dups = 0, fulls = 0;
    bool Seen(std::uint32_t gone) const noexcept {
        for (std::uint32_t g : seen)
            if (gone && g == gone) return true;
        return false;
    }
    // `running_sid`: the sid of the job running now (0 none). A GONE id seen before, or a sid queued or running: duplicate.
    LostAdmit Admit(const LostJob& j, std::uint16_t running_sid) noexcept {
        bool dup = Seen(j.gone) || (j.sid && j.sid == running_sid);
        for (unsigned i = 0; i < n && !dup; ++i) dup = q[i].gone == j.gone || (j.sid && q[i].sid == j.sid);
        if (dup) return ++dups, LostAdmit::duplicate;
        if (n >= kLostQueue) return ++fulls, LostAdmit::full;
        q[n] = j, q[n].used = true, ++n, ++queued;
        seen[seen_next++ % kLostSeen] = j.gone;
        return LostAdmit::queued;
    }
    bool Pop(LostJob* out) noexcept {
        if (!n) return false;
        *out = q[0];
        for (unsigned i = 1; i < n; ++i) q[i - 1] = q[i];
        q[--n] = LostJob{};
        return true;
    }
    bool Expired(const LostJob& j, double now) const noexcept { return now - j.t_gone >= kJobMs; }
};

// The native lines (nativeui::PostFrom).
// His game: "<guest> delivered lost cargo for <host>: N Likes" (no count read: without the count).
inline void LostDeliveredLine(const char* guest, const char* host, long long likes, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const char* g = guest && guest[0] ? guest : "The guest";
    const char* h = host && host[0] ? host : "the host";
    if (likes > 0) std::snprintf(out, cap, "%s delivered lost cargo for %s: %lld Like%s", g, h, likes, likes == 1 ? "" : "s");
    else std::snprintf(out, cap, "%s delivered lost cargo for %s", g, h);
}
// His game, the fallback: "<guest> delivered lost cargo in their game, but yours could not count it: it lies where it was".
inline void LostNotCountedLine(const char* guest, char* out, std::size_t cap) noexcept {
    if (out && cap)
        std::snprintf(out, cap, "%s delivered lost cargo in their game, but yours could not count it: it lies where it was", guest && guest[0] ? guest : "The guest");
}
// Her game, a fresh copy given back after a load (no lost-cargo id, her terminal never lists it): "Put it down for <host> to deliver".
inline void LostGivenLine(const char* host, char* out, std::size_t cap) noexcept {
    if (out && cap) std::snprintf(out, cap, "Put it down for %s to deliver", host && host[0] ? host : "the host");
}

}  // namespace st::dlvrules
