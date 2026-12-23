#pragma once
// Two-PC link v2 session state machine (docs/link-protocol.md "Handshake"):
// the guest initiates (HELLO -> WELCOME -> CONFIRM), the host responds and
// locks onto the guest endpoint only through that authenticated exchange.
// Authenticates, replay-checks and acknowledges DATA, and runs the timers
// (HELLO cadence, CONFIRM resends, keepalives, ack-only packets, lost /
// reconnecting detection).
//
// Pure: the clock, the nonce source and the datagram sink are injected, no
// thread, lock, allocation or logging. State changes are queued as Events
// for the caller to log outside its locks. Not thread safe: partner_net holds
// g_tx_lock around every call. Each response to unauthenticated input is
// smaller than that input (WELCOME 104 and REJECT 88 bytes answer only a
// 1200-byte HELLO).
#include <cstddef>
#include <cstdint>
#include "stcoop/link_crypto.hpp"
#include "stcoop/link_protocol.hpp"
#include "stcoop/udp_transport.hpp"

namespace stcoop::link {

using lab::Endpoint;

enum class Role : std::uint8_t { host, guest };
// waiting: a Steam guest without a host yet (partner_net only; the session never enters it).
enum class LinkState : std::uint8_t { off, disabled, listening, connecting, handshake, connected, reconnecting, lost, rejected, waiting };
const char* LinkStateName(LinkState state) noexcept;

// pinned (round 48, M14 G24): the host's session took its first guest and takes no other one (SessionConfig::pin_first_peer).
enum class RejectReason : std::uint8_t {
    none = 0, proto_mismatch = 1, build_mismatch = 2, mode_mismatch = 3, bad_code = 4, busy = 5, role_mismatch = 6, pinned = 7
};
const char* RejectReasonName(RejectReason reason) noexcept;

enum class DropReason : std::uint8_t { malformed, wrong_session, wrong_endpoint, replay, bad_mac, rate, unknown_msg };
inline constexpr unsigned kDropReasons = 7;
const char* DropReasonName(DropReason reason) noexcept;

// Timing and limits.
inline constexpr std::uint64_t kHelloFastMs = 500;          // first 10 s of connecting
inline constexpr std::uint64_t kHelloFastPhaseMs = 10000;
inline constexpr std::uint64_t kHelloSlowMs = 2000;
inline constexpr std::uint64_t kHelloBackoffAfterMs = 600000;  // 10 minutes without success
inline constexpr std::uint64_t kHelloBackoffMs = 10000;
inline constexpr std::uint64_t kRejectedRetryMs = 5000;
inline constexpr std::uint64_t kConfirmResendMs = 250;
inline constexpr unsigned kConfirmMaxResends = 10;
inline constexpr std::uint64_t kGuestReconnectMs = 2000;
inline constexpr std::uint64_t kHostLostMs = 3000;
inline constexpr std::uint64_t kCommitMinGapMs = 2000;
// Five keepalives per reconnect timeout: one lost keepalive never reconnects.
inline constexpr std::uint64_t kKeepaliveMs = 400;
// The host answers a CONFIRM of the current session only this long after the
// commit (the guest's resend phase); later it is a replay.
inline constexpr std::uint64_t kConfirmAnswerMs = kConfirmResendMs * (kConfirmMaxResends + 1);
inline constexpr std::uint64_t kAckDelayMs = 50;
inline constexpr std::uint64_t kDupConfirmGapMs = 250;      // <= 4 answers per second
inline constexpr std::uint64_t kUnauthRejectGapMs = 1000;   // <= 1 UNAUTH REJECT per second in total
// Per source address (any port): 8/s, burst 16. A colliding address shares
// the entry until it has been idle kRateIdleMs, and a replacement starts with
// kRateReplaceTokens, so neither collisions nor port cycling mint tokens.
inline constexpr std::uint32_t kHelloRatePerSec = 8, kHelloBurst = 16;
inline constexpr unsigned kRateTable = 64;
inline constexpr std::uint64_t kRateIdleMs = 2000;
inline constexpr std::uint32_t kRateReplaceTokens = 2;
inline constexpr std::uint32_t kMacBudgetPerSec = 500;
// HELLOs from the current (or lost) guest's address use their own MAC budget:
// a flood from other addresses cannot starve its reconnect.
inline constexpr std::uint32_t kGuestMacPerSec = 16;
inline constexpr unsigned kSeenRing = 32;
// The guest accepts a WELCOME echoing any of its last kGuestNonces HELLO nonces.
inline constexpr unsigned kGuestNonces = 4;
// Host: one pending WELCOME per HELLO the guest may still answer. A slow relay
// can deliver a burst of the guest's queued HELLOs at once; the guest commits
// on the first matching WELCOME, so the host must still hold the slot for that
// oldest HELLO when its CONFIRM arrives (with 2 slots, the 3rd and 4th HELLO
// evicted it: wrong_session, no session). Memory only: no wire change.
inline constexpr unsigned kPendingSlots = kGuestNonces;

struct SessionConfig {
    Role role = Role::guest;
    bool play = false;
    // Lab loopback: the transport already filters 127.0.0.1:peer (exact).
    bool exact_filter = true;
    // Guest: the host endpoint (sends go only here; WELCOME / REJECT must come
    // from its port). Host: unused.
    Endpoint peer{};
    char build[kBuildSize]{};  // NUL-padded, e.g. "0.12.0"
    HmacKey psk{};             // K_psk
    // lab.ini link_session_skew (lab and the worker's play rehearsal only): Start
    // raises the session counter to at least this value, so the first committed
    // session is skew+1 (never lowers it: a restarted session never reuses a number).
    std::uint32_t session_skew = 0;
    // Host (round 48, M14 G24): the first guest endpoint that commits a session is pinned for this Session's life (the
    // hosting session: the code's life); a HELLO from any other endpoint, even with the right code, gets REJECT pinned
    // (after its MAC and build checks). The same endpoint reconnects as before. The Steam link sets it (the endpoint is the
    // SteamID); the UDP link does not (an address and port change on a reconnect).
    bool pin_first_peer = false;
};

struct SessionIo {
    void* context = nullptr;
    bool (*send)(void* context, const Endpoint& to, const std::uint8_t* data, std::size_t size) noexcept = nullptr;
    bool (*random)(void* context, std::uint8_t* out, std::size_t size) noexcept = nullptr;
};

enum class EventKind : std::uint8_t {
    listening, connecting, handshake, connected, lost, reconnecting, reconnected, rebound, rejected, warn_build, crypto,
    pinned,       // host: this endpoint was pinned (its first commit; e.peer)
    pin_refused   // host: a HELLO from another endpoint was refused (e.peer; at most one event per kPinRefuseEventMs)
};
inline constexpr std::uint64_t kPinRefuseEventMs = 10000;
enum class HandshakeStep : std::uint8_t { hello_rx, welcome_rx, confirm_tx, confirm_rx };
const char* HandshakeStepName(HandshakeStep step) noexcept;
struct Event {
    EventKind kind;
    HandshakeStep step;
    RejectReason reason;
    bool verified;
    std::uint16_t remote_proto;
    char remote_build[kBuildSize + 1];
    std::uint32_t session, attempt, rtt_ms, gap_ms, after_ms;
    Endpoint peer;
};

// What OnDatagram hands back: an authenticated DATA body to deliver.
struct Delivery {
    bool data = false;
    const std::uint8_t* body = nullptr;
    std::size_t size = 0;
    std::uint32_t send_ms = 0;
    // A new session was committed (host) or completed (guest) by this
    // datagram: the caller resets its receive state before delivering.
    bool new_session = false;
};

struct SessionStats {
    std::uint64_t drops[kDropReasons];
    std::uint64_t src_changed;
    std::uint64_t reject_ignored;
    std::uint64_t tx_packets, tx_bytes, rx_packets, rx_bytes;
    std::uint64_t pin_refused;  // HELLOs refused by the pin (round 48)
};

class Session {
public:
    void Start(const SessionConfig& config, const SessionIo& io, std::uint64_t now_ms) noexcept;
    Delivery OnDatagram(const std::uint8_t* data, std::size_t size, const Endpoint& from, std::uint64_t now_ms) noexcept;
    // Handshake timers, keepalives, ack-only packets and lost detection.
    void OnTimer(std::uint64_t now_ms) noexcept;
    // The peer said goodbye (an authenticated CLOSE in this session's DATA):
    // the host stops at lost at once (a new HELLO is accepted as after a
    // timeout, without the kHostLostMs wait) and a late, reordered DATA of the
    // closed session no longer brings it back; the guest drops the closed
    // session (no keepalives into it, no revival) and starts reconnecting.
    // True when the state changed (an event was pushed).
    bool OnPeerClose(std::uint64_t now_ms) noexcept;
    // One DATA packet on the current session (game data, reliable traffic,
    // ack-only and keepalives). False when not connected or exhausted.
    bool SendData(const std::uint8_t* body, std::size_t size, std::uint64_t now_ms) noexcept;
    bool CanSendData() const noexcept { return state_ == LinkState::connected; }
    // True while a received ack-eliciting packet has been waiting this long.
    bool AckPendingFor(std::uint64_t now_ms, std::uint64_t ms) const noexcept;

    LinkState state() const noexcept { return state_; }
    std::uint32_t session_number() const noexcept { return session_number_; }
    // The endpoint data goes to (host: the locked guest; guest: the host).
    Endpoint peer() const noexcept;
    bool has_peer() const noexcept;
    RejectReason reject_reason() const noexcept { return reject_reason_; }
    bool reject_verified() const noexcept { return reject_verified_; }
    const char* remote_build() const noexcept { return remote_build_; }
    std::uint16_t remote_proto() const noexcept { return remote_proto_; }
    const SessionStats& stats() const noexcept { return stats_; }
    const RttEstimator& rtt() const noexcept { return rtt_; }
    // Round 48 (M14 G24). Host: true once a guest is pinned (pin_first_peer), and its endpoint.
    bool pinned() const noexcept { return pinned_; }
    Endpoint pinned_peer() const noexcept { return pinned_peer_; }
    // More than two players (stage 0, SessionSet's routing). Host: this endpoint is ours (the current session's or the
    // pinned one); a pending handshake is from it; a session id is the current one or a pending one; this slot can take a
    // new guest (not pinned, no live session, no pending handshake of another endpoint younger than kSlotHoldMs).
    bool OwnsEndpoint(const Endpoint& from) const noexcept;
    bool PendingFrom(const Endpoint& from) const noexcept;
    bool HasSession(std::uint64_t sid) const noexcept;
    bool FreeFor(const Endpoint& from, std::uint64_t now_ms) const noexcept;
    bool live() const noexcept { return current_.valid; }
    // Host: how long this slot's guest has been lost (0 while it is not lost).
    std::uint64_t LostForMs(std::uint64_t now_ms) const noexcept;
    // Host: the pending handshakes are forgotten (SessionSet::Reserve: a half-done handshake of somebody else may not take
    // the place that is now kept for one guest).
    void DropPending() noexcept;
    // Friendly visits (docs/coop-session.md "Friendly visits"; the host's per-visit key and pin, the visitor's end).
    // Host: new handshakes need this PSK from now on (a HELLO under the old one gets the unauthenticated bad_code REJECT);
    // pending handshakes (made under the old key) are dropped; a current session keeps its own session keys until it ends.
    void Rekey(const HmacKey& psk) noexcept;
    // Host: the pin is cleared, and `pin_first` says whether the next guest to commit is pinned (a visit pins its visitor;
    // its end unpins, and the hosting session's own pin_first_peer comes back).
    void Unpin(bool pin_first) noexcept;
    bool pin_first() const noexcept { return config_.pin_first_peer; }
    // Host: the current session ends at once (a visit is over): its keys are wiped, the state goes back to listening (a lost
    // event when it was connected), a late DATA of it is wrong_session. False when there was none.
    bool EndCurrent(std::uint64_t now_ms) noexcept;
    // Guest: the session stops for good (a visit is over and the link parks): no HELLO, no keepalive, every datagram dropped.
    void Stop() noexcept;
    // The current session's save-channel seal keys (SessionKeys::seal_*, ours to send with and the peer's): false (both
    // zeroed) without a current session.
    bool SealKeys(std::uint8_t (&tx)[kSealKeyBytes], std::uint8_t (&rx)[kSealKeyBytes]) const noexcept;
    LossMeter& loss() noexcept { return loss_; }
    JitterMeter& jitter() noexcept { return jitter_; }
    std::uint64_t last_tx_ms() const noexcept { return current_.last_tx_ms; }
    bool PopEvent(Event& out) noexcept;
    // Tests only: jump the current session's send sequence (exhaustion).
    void set_tx_seq_for_test(std::uint32_t seq) noexcept { current_.tx_seq = seq; }

private:
    struct Live {
        bool valid;
        std::uint64_t sid;
        HmacKey tx, rx;
        ReplayWindow window;
        SentRing sent;
        std::uint32_t tx_seq;
        std::uint64_t last_rx_ms, last_tx_ms, highest_rx_ms;
        bool ack_pending;
        std::uint64_t ack_since_ms;
        Endpoint endpoint;
        std::uint8_t ng[kNonceSize];
        std::uint8_t seal_tx[kSealKeyBytes], seal_rx[kSealKeyBytes];  // round 48 (M14 G24)
    };
    struct Pending {
        bool used;
        std::uint8_t ng[kNonceSize];
        SessionKeys keys;
        Endpoint endpoint;
        std::uint64_t created_ms;
        char build[kBuildSize + 1];
        std::uint8_t welcome[kLinkOverhead + kWelcomeBodySize];
    };
    struct RateEntry {
        bool used;
        std::uint64_t key;
        std::uint32_t milli_tokens;
        std::uint64_t last_ms;
    };

    void Push(const Event& event) noexcept;
    Event MakeEvent(EventKind kind) const noexcept;
    void Drop(DropReason reason) noexcept { ++stats_.drops[static_cast<unsigned>(reason)]; }
    bool Send(const Endpoint& to, const std::uint8_t* data, std::size_t size) noexcept;
    bool Random(std::uint8_t* out, std::size_t size) noexcept;
    bool SendOn(Live& live, PacketType type, const std::uint8_t* body, std::size_t size, std::uint32_t seq,
                std::uint64_t now_ms) noexcept;
    bool SendDataOn(Live& live, const std::uint8_t* body, std::size_t size, std::uint64_t now_ms) noexcept;
    Delivery Accept(Live& live, const Header& h, const std::uint8_t* data, std::uint64_t now_ms) noexcept;
    void SendReject(RejectReason reason, const HmacKey* key, const std::uint8_t* echo, const Endpoint& to) noexcept;
    bool SendUnauthReject(RejectReason reason, const Endpoint& to, std::uint64_t now_ms) noexcept;
    // Host.
    Delivery HostDatagram(const Header& h, const std::uint8_t* data, std::size_t size, const Endpoint& from,
                          std::uint64_t now_ms) noexcept;
    void HostHello(const Header& h, const std::uint8_t* data, std::size_t size, const Endpoint& from, std::uint64_t now_ms) noexcept;
    bool RateAllow(const Endpoint& from, std::uint64_t now_ms) noexcept;
    bool MacBudget(std::uint64_t now_ms) noexcept;
    bool GuestMacBudget(std::uint64_t now_ms) noexcept;
    bool Seen(const std::uint8_t* ng) const noexcept;
    void Commit(Pending& slot, const Endpoint& from, std::uint64_t now_ms) noexcept;
    void HostTimer(std::uint64_t now_ms) noexcept;
    // Guest.
    Delivery GuestDatagram(const Header& h, const std::uint8_t* data, std::size_t size, const Endpoint& from,
                           std::uint64_t now_ms) noexcept;
    void GuestWelcome(const Header& h, const std::uint8_t* data, std::size_t size, const Endpoint& from, std::uint64_t now_ms) noexcept;
    void GuestReject(const Header& h, const std::uint8_t* data, std::size_t size, const Endpoint& from, std::uint64_t now_ms) noexcept;
    int PendingNonce(const std::uint8_t* echo) const noexcept;
    void SendHello(std::uint64_t now_ms) noexcept;
    void SendConfirm(std::uint64_t now_ms) noexcept;
    void BeginConnecting(std::uint64_t now_ms, bool reconnect) noexcept;
    std::uint64_t HelloInterval(std::uint64_t now_ms) const noexcept;
    void GuestTimer(std::uint64_t now_ms) noexcept;
    void Exhausted(std::uint64_t now_ms) noexcept;
    void TimerLive(Live& live, std::uint64_t now_ms) noexcept;

    SessionConfig config_{};
    SessionIo io_{};
    HmacKey hs_{};
    LinkState state_ = LinkState::off;
    std::uint32_t session_number_ = 0;
    Live current_{};
    SessionStats stats_{};
    RttEstimator rtt_{};
    LossMeter loss_{};
    JitterMeter jitter_{};
    RejectReason reject_reason_ = RejectReason::none;
    bool reject_verified_ = false;
    char remote_build_[kBuildSize + 1]{};
    std::uint16_t remote_proto_ = 0;
    char warned_build_[kBuildSize + 1]{};
    // Host.
    Pending pending_[kPendingSlots]{};
    std::uint8_t seen_[kSeenRing][kNonceSize]{};
    unsigned seen_count_ = 0, seen_head_ = 0;
    RateEntry rate_[kRateTable]{};
    std::uint32_t mac_milli_tokens_ = kMacBudgetPerSec * 1000;
    std::uint64_t mac_last_ms_ = 0;
    std::uint32_t guest_mac_milli_tokens_ = kGuestMacPerSec * 1000;
    std::uint64_t guest_mac_last_ms_ = 0;
    bool unauth_sent_ = false;
    std::uint64_t unauth_last_ms_ = 0;
    std::uint64_t dup_confirm_last_ms_ = 0;
    bool committed_ = false;
    bool peer_closed_ = false;  // the current session ended by the peer's CLOSE (host)
    std::uint64_t last_commit_ms_ = 0;
    bool pinned_ = false;              // round 48 (M14 G24): pin_first_peer
    Endpoint pinned_peer_{};
    bool pin_event_sent_ = false;
    std::uint64_t pin_event_ms_ = 0;
    // Guest.
    Live next_{};  // handshake in progress
    std::uint8_t nonces_[kGuestNonces][kNonceSize]{};
    unsigned nonce_count_ = 0, nonce_head_ = 0;
    std::uint64_t connecting_since_ms_ = 0, next_hello_ms_ = 0;
    std::uint32_t attempt_ = 0;
    std::uint64_t confirm_sent_ms_ = 0;
    unsigned confirm_resends_ = 0;
    std::uint64_t hint_logged_ms_ = 0;
    bool hint_logged_ = false;
    // Scratch datagram (callers serialize every call).
    std::uint8_t scratch_[kLinkMaxDatagram]{};
    static constexpr unsigned kEvents = 32;
    Event events_[kEvents]{};
    unsigned event_head_ = 0, event_count_ = 0;
};

// More than two players (docs/coop-session.md "More than two players", stage 0): the host's star. One Session per guest
// slot, each with its own handshake, keys, replay window, RTT, stats and events; a datagram goes to the slot that owns
// its endpoint (HELLO) or its session id (CONFIRM / DATA), a HELLO from a new endpoint to a free slot. Input no slot owns
// goes to slot 0, which answers it as a lone Session would (REJECT busy / pinned, wrong_session). With pin_first_peer
// every slot pins its own first guest: the pinned set is "the first `guests` accounts". A guest keeps one Session.
// Pure and not thread safe, as Session.
inline constexpr std::uint64_t kSlotHoldMs = 5000;  // a pending HELLO of another endpoint keeps a free slot this long
// The first slot's guest is the partner the first-guest-only features work with (deliveries, BTs, bosses). When she has been
// gone this long and is not pinned, the next new guest gets her slot instead of a never used later one.
inline constexpr std::uint64_t kFirstSlotLostMs = 120000;
class SessionSet {
public:
    // Starts `guests` slots (clamped to 1..kMaxGuests) as hosts with the same config.
    void Start(const SessionConfig& config, const SessionIo& io, unsigned guests, std::uint64_t now_ms) noexcept;
    // The slot this datagram is for (0..guests()-1); the caller hands it to slot(i).OnDatagram.
    unsigned Route(const std::uint8_t* data, std::size_t size, const Endpoint& from, std::uint64_t now_ms) const noexcept;
    // Route + OnDatagram (tests, and callers that need nothing between them).
    Delivery OnDatagram(const std::uint8_t* data, std::size_t size, const Endpoint& from, std::uint64_t now_ms,
                        unsigned* slot = nullptr) noexcept;
    void OnTimer(std::uint64_t now_ms) noexcept;
    constexpr Session& slot(unsigned i) noexcept { return slots_[i]; }
    constexpr const Session& slot(unsigned i) const noexcept { return slots_[i]; }
    unsigned guests() const noexcept { return guests_; }
    unsigned connected() const noexcept;
    // Every slot pinned (pin_first_peer): the session is full for good.
    bool AllPinned() const noexcept;
    // Keeps `slot` for one guest until until_ms (moving a later guest to a better slot: the caller ends her old session and
    // the slot's, she reconnects at once): a HELLO from that endpoint goes to `slot`, and nobody else gets it. Pending
    // handshakes in the slot are dropped. One reservation at a time: a new one replaces the old. It ends by itself when she
    // is connected there, or at until_ms.
    void Reserve(unsigned slot, const Endpoint& endpoint, std::uint64_t until_ms) noexcept;
    bool Reserved(unsigned slot, std::uint64_t now_ms) const noexcept;
    // A slot somebody new could take now: not connected, not pinned, not kept for another guest (Join Game's rule).
    bool HasFreeSlot(std::uint64_t now_ms) const noexcept;

private:
    Session slots_[kMaxGuests]{};
    unsigned guests_ = 1;
    unsigned reserved_slot_ = 0;
    Endpoint reserved_for_{};
    std::uint64_t reserved_until_ms_ = 0;  // 0: none
};

} // namespace stcoop::link
