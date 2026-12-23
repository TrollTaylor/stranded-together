#include "link.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

#include "log.hpp"
#include "native_ui.hpp"
#include "net_stats_rules.hpp"
#include "players_rules.hpp"
#include "visit_rules.hpp"   // friendly visits (review): VisitPeerOk
#include "redact_rules.hpp"
#include "star_queue.hpp"
#include "steam_owner.hpp"
#include "stcoop/link_crypto.hpp"
#include "stcoop/link_protocol.hpp"
#include "stcoop/link_seal.hpp"
#include "stcoop/link_session.hpp"
#include "stcoop/steam_join_code.hpp"
#include "stcoop/steam_net_callbacks.hpp"
#include "stcoop/steam_net_dispatch.hpp"
#include "stcoop/steam_transport.hpp"
#include "stcoop/udp_transport.hpp"

#ifndef ST_BUILD_ID
#define ST_BUILD_ID "dev"
#endif

namespace st::link {
namespace {

namespace lk = stcoop::link;
namespace lab = stcoop::lab;

constexpr std::uint32_t kIdleMs = 20;

SRWLOCK g_tx = SRWLOCK_INIT;  // session
SRWLOCK g_rx = SRWLOCK_INIT;  // received pose queue
// More than two players, stage 0 (max_players=3 on a host; docs/coop-session.md "More than two players"): the star. The
// host's SessionSet holds one session per guest slot; slot 0 IS g_session (guest 1, the partner of every other module, all
// of whose state below is unchanged), slots 1.. are the further guests (g_star_peers). A two-player game (every guest, a host
// with max_players 2) only ever uses slot 0, exactly as the lone session it was.
lk::SessionSet g_set;
lk::Session& g_session = g_set.slot(0);
std::uint8_t g_body[lk::kLinkMaxBody];
bool g_star = false;          // a host with max_players > 2 (Start; never changes after)
unsigned g_players = 2;       // the host's max_players (Info::players)
struct StarPeer {
    lk::ReliableSender rel_tx[lk::kReliableChannels];
    lk::ReliableReceiver rel_rx[lk::kReliableChannels];
    std::uint32_t generation = 0;
    wire::NameFrame name;     // under g_tx
    bool have_name = false;
    // The host's messages to her (channels 1, 3, 6) that wait for room in the channel's window (StarQueueLocked). When that is
    // full too, a message to every guest is lost for her: `overflow`; she gets none of them until the queue has emptied, and then
    // `resync` moves, which tells the modules to send her their whole state again (link::ResyncEpoch).
    star::OutFifo* out = nullptr;
    bool overflow = false;
    std::uint32_t resync = 0;
    std::uint64_t sent = 0, lost = 0, overflows = 0;  // messages queued for her, lost in an overflow, overflows (all sessions)
};
StarPeer g_star_peers[lk::kMaxGuests];  // [0] unused: slot 0's state is the globals below
// The first guest missed a message to every guest: the others took it while her line was lost. When the same link session comes back
// her resync epoch moves (StarIdle), as a further guest's does. Under g_tx; both stay 0 with two players.
bool g_star0_missed = false;
std::uint32_t g_star0_resync = 0;
// Her messages the game's modules may see (players_rules.hpp AcceptFromLater), for the Pop* calls. Under g_star_in_lock: taken inside
// g_tx or alone, nothing inside it. Allocated by StartLink for a host of more than two players, never freed.
SRWLOCK g_star_in_lock = SRWLOCK_INIT;
star::InFifo* g_star_in[lk::kMaxGuests] = {};
unsigned g_star_next = 1;                 // under g_star_in_lock: the further guest whose turn is first at the next Pop*
players::Open g_star_open = players::kOpen;  // what is ready for further guests (changed by the unit tests only: TestOpenStar)
thread_local unsigned g_rx_slot = 0;      // RxSlot: the guest slot of the record the last Pop* of this thread returned
volatile LONG64 g_star_rx[lk::kMaxGuests] = {};           // host: presence frames received per slot
volatile LONG64 g_star_relayed_from[lk::kMaxGuests] = {}; // host: RELAYED messages sent with frames of this slot
volatile LONG64 g_star_relayed_to[lk::kMaxGuests] = {};   // host: RELAYED messages sent to this slot
volatile LONG64 g_star_dropped_rel = 0;                   // host: a further guest's messages no module may see yet (dropped)
volatile LONG64 g_star_tx_full = 0;                       // host: datagrams to further guests Steam's send ring had no room for
// What was dropped, by magic (under g_tx): the stats line names them.
struct StarDrop {
    std::uint32_t magic = 0;
    std::uint64_t n = 0;
};
StarDrop g_star_drops[16];
void StarDropLocked(const std::uint8_t* d, std::size_t n) noexcept {
    InterlockedIncrement64(&g_star_dropped_rel);
    const std::uint32_t magic = star::MagicOf(d, n);
    for (StarDrop& s : g_star_drops)
        if (s.magic == magic || !s.n) {
            s.magic = magic;
            ++s.n;
            return;
        }
}
// Where each guest is (her newest STP1), per slot (GuestPlace, and the relay thinning: players_rules.hpp RelayThin, five or more
// players only), and each pair's counter. Under g_tx.
struct StarPlace {
    double x = 0, y = 0, z = 0;
    std::uint64_t ms = 0;  // 0: unknown
};
StarPlace g_star_place[lk::kMaxGuests];
players::RelayThin g_star_thin[lk::kMaxGuests][lk::kMaxGuests];
volatile LONG64 g_star_thinned = 0;  // frames not relayed because of the distance
bool g_relay_thin = true;            // session.ini relay_thin (Start; never changes after)
// A guest: RELAYED frames received per origin player (0..kMaxGuests) and each origin's newest name.
volatile LONG64 g_relayed_rx[lk::kMaxGuests + 1] = {};
SRWLOCK g_relay_lock = SRWLOCK_INIT;
wire::NameFrame g_relay_name[lk::kMaxGuests + 1];
bool g_have_relay_name[lk::kMaxGuests + 1] = {};
std::uint32_t g_relay_name_generation[lk::kMaxGuests + 1] = {};
static_assert(lab::SteamAcceptPolicy::kMaxPeers == lk::kMaxGuests, "the Steam accept policy's peer set is the host's guest slots");
static_assert(kMaxGuests == lk::kMaxGuests && kMaxPlayers == lk::kMaxPlayers, "link.hpp's player counts are the protocol's");
static_assert(star::kReliableMax == lk::kMaxReliableMessage, "star_queue.hpp keeps link_protocol.hpp's message size");

lab::UdpTransport g_udp;
bool g_test_impair_allowed = false;  // hidden runs only (dllmain: automation::Enabled()): the test_net_* impairment
lab::SteamTransport g_steam;
bool g_use_steam = false;
bool g_host = false;
volatile long g_running = 0;
volatile long g_failed = 0;
char g_fail_reason[96] = {};
SRWLOCK g_reason_lock = SRWLOCK_INIT;
void SetReason(const char* text) noexcept {
    AcquireSRWLockExclusive(&g_reason_lock);
    std::snprintf(g_fail_reason, sizeof(g_fail_reason), "%s", text);
    ReleaseSRWLockExclusive(&g_reason_lock);
}

// Round 49 (M15 G131, M2 G10, docs/coop-session.md "Steam networking"): a failed Steam transport (resolve timeout, Steam not
// ready, a fault inside steamclient) is stopped and started again by the restart thread after lab::RestartDelayMs (5 s up to
// 60 s); a fault restarts at most lab::kMaxFaultRestarts times a run. The link session itself keeps its state meanwhile.
lab::SteamTransportConfig g_steam_config{};
lab::SteamSink g_steam_sink{};
HANDLE g_restart_event = nullptr;
volatile long g_restart_fault = 0;    // the failure to restart was a fault
volatile long g_restart_pending = 0;  // failed, a restart is due: state "retrying"
volatile long g_restart_stop = 0;     // the game shuts down: no restart
volatile long g_restart_attempt = 0;  // attempts since the transport was last ready (the backoff)
volatile long g_restarts = 0, g_fault_restarts = 0;

// Round 49 (M15 G131; M2 G07 / G15): the link's diagnostics (net_stats_rules.hpp), from the transport thread's idle tick:
// rates over 2 s for link-status.json, a '[link] stats' line every 10 s, the time spent connecting.
constexpr std::uint64_t kRateWindowMs = 2000, kStatsLineMs = 10000;
SRWLOCK g_stats_lock = SRWLOCK_INIT;
netstats::Rates g_rates;                 // the newest 2 s window (under g_stats_lock)
std::uint32_t g_loss_permille = 0, g_jitter_ms = 0;
netstats::Counters g_rate_base{}, g_line_base{};
std::uint64_t g_rate_base_ms = 0, g_line_base_ms = 0;
std::uint64_t g_connecting_since_ms = 0;  // the link left connected (or started) without being connected again; 0 = connected
volatile LONG64 g_paced = 0;              // idle ticks whose reliable packets Steam's pending bytes cut down
char g_reject[24] = {};                   // the newest refusal's reason name (under g_stats_lock)

char g_secret[lk::kSecretChars] = {};
bool g_secret_valid = false;

// Received pose queue (latest 64).
struct Rx {
    wire::Pose pose;
    std::uint64_t ms;
    std::uint32_t generation;
};
std::uint32_t g_generation = 0;
Rx g_queue[64];
unsigned g_q_head = 0, g_q_count = 0;
std::uint32_t g_last_rx_seq = 0;
bool g_have_rx_seq = false;
// Joint frames (STJ1): a small queue of their own (each ~1.3 KB decoded), own seq state.
struct RxJ {
    wire::JointFrame f;
    std::uint64_t ms;
    std::uint32_t generation;
};
constexpr unsigned kJQueue = 8;
RxJ g_jqueue[kJQueue];
unsigned g_jq_head = 0, g_jq_count = 0;
std::uint32_t g_last_rx_jseq = 0;
bool g_have_rx_jseq = false;

// More than two players: the presence of every player past the first partner, one per player number p (0 the host, 1..7 a guest
// slot + 1, the RELAYED origin). A host fills p = 2.. from her own frames (StarDatagram), a guest every p the host relays. Poses
// and joint frames with their own newer-seq filters: another session of that player, or her new game (players_rules.hpp TakeSeq),
// starts them over with a new `epoch` (the caller's generation; from one counter for all players, so a caller that moves from one
// player to another sees a new one too). Under g_relay_lock (taken inside g_tx or alone, never the other way).
struct ExtraRx {
    Rx q[32];
    unsigned head = 0, count = 0;
    std::uint32_t last_seq = 0;
    bool have_seq = false;
    RxJ jq[4];
    unsigned jhead = 0, jcount = 0;
    std::uint32_t last_jseq = 0;
    bool have_jseq = false;
    std::uint32_t src_gen = 0;   // the source's session generation
    std::uint32_t epoch = 0;     // moved by every start over; 0: no frame of this player yet
    std::uint32_t joint_ms = 0;  // the newest joint frame's sender clock
    double joint_period = 0;     // how far apart they are (JointPeriod), 0 unknown
    std::uint64_t last_ms = 0;   // NowMs() of the newest frame taken
    std::uint64_t poses = 0, joints = 0;
    unsigned restarts = 0;       // the same source started over (players_rules.hpp TakeSeq)
    bool restart_note = false;   // one log line owed (the game thread's GetExtraInfo)
    std::uint32_t restart_seq = 0, restart_last = 0;
};
ExtraRx g_extra[lk::kMaxPlayers];
std::uint32_t g_extra_epoch = 0;
unsigned g_extra_first = 0;  // FirstExtra's player (0: none yet)
// Each player's gear frames (layout STC1, resource STR1, look STV1) as they came, for the body that wears them. The oldest goes
// when full: every one of them comes again within seconds.
struct ExtraRawQ {
    struct Raw {
        std::uint8_t bytes[star::kFrameMax];
        std::uint16_t size;
        std::uint32_t generation;
    };
    Raw q[12];
    unsigned head = 0, count = 0;
};
ExtraRawQ g_extra_raw[lk::kMaxPlayers];

// Name tags (STN1). Our own name: written by the game thread (SetLocalName), read under g_tx
// by the senders. The schedule counter is per session (reset on a new session).
char g_local_name[wire::kMaxNameBytes + 1] = {};
std::uint8_t g_local_name_len = 0;
bool g_name_send = false;
std::uint32_t g_name_version = 0, g_name_sent_version = 0;
std::uint32_t g_name_sends = 0;  // pose datagrams sent this session (the STN1 schedule)
// The partner's name (under g_rx), cleared on a new session.
wire::NameFrame g_peer_name;
bool g_have_peer_name = false;
std::uint32_t g_peer_name_generation = 0;
// Gear layout frames (STC1): a small queue of their own, own seq state.
struct RxG {
    wire::GearFrame f;
    std::uint64_t ms;
    std::uint32_t generation;
};
constexpr unsigned kGQueue = 4;
RxG g_gqueue[kGQueue];
unsigned g_gq_head = 0, g_gq_count = 0;
std::uint32_t g_last_rx_gseq = 0;
bool g_have_rx_gseq = false;
// Gear resource entries (STR1): idempotent, so no sequence filter; newest wins when full.
struct RxR {
    wire::GearRes r;
    std::uint32_t generation;
};
constexpr unsigned kRQueue = 16;
RxR g_rqueue[kRQueue];
unsigned g_rq_head = 0, g_rq_count = 0;
// Gear look (STV1) and gear pose (STK1) frames: idempotent per item (the newest wins), no sequence
// filter; small queues, newest wins when full.
struct RxV {
    wire::GearLook l;
    std::uint32_t generation;
};
constexpr unsigned kVQueue = 16;
RxV g_vqueue[kVQueue];
unsigned g_vq_head = 0, g_vq_count = 0;
struct RxK {
    wire::GearPose p;
    std::uint32_t generation;
};
constexpr unsigned kKQueue = 8;  // four pose streams (round 29 O2: the Odradek arm and body too), drained every tick
RxK g_kqueue[kKQueue];
unsigned g_kq_head = 0, g_kq_count = 0;
// Vehicle frames (STM1, docs/real-partner-body.md section 22): a small queue of their own (each ~1.8 KB decoded),
// own "newer seq" filter.
struct RxM {
    wire::VehicleFrame f;
    std::uint32_t generation;
};
constexpr unsigned kMQueue = 8;
RxM g_mqueue[kMQueue];
unsigned g_mq_head = 0, g_mq_count = 0;
std::uint32_t g_last_rx_mseq = 0;
bool g_have_rx_mseq = false;
volatile LONG64 g_rx_vehicle = 0, g_tx_vehicle = 0;
// Driven / parked vehicle frames (STD1, vehicle_wire.hpp; the real shared vehicles' drive module): raw bytes (the magic and
// one of the two sizes checked here, the strict decoder runs on the game thread), oldest first; when full the oldest goes.
// No sequence filter: the receiver keeps its own per vehicle.
constexpr std::size_t kDriveMax = 172;  // vwire::kMaxDriveFrameSize
struct RxD {
    std::uint8_t bytes[kDriveMax];
    std::uint8_t size;
    std::uint32_t generation;
};
constexpr unsigned kDQueue = 64;
RxD g_dqueue[kDQueue];
unsigned g_dq_head = 0, g_dq_count = 0;
volatile LONG64 g_rx_drive = 0, g_tx_drive = 0, g_rx_drive_dropped = 0;
bool LooksLikeDriveFrame(const std::uint8_t* d, std::size_t n) noexcept {
    return d && (n == 124 || n == kDriveMax) && d[0] == 'S' && d[1] == 'T' && d[2] == 'D' && d[3] == '1';
}

// The Fun modes' state frames (STF1, fun_rules.hpp) as they came, with the player they are from and that link session's
// generation (of a player whose frames the host relays: ExtraEpoch, which moves when she starts over), for PopFun (game thread, which decodes them). Under g_fun_lock: taken inside g_tx or alone, nothing inside it.
// A full queue drops the oldest: the newest state counts, and an event is in every frame for 2 s.
constexpr std::size_t kFunMax = 112;  // fun::kStfMax
struct RxFun {
    std::uint8_t bytes[kFunMax];
    std::uint8_t size;
    std::uint8_t p;
    std::uint32_t generation;
};
constexpr unsigned kFunQueue = 64;  // seven players at 30 Hz: a hitch of 0.3 s loses nothing
SRWLOCK g_fun_lock = SRWLOCK_INIT;
RxFun g_fun_q[kFunQueue];
unsigned g_fun_head = 0, g_fun_count = 0;
bool LooksLikeFunFrame(const std::uint8_t* d, std::size_t n) noexcept {
    return d && n >= 48 && n <= kFunMax && d[0] == 'S' && d[1] == 'T' && d[2] == 'F' && d[3] == '1';
}
// Transport thread. `p`: the player the frame is from (0 the host, 1..7 the guests).
void FunTake(const std::uint8_t* d, std::size_t n, unsigned p, std::uint32_t generation) noexcept {
    if (!LooksLikeFunFrame(d, n) || p > lk::kMaxGuests) return;
    AcquireSRWLockExclusive(&g_fun_lock);
    RxFun& slot = g_fun_q[(g_fun_head + g_fun_count) % kFunQueue];
    std::memcpy(slot.bytes, d, n);
    slot.size = static_cast<std::uint8_t>(n);
    slot.p = static_cast<std::uint8_t>(p);
    slot.generation = generation;
    if (g_fun_count < kFunQueue) ++g_fun_count;
    else g_fun_head = (g_fun_head + 1) % kFunQueue;
    ReleaseSRWLockExclusive(&g_fun_lock);
}

// The reliable ordered channel (docs/link-protocol.md "Reliable channel"; under g_tx with the session):
// channel 2 (wire::kSpeechChannel) carries STS1. Reset on every new session.
lk::ReliableSender g_rel_tx[lk::kReliableChannels];
lk::ReliableReceiver g_rel_rx[lk::kReliableChannels];
// Received speech frames (under g_rx), in delivery order.
struct RxS {
    wire::Speech s;
    std::uint32_t generation;
};
constexpr unsigned kSQueue = 32;
RxS g_squeue[kSQueue];
unsigned g_sq_head = 0, g_sq_count = 0;
volatile LONG64 g_rx_speech = 0, g_tx_speech = 0, g_rx_speech_bad = 0;
// Received save transfer messages (STX1, channel 4; under g_save_lock, taken inside g_tx or alone, never the other
// way round), in delivery order. The sink (SetSaveSink) is called outside every lock.
struct RxSave {
    std::uint8_t bytes[lk::kMaxReliableMessage];
    std::uint16_t size;
    std::uint32_t generation;
};
constexpr unsigned kSaveQueue = 64;
SRWLOCK g_save_lock = SRWLOCK_INIT;
RxSave g_save_q[kSaveQueue];
unsigned g_save_head = 0, g_save_count = 0;
SaveSink g_save_sink = nullptr;
void* g_save_ctx = nullptr;
volatile long g_save_burst = 0;
volatile LONG64 g_rx_save = 0, g_tx_save = 0;
// Round 48 (M14 G24): channel 4 sealed with AES-256-GCM in UDP mode (stcoop/link_seal.hpp; Steam encrypts its own
// traffic). The keys come with each link session (SessionKeys::seal_*); under g_tx. Lines through LogLater (no file I/O
// under g_tx); steam_invite's tick flushes them.
lk::ChannelSeal g_seal;
bool g_seal_wanted = false;                 // the UDP transport
std::uint32_t g_seal_session = 0;           // the link session the seal belongs to
bool g_seal_tx_logged = false, g_seal_rx_logged = false;
std::uint8_t g_seal_buf[lk::kMaxReliableMessage];  // under g_tx: a sealed message on its way in or out
volatile LONG64 g_seal_failed = 0, g_seal_refused = 0;
// More than two players, stage 1: a host's further guest slots get the host's save too (coop_session.cpp, one STX1 sender per
// guest): each slot's channel 4 has its own seal (its own session's keys) and a receive queue of its own (her WANT / RESULT /
// GSTATE / STATE). Under g_tx. [0] unused: slot 0 is the globals above.
struct StarSave {
    lk::ChannelSeal seal;
    std::uint32_t seal_session = 0;
    bool tx_logged = false, rx_logged = false;
    RxSave q[16];
    unsigned head = 0, count = 0;
    std::uint64_t sent = 0, received = 0;
};
StarSave g_star_save[lk::kMaxGuests];
// More than two players, stage 1: the host's newest HELLO / CAPS / CAPS3 (players_rules.hpp KeptForLateGuest), queued again
// for a further guest whose link session starts after the host sent them. Under g_tx.
struct KeptScene {
    std::uint8_t bytes[64];
    std::uint16_t size = 0;
};
KeptScene g_kept_scene[players::kKeptMessages];
volatile LONG64 g_star_scene_sent = 0;
// Received vehicle events (SVM1, channel 3; vehicle_wire.hpp; under g_veh_lock, taken inside g_tx or alone, never the other
// way round), in delivery order, for PopVehicleEvent (game thread).
constexpr unsigned kVehQueue = 64;
SRWLOCK g_veh_lock = SRWLOCK_INIT;
RxSave g_veh_q[kVehQueue];
unsigned g_veh_head = 0, g_veh_count = 0;
volatile LONG64 g_rx_veh_events = 0, g_tx_veh_events = 0;
// Received world events (SWS1, channel 1; world_wire.hpp), the same way (under g_world_lock, taken inside g_tx or alone).
constexpr unsigned kWorldQueue = 64;
SRWLOCK g_world_lock = SRWLOCK_INIT;
RxSave g_world_q[kWorldQueue];
unsigned g_world_head = 0, g_world_count = 0;
volatile LONG64 g_rx_world_events = 0, g_tx_world_events = 0;
// Received assets (STT1, channel 5; texture_wire.hpp), the same way (under g_asset_lock, taken inside g_tx or alone).
constexpr unsigned kAssetQueue = 64;
SRWLOCK g_asset_lock = SRWLOCK_INIT;
RxSave g_asset_q[kAssetQueue];
unsigned g_asset_head = 0, g_asset_count = 0;
volatile LONG64 g_rx_assets = 0, g_tx_assets = 0;
// Received combat messages (SCB1, channel 6; docs/enemy-sync.md), the same way (under g_combat_lock, taken inside g_tx or alone).
constexpr unsigned kCombatQueue = 64;
SRWLOCK g_combat_lock = SRWLOCK_INIT;
RxSave g_combat_q[kCombatQueue];
unsigned g_combat_head = 0, g_combat_count = 0;
volatile LONG64 g_rx_combat = 0, g_tx_combat = 0;
// SOD1 (round 28 O3, odradek_sync.cpp): the channel 6 messages starting "SOD1", their own queue (under g_combat_lock).
constexpr unsigned kOdraQueue = 8;
RxSave g_odra_q[kOdraQueue];
unsigned g_odra_head = 0, g_odra_count = 0;
volatile LONG64 g_rx_odra = 0, g_odra_dropped = 0, g_odra_oversize = 0;
// Received BTS1 (round 28 lane B1, bt_sync.cpp): split out of the combat queue in DrainCombatLocked (SCB1's consumers would count
// them as bad), oldest dropped when full (counted). Under g_bt_lock (taken inside g_combat_lock).
constexpr unsigned kBtQueue = 32;
constexpr std::size_t kBtMax = 256;
struct RxBt {
    std::uint8_t bytes[kBtMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_bt_lock = SRWLOCK_INIT;
RxBt g_bt_q[kBtQueue];
unsigned g_bt_head = 0, g_bt_count = 0;
volatile LONG64 g_rx_bt = 0, g_rx_bt_dropped = 0;
// Received SCN1 (round 32 B, scene_sync.cpp, docs/real-partner-body.md section 44): split out the same way, 16 deep, at most
// kSceneMax bytes (a larger one is dropped on receipt, counted). Under g_scn_lock (taken inside the channel 6 queue's lock).
constexpr unsigned kScnQueue = 16;
struct RxScn {
    std::uint8_t bytes[kSceneMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_scn_lock = SRWLOCK_INIT;
RxScn g_scn_q[kScnQueue];
unsigned g_scn_head = 0, g_scn_count = 0;
volatile LONG64 g_rx_scn = 0, g_rx_scn_dropped = 0;
// Received BST1 (round 34 F, boss_sync.cpp): split out the same way, 8 deep, at most kBossMax bytes. Under g_bst_lock (taken inside
// the channel 6 queue's lock).
constexpr unsigned kBstQueue = 8;
struct RxBst {
    std::uint8_t bytes[kBossMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_bst_lock = SRWLOCK_INIT;
RxBst g_bst_q[kBstQueue];
unsigned g_bst_head = 0, g_bst_count = 0;
volatile LONG64 g_rx_bst = 0, g_rx_bst_dropped = 0;
// Received BHT1 (round 35 S1, boss_share.cpp: the guest's hits on the shared Cliff and the host's results): their own queue, 16
// deep, so boss_sync's 1 Hz BST1 drain never delays or drops a hit. Under g_bst_lock too.
constexpr unsigned kBhtQueue = 16;
RxBst g_bht_q[kBhtQueue];
unsigned g_bht_head = 0, g_bht_count = 0;
volatile LONG64 g_rx_bht = 0, g_rx_bht_dropped = 0;
// Received ORD1 (round 39 G40, order_relay.cpp: the host's orders): split out the same way, 4 deep (the oldest dropped: only the
// newest matters), at most kOrdersMax bytes. Under g_ord_lock (taken inside the channel 6 queue's lock).
constexpr unsigned kOrdQueue = 4;
struct RxOrd {
    std::uint8_t bytes[kOrdersMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_ord_lock = SRWLOCK_INIT;
RxOrd g_ord_q[kOrdQueue];
unsigned g_ord_head = 0, g_ord_count = 0;
volatile LONG64 g_rx_ord = 0, g_rx_ord_dropped = 0;
// Received SUB1 (round 39 G48, sub_relay.cpp: the host's subtitle lines): split out the same way, 16 deep (the oldest dropped),
// at most kSubMax bytes. Under g_sub_lock (taken inside the channel 6 queue's lock).
constexpr unsigned kSubQueue = 16;
struct RxSub {
    std::uint8_t bytes[kSubMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_sub_lock = SRWLOCK_INIT;
RxSub g_sub_q[kSubQueue];
unsigned g_sub_head = 0, g_sub_count = 0;
volatile LONG64 g_rx_sub = 0, g_rx_sub_dropped = 0;
// Received PNG1 (round 41 M7 G60, ping_relay.cpp: the partner's pings): split out the same way, 8 deep (the oldest dropped), at
// most kPingMax bytes. Under g_png_lock (taken inside the channel 6 queue's lock).
constexpr unsigned kPngQueue = 8;
struct RxPng {
    std::uint8_t bytes[kPingMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_png_lock = SRWLOCK_INIT;
RxPng g_png_q[kPngQueue];
unsigned g_png_head = 0, g_png_count = 0;
volatile LONG64 g_rx_png = 0, g_rx_png_dropped = 0;
// Received HEY1 (round 42, the Hey relay, hey_relay.cpp: the partner's 'Hey' call): split out the same way, 8 deep (the oldest
// dropped), at most kHeyMax bytes. Under g_hey_lock.
constexpr unsigned kHeyQueue = 8;
struct RxHey {
    std::uint8_t bytes[kHeyMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_hey_lock = SRWLOCK_INIT;
RxHey g_hey_q[kHeyQueue];
unsigned g_hey_head = 0, g_hey_count = 0;
volatile LONG64 g_rx_hey = 0, g_rx_hey_dropped = 0;
// Friendly visits (visit.cpp): VIS1 messages on channel 6 (the host's visit INFO / END, visit_rules.hpp), split out the same
// way, 4 deep (the oldest dropped), at most kVisitMax bytes. Under g_vis_lock.
constexpr unsigned kVisQueue = 4;
struct RxVis {
    std::uint8_t bytes[kVisitMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_vis_lock = SRWLOCK_INIT;
RxVis g_vis_q[kVisQueue];
unsigned g_vis_head = 0, g_vis_count = 0;
volatile LONG64 g_rx_vis = 0, g_rx_vis_dropped = 0;
// Friendly visits: a visitor's link held back at boot (visit=1: no host yet; Retarget starts it), a host's visit in progress
// (VisitBegin: the per-visit key and pin; VisitEnd: the friend key back). Game thread (visit.cpp) under g_tx for the session.
volatile long g_link_held = 0;
Config g_held_cfg;
bool g_visit_host = false;
std::uint64_t g_visit_expect = 0;  // (review) the joiner the host checked (VisitBegin; 0 = the test broker): under g_tx
bool g_pin_default = false;  // the hosting session's own pin_first_peer (Start)
// Friendly visits (review): the name every PeerName caller shows while a visit runs (SetShownName)
SRWLOCK g_shown_lock = SRWLOCK_INIT;
bool g_shown_on = false;
char g_shown_name[64] = {};
// Received THR1 (round 46 M12 G101, throw_sync.cpp: the partner's throw samples): split out the same way, 64 deep (the oldest
// dropped), at most kThrowMax bytes. Under g_thr_lock.
constexpr unsigned kThrQueue = 64;
struct RxThr {
    std::uint8_t bytes[kThrowMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_thr_lock = SRWLOCK_INIT;
RxThr g_thr_q[kThrQueue];
unsigned g_thr_head = 0, g_thr_count = 0;
volatile LONG64 g_rx_thr = 0, g_rx_thr_dropped = 0;
// Received BAG1 (round 43 M9 G68, world_cargo.cpp: the partner's census of cargo on the ground, the guest's pick-up requests,
// the host's answers): split out the same way, 16 deep (the oldest dropped), at most kWorldCargoMax bytes. Under g_bag_lock.
constexpr unsigned kBagQueue = 16;
struct RxBag {
    std::uint8_t bytes[kWorldCargoMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_bag_lock = SRWLOCK_INIT;
RxBag g_bag_q[kBagQueue];
unsigned g_bag_head = 0, g_bag_count = 0;
volatile LONG64 g_rx_bag = 0, g_rx_bag_dropped = 0;
// Received BOT1 (round 44 M10 G75, bot_share.cpp: the host's bots out of their hangars): split out the same way, 8 deep (the
// oldest dropped), at most kBotMax bytes. Under g_bot_lock.
constexpr unsigned kBotQueue = 8;
struct RxBot {
    std::uint8_t bytes[kBotMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_bot_lock = SRWLOCK_INIT;
RxBot g_bot_q[kBotQueue];
unsigned g_bot_head = 0, g_bot_count = 0;
volatile LONG64 g_rx_bot = 0, g_rx_bot_dropped = 0;
// Received LDG1 (round 42 M8 G63, res_ledger.cpp: the guest's spends, the host's answers): split out the same way, 16 deep (the
// oldest dropped; the guest resends what was not answered), at most kLedgerMax bytes. Under g_ldg_lock.
constexpr unsigned kLdgQueue = 16;
struct RxLdg {
    std::uint8_t bytes[kLedgerMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_ldg_lock = SRWLOCK_INIT;
RxLdg g_ldg_q[kLdgQueue];
unsigned g_ldg_head = 0, g_ldg_count = 0;
volatile LONG64 g_rx_ldg = 0, g_rx_ldg_dropped = 0;
// Received BBS1 (round 42 M8 G64, bb_state.cpp: the partner's BB state): split out the same way, 4 deep (the oldest dropped: only
// the newest state matters), at most kBbMax bytes. Under g_bbs_lock.
constexpr unsigned kBbsQueue = 4;
struct RxBbs {
    std::uint8_t bytes[kBbMax];
    std::uint16_t size;
    std::uint32_t generation;
};
SRWLOCK g_bbs_lock = SRWLOCK_INIT;
RxBbs g_bbs_q[kBbsQueue];
unsigned g_bbs_head = 0, g_bbs_count = 0;
volatile LONG64 g_rx_bbs = 0, g_rx_bbs_dropped = 0;
// The combat frames (SEH1 the beacon, SEN1 enemy states, SEP1 enemy poses, SFX1 shots; docs/enemy-sync.md): raw bytes per kind
// (the magic and the size bound checked here, the strict decoders run on the game thread), oldest first; when full the oldest
// goes (counted). Queues of 2 / 8 / 16 / 32 / 4 / 4 (SEH1, SEN1, SEP1, SFX1, SPV1, SBS1). Under g_rx.
constexpr std::size_t kCombatFrameMax = 1024;
struct RxC {
    std::uint8_t bytes[kCombatFrameMax];
    std::uint16_t size;
    std::uint32_t generation;
};
constexpr unsigned kCKinds = 6, kCQueueMax = 32;
constexpr unsigned kCQueueCap[kCKinds] = {2, 8, 16, 32, 4, 4};  // round 35 S1: SBS1 (the shared boss) 4
RxC g_cqueue[kCKinds][kCQueueMax];
unsigned g_cq_head[kCKinds] = {}, g_cq_count[kCKinds] = {};
volatile LONG64 g_rx_cframes[kCKinds] = {}, g_tx_cframes[kCKinds] = {}, g_rx_cdropped[kCKinds] = {};
int CombatKindOf(const std::uint8_t* d, std::size_t n) noexcept {
    if (!d || n < 8 || n > kCombatFrameMax || d[0] != 'S') return -1;
    if (d[1] == 'E' && d[2] == 'H' && d[3] == '1') return n == 24 ? 0 : -1;
    if (d[1] == 'E' && d[2] == 'N' && d[3] == '1') return 1;
    if (d[1] == 'E' && d[2] == 'P' && d[3] == '1') return 2;
    if (d[1] == 'F' && d[2] == 'X' && d[3] == '1') return 3;
    if (d[1] == 'P' && d[2] == 'V' && d[3] == '1') return n == 32 ? 4 : -1;
    if (d[1] == 'B' && d[2] == 'S' && d[3] == '1') return n >= 60 ? 5 : -1;  // round 35 S1: SBS1 (boss_share_rules.hpp)
    return -1;
}
// Hidden tests (TestBlackout): received datagrams are dropped until this NowMs().
volatile LONG64 g_blackout_until = 0, g_blackout_dropped = 0;

// Under g_tx: in-order channel 4 messages into the save queue while it has room (the rest stays in the receiver).
void DrainSaveLocked(std::uint64_t now, std::uint32_t generation) noexcept {
    AcquireSRWLockExclusive(&g_save_lock);
    std::size_t got = 0;
    while (g_save_count < kSaveQueue) {
        RxSave& slot = g_save_q[(g_save_head + g_save_count) % kSaveQueue];
        if (g_seal_wanted) {
            // Round 48 (M14 G24): UDP: every channel 4 message is sealed; one that does not open is dropped (counted).
            if (!g_rel_rx[lk::kSaveChannel].Drain(g_seal_buf, sizeof(g_seal_buf), got, now)) break;
            std::size_t plain = 0;
            const lk::OpenResult r = g_seal.Open(g_seal_buf, got, slot.bytes, sizeof(slot.bytes), plain);
            if (r != lk::OpenResult::ok) {
                const LONG64 n = InterlockedIncrement64(&g_seal_failed);
                if (n == 1 || n % 100 == 0)
                    LogLater("[link] channel 4: a sealed message (%zu B) did not open (%s; %lld so far): dropped", got, lk::OpenResultName(r),
                             static_cast<long long>(n));
                continue;
            }
            if (!g_seal_rx_logged) {
                g_seal_rx_logged = true;
                LogLater("[link] channel 4: first sealed message opened in session %u (%zu B -> %zu B, AES-256-GCM)", g_seal_session, got, plain);
            }
            got = plain;
        } else if (!g_rel_rx[lk::kSaveChannel].Drain(slot.bytes, sizeof(slot.bytes), got, now)) {
            break;
        }
        slot.size = static_cast<std::uint16_t>(got);
        slot.generation = generation;
        ++g_save_count;
        InterlockedIncrement64(&g_rx_save);
    }
    ReleaseSRWLockExclusive(&g_save_lock);
}

// Under g_tx: in-order channel 3 messages into the vehicle event queue while it has room (the rest stays in the receiver).
void DrainVehicleEventsLocked(std::uint64_t now, std::uint32_t generation) noexcept {
    AcquireSRWLockExclusive(&g_veh_lock);
    std::size_t got = 0;
    while (g_veh_count < kVehQueue) {
        RxSave& slot = g_veh_q[(g_veh_head + g_veh_count) % kVehQueue];
        if (!g_rel_rx[kVehicleEventChannel].Drain(slot.bytes, sizeof(slot.bytes), got, now)) break;
        slot.size = static_cast<std::uint16_t>(got);
        slot.generation = generation;
        ++g_veh_count;
        InterlockedIncrement64(&g_rx_veh_events);
    }
    ReleaseSRWLockExclusive(&g_veh_lock);
}

// Under g_tx: in-order channel 1 messages into the world event queue while it has room.
void DrainWorldEventsLocked(std::uint64_t now, std::uint32_t generation) noexcept {
    AcquireSRWLockExclusive(&g_world_lock);
    std::size_t got = 0;
    while (g_world_count < kWorldQueue) {
        RxSave& slot = g_world_q[(g_world_head + g_world_count) % kWorldQueue];
        if (!g_rel_rx[kWorldEventChannel].Drain(slot.bytes, sizeof(slot.bytes), got, now)) break;
        slot.size = static_cast<std::uint16_t>(got);
        slot.generation = generation;
        ++g_world_count;
        InterlockedIncrement64(&g_rx_world_events);
    }
    ReleaseSRWLockExclusive(&g_world_lock);
}

// Under g_tx: in-order channel 5 messages into the asset queue while it has room.
void DrainAssetsLocked(std::uint64_t now, std::uint32_t generation) noexcept {
    AcquireSRWLockExclusive(&g_asset_lock);
    std::size_t got = 0;
    while (g_asset_count < kAssetQueue) {
        RxSave& slot = g_asset_q[(g_asset_head + g_asset_count) % kAssetQueue];
        if (!g_rel_rx[lk::kAssetChannel].Drain(slot.bytes, sizeof(slot.bytes), got, now)) break;
        slot.size = static_cast<std::uint16_t>(got);
        slot.generation = generation;
        ++g_asset_count;
        InterlockedIncrement64(&g_rx_assets);
    }
    ReleaseSRWLockExclusive(&g_asset_lock);
}

// Under g_tx: in-order channel 6 messages into the combat queue while it has room.
void DrainCombatLocked(std::uint64_t now, std::uint32_t generation) noexcept {
    AcquireSRWLockExclusive(&g_combat_lock);
    std::size_t got = 0;
    while (g_combat_count < kCombatQueue) {
        RxSave& slot = g_combat_q[(g_combat_head + g_combat_count) % kCombatQueue];
        if (!g_rel_rx[lk::kCombatChannel].Drain(slot.bytes, sizeof(slot.bytes), got, now)) break;
        // Round 28: SOD1 (O3, the Odradek scan sync) and BTS1 (B1, the BT field sync) share channel 6 with SCB1 but go to queues
        // of their own (SCB1's consumers would count them as bad); the combat slot is not committed and is reused.
        if (got >= 4 && std::memcmp(slot.bytes, "SOD1", 4) == 0) {
            if (got > kOdradekMax) {  // larger than any SOD1 this build knows (a malformed or newer one): dropped, counted
                InterlockedIncrement64(&g_odra_dropped);
                InterlockedIncrement64(&g_odra_oversize);
                continue;
            }
            if (g_odra_count == kOdraQueue) {
                g_odra_head = (g_odra_head + 1) % kOdraQueue;
                --g_odra_count;
                InterlockedIncrement64(&g_odra_dropped);
            }
            RxSave& o = g_odra_q[(g_odra_head + g_odra_count) % kOdraQueue];
            std::memcpy(o.bytes, slot.bytes, got);
            o.size = static_cast<std::uint16_t>(got);
            o.generation = generation;
            ++g_odra_count;
            InterlockedIncrement64(&g_rx_odra);
            continue;
        }
        if (got >= 12 && got <= kBtMax && std::memcmp(slot.bytes, "BTS1", 4) == 0) {
            AcquireSRWLockExclusive(&g_bt_lock);
            if (g_bt_count == kBtQueue) {
                g_bt_head = (g_bt_head + 1) % kBtQueue;
                --g_bt_count;
                InterlockedIncrement64(&g_rx_bt_dropped);
            }
            RxBt& b = g_bt_q[(g_bt_head + g_bt_count) % kBtQueue];
            std::memcpy(b.bytes, slot.bytes, got);
            b.size = static_cast<std::uint16_t>(got);
            b.generation = generation;
            ++g_bt_count;
            ReleaseSRWLockExclusive(&g_bt_lock);
            InterlockedIncrement64(&g_rx_bt);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "BHT1", 4) == 0) {  // round 35 S1: a shared-boss hit or its result
            if (got > kBossMax) {
                InterlockedIncrement64(&g_rx_bht_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_bst_lock);
            if (g_bht_count == kBhtQueue) {
                g_bht_head = (g_bht_head + 1) % kBhtQueue;
                --g_bht_count;
                InterlockedIncrement64(&g_rx_bht_dropped);
            }
            RxBst& s = g_bht_q[(g_bht_head + g_bht_count) % kBhtQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_bht_count;
            ReleaseSRWLockExclusive(&g_bst_lock);
            InterlockedIncrement64(&g_rx_bht);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "BST1", 4) == 0) {  // round 34 F: the boss status
            if (got > kBossMax) {
                InterlockedIncrement64(&g_rx_bst_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_bst_lock);
            if (g_bst_count == kBstQueue) {
                g_bst_head = (g_bst_head + 1) % kBstQueue;
                --g_bst_count;
                InterlockedIncrement64(&g_rx_bst_dropped);
            }
            RxBst& s = g_bst_q[(g_bst_head + g_bst_count) % kBstQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_bst_count;
            ReleaseSRWLockExclusive(&g_bst_lock);
            InterlockedIncrement64(&g_rx_bst);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "ORD1", 4) == 0) {  // round 39 G40: the host's orders
            if (got > kOrdersMax) {
                InterlockedIncrement64(&g_rx_ord_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_ord_lock);
            if (g_ord_count == kOrdQueue) {
                g_ord_head = (g_ord_head + 1) % kOrdQueue;
                --g_ord_count;
                InterlockedIncrement64(&g_rx_ord_dropped);
            }
            RxOrd& s = g_ord_q[(g_ord_head + g_ord_count) % kOrdQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_ord_count;
            ReleaseSRWLockExclusive(&g_ord_lock);
            InterlockedIncrement64(&g_rx_ord);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "SUB1", 4) == 0) {  // round 39 G48: the host's subtitle lines
            if (got > kSubMax) {
                InterlockedIncrement64(&g_rx_sub_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_sub_lock);
            if (g_sub_count == kSubQueue) {
                g_sub_head = (g_sub_head + 1) % kSubQueue;
                --g_sub_count;
                InterlockedIncrement64(&g_rx_sub_dropped);
            }
            RxSub& s = g_sub_q[(g_sub_head + g_sub_count) % kSubQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_sub_count;
            ReleaseSRWLockExclusive(&g_sub_lock);
            InterlockedIncrement64(&g_rx_sub);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "PNG1", 4) == 0) {  // round 41 G60: the partner's pings
            if (got > kPingMax) {
                InterlockedIncrement64(&g_rx_png_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_png_lock);
            if (g_png_count == kPngQueue) {
                g_png_head = (g_png_head + 1) % kPngQueue;
                --g_png_count;
                InterlockedIncrement64(&g_rx_png_dropped);
            }
            RxPng& s = g_png_q[(g_png_head + g_png_count) % kPngQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_png_count;
            ReleaseSRWLockExclusive(&g_png_lock);
            InterlockedIncrement64(&g_rx_png);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "BOT1", 4) == 0) {  // round 44 G75: the host's bots (bot_share.cpp)
            if (got > kBotMax) {
                InterlockedIncrement64(&g_rx_bot_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_bot_lock);
            if (g_bot_count == kBotQueue) {
                g_bot_head = (g_bot_head + 1) % kBotQueue;
                --g_bot_count;
                InterlockedIncrement64(&g_rx_bot_dropped);
            }
            RxBot& s = g_bot_q[(g_bot_head + g_bot_count) % kBotQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_bot_count;
            ReleaseSRWLockExclusive(&g_bot_lock);
            InterlockedIncrement64(&g_rx_bot);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "BAG1", 4) == 0) {  // round 43 G68: cargo on the ground (world_cargo.cpp)
            if (got > kWorldCargoMax) {
                InterlockedIncrement64(&g_rx_bag_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_bag_lock);
            if (g_bag_count == kBagQueue) {
                g_bag_head = (g_bag_head + 1) % kBagQueue;
                --g_bag_count;
                InterlockedIncrement64(&g_rx_bag_dropped);
            }
            RxBag& s = g_bag_q[(g_bag_head + g_bag_count) % kBagQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_bag_count;
            ReleaseSRWLockExclusive(&g_bag_lock);
            InterlockedIncrement64(&g_rx_bag);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "HEY1", 4) == 0) {  // round 42: the partner's 'Hey' call (hey_relay.cpp)
            if (got > kHeyMax) {
                InterlockedIncrement64(&g_rx_hey_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_hey_lock);
            if (g_hey_count == kHeyQueue) {
                g_hey_head = (g_hey_head + 1) % kHeyQueue;
                --g_hey_count;
                InterlockedIncrement64(&g_rx_hey_dropped);
            }
            RxHey& s = g_hey_q[(g_hey_head + g_hey_count) % kHeyQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_hey_count;
            ReleaseSRWLockExclusive(&g_hey_lock);
            InterlockedIncrement64(&g_rx_hey);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "VIS1", 4) == 0) {  // friendly visits: the host's visit INFO / END (visit.cpp)
            if (got > kVisitMax) {
                InterlockedIncrement64(&g_rx_vis_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_vis_lock);
            if (g_vis_count == kVisQueue) {
                g_vis_head = (g_vis_head + 1) % kVisQueue;
                --g_vis_count;
                InterlockedIncrement64(&g_rx_vis_dropped);
            }
            RxVis& s = g_vis_q[(g_vis_head + g_vis_count) % kVisQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_vis_count;
            ReleaseSRWLockExclusive(&g_vis_lock);
            InterlockedIncrement64(&g_rx_vis);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "THR1", 4) == 0) {  // round 46 (M12 G101): the partner's throws (throw_sync.cpp)
            if (got > kThrowMax) {
                InterlockedIncrement64(&g_rx_thr_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_thr_lock);
            if (g_thr_count == kThrQueue) {
                g_thr_head = (g_thr_head + 1) % kThrQueue;
                --g_thr_count;
                InterlockedIncrement64(&g_rx_thr_dropped);
            }
            RxThr& s = g_thr_q[(g_thr_head + g_thr_count) % kThrQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_thr_count;
            ReleaseSRWLockExclusive(&g_thr_lock);
            InterlockedIncrement64(&g_rx_thr);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "LDG1", 4) == 0) {  // round 42 G63: the resource ledger
            if (got > kLedgerMax) {
                InterlockedIncrement64(&g_rx_ldg_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_ldg_lock);
            if (g_ldg_count == kLdgQueue) {
                g_ldg_head = (g_ldg_head + 1) % kLdgQueue;
                --g_ldg_count;
                InterlockedIncrement64(&g_rx_ldg_dropped);
            }
            RxLdg& s = g_ldg_q[(g_ldg_head + g_ldg_count) % kLdgQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_ldg_count;
            ReleaseSRWLockExclusive(&g_ldg_lock);
            InterlockedIncrement64(&g_rx_ldg);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "BBS1", 4) == 0) {  // round 42 G64: the partner's BB state
            if (got > kBbMax) {
                InterlockedIncrement64(&g_rx_bbs_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_bbs_lock);
            if (g_bbs_count == kBbsQueue) {
                g_bbs_head = (g_bbs_head + 1) % kBbsQueue;
                --g_bbs_count;
                InterlockedIncrement64(&g_rx_bbs_dropped);
            }
            RxBbs& s = g_bbs_q[(g_bbs_head + g_bbs_count) % kBbsQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_bbs_count;
            ReleaseSRWLockExclusive(&g_bbs_lock);
            InterlockedIncrement64(&g_rx_bbs);
            continue;
        }
        if (got >= 4 && std::memcmp(slot.bytes, "SCN1", 4) == 0) {  // round 32 B: the scene presence
            if (got > kSceneMax) {
                InterlockedIncrement64(&g_rx_scn_dropped);
                continue;
            }
            AcquireSRWLockExclusive(&g_scn_lock);
            if (g_scn_count == kScnQueue) {
                g_scn_head = (g_scn_head + 1) % kScnQueue;
                --g_scn_count;
                InterlockedIncrement64(&g_rx_scn_dropped);
            }
            RxScn& s = g_scn_q[(g_scn_head + g_scn_count) % kScnQueue];
            std::memcpy(s.bytes, slot.bytes, got);
            s.size = static_cast<std::uint16_t>(got);
            s.generation = generation;
            ++g_scn_count;
            ReleaseSRWLockExclusive(&g_scn_lock);
            InterlockedIncrement64(&g_rx_scn);
            continue;
        }
        slot.size = static_cast<std::uint16_t>(got);
        slot.generation = generation;
        ++g_combat_count;
        InterlockedIncrement64(&g_rx_combat);
    }
    ReleaseSRWLockExclusive(&g_combat_lock);
}

// Outside every lock: hand the queued save messages to the sink, if one is registered.
void DeliverSaves() noexcept {
    for (;;) {
        static thread_local RxSave item;  // transport thread
        SaveSink sink = nullptr;
        void* ctx = nullptr;
        AcquireSRWLockExclusive(&g_save_lock);
        if (g_save_sink && g_save_count) {
            sink = g_save_sink;
            ctx = g_save_ctx;
            item = g_save_q[g_save_head];
            g_save_head = (g_save_head + 1) % kSaveQueue;
            --g_save_count;
        }
        ReleaseSRWLockExclusive(&g_save_lock);
        if (!sink) return;
        sink(ctx, item.bytes, item.size, item.generation);
    }
}
// Received sound event frames (STA1, under g_rx): newest-seq filter (u16, wrap-safe), oldest dropped when full.
struct RxA {
    wire::SoundFrame f;
    std::uint32_t generation;
};
constexpr unsigned kAQueue = 16;
RxA g_aqueue[kAQueue];
unsigned g_aq_head = 0, g_aq_count = 0;
std::uint16_t g_last_rx_aseq = 0;
std::uint64_t g_rx_aseen = 0;  // bit k: seq (newest - k) was taken
bool g_have_rx_aseq = false;
volatile LONG64 g_rx_sound = 0, g_tx_sound = 0, g_tx_sound_alone = 0;

volatile LONG64 g_rx_frames = 0, g_tx_frames = 0;
volatile LONG64 g_rx_joints = 0, g_tx_joints = 0, g_tx_payload = 0;
volatile LONG64 g_rx_names = 0, g_tx_names = 0;
volatile LONG64 g_rx_gears = 0, g_tx_gears = 0;
volatile long g_state = static_cast<long>(lk::LinkState::off);


void SteamLog(const char* line) noexcept {
    // Transport lines end with \r\n.
    char buf[512];
    std::strncpy(buf, line, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    for (char* p = buf; *p; ++p)
        if (*p == '\r' || *p == '\n') *p = 0;
    Log("[net] %s", buf);
}

bool Transmit(void*, const lab::Endpoint& to, const std::uint8_t* data, std::size_t size) noexcept {
    const lab::WireChunk chunk{data, size};
    if (g_star && g_use_steam && !lab::SameEndpoint(to, g_session.peer())) {
        // more than two players: a full send ring is counted for the further guests (a relay storm would show here first); what was
        // reliable goes again, a frame is replaced by the next one
        const bool ok = g_steam.transmit_to(to, &chunk, 1, false);
        if (!ok) InterlockedIncrement64(&g_star_tx_full);
        return ok;
    }
    return g_use_steam ? g_steam.transmit_to(to, &chunk, 1, true) : g_udp.transmit_to(to, &chunk, 1, true);
}

bool Random(void*, std::uint8_t* out, std::size_t size) noexcept {
    return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, out, static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

// Round 48 (M14 G24): masked (redact_rules.hpp): "steam:...1234", a public address as "a.b.x.x:port".
void FormatEndpoint(const lab::Endpoint& e, char* out, std::size_t cap) noexcept {
    if (g_use_steam) redact::FormatSteam(lab::SteamIdOf(e), out, cap);
    else redact::FormatIpv4(e.address, e.port, out, cap);
}

void LogEvents(const lk::Event* events, unsigned count) noexcept {
    for (unsigned i = 0; i < count; ++i) {
        const lk::Event& e = events[i];
        char peer[48];
        FormatEndpoint(e.peer, peer, sizeof(peer));
        switch (e.kind) {
            case lk::EventKind::connected:
            case lk::EventKind::reconnected:
                Log("[link] CONNECTED session=%u peer=%s rtt=%ums remote_build=%s", e.session, peer, e.rtt_ms,
                    e.remote_build);
                {  // round 49 (M15 G132): the session header's partner line, once per partner build
                    static char s_peer_build[sizeof(e.remote_build)] = {};
                    if (std::strcmp(s_peer_build, e.remote_build) != 0) {
                        std::snprintf(s_peer_build, sizeof(s_peer_build), "%s", e.remote_build);
                        Log("[session] peer: mod build %s (ours %s: %s), link protocol %u", e.remote_build, ST_BUILD_ID,
                            std::strcmp(e.remote_build, ST_BUILD_ID) == 0 ? "the same" : "DIFFERENT", e.remote_proto);
                    }
                }
                break;
            case lk::EventKind::lost:
                Log("[link] lost peer=%s after %ums of silence", peer, e.gap_ms);
                break;
            case lk::EventKind::rejected:
                if (e.reason == lk::RejectReason::pinned)  // round 48 (M14 G24)
                    Log("[link] rejected: pinned (verified=%d) - this host already took another partner this session (the host restarts "
                        "the game to take a new one)", e.verified ? 1 : 0);
                else
                    Log("[link] rejected: %s (verified=%d) - do both players run the same mod build and code?",
                        lk::RejectReasonName(e.reason), e.verified ? 1 : 0);
                { char r_[96]; std::snprintf(r_, sizeof(r_), "rejected: %s", lk::RejectReasonName(e.reason)); SetReason(r_); }
                {  // round 49 (M15 G131, M2 G11): the reason in the game's own info log, once per reason a run (the guest's title label says it too)
                    static unsigned s_posted = 0;
                    const unsigned bit = 1u << (static_cast<unsigned>(e.reason) & 31u);
                    if (!g_host && !(s_posted & bit)) {
                        s_posted |= bit;
                        const std::string text = netstats::RejectText(lk::RejectReasonName(e.reason));
                        const bool posted = !text.empty() && nativeui::Post(text.c_str());
                        Log("[link] rejection told in the game's info log: '%s' (%s)", text.c_str(), posted ? "posted" : "the info log is not up");
                    }
                }
                break;
            case lk::EventKind::warn_build:
                Log("[link] warning: peer build '%s' differs from ours '%s'", e.remote_build, ST_BUILD_ID);
                break;
            case lk::EventKind::handshake:
                Log("[link] handshake %s peer=%s", lk::HandshakeStepName(e.step), peer);
                break;
            case lk::EventKind::connecting:
                Log("[link] connecting to %s (attempt %u)", peer, e.attempt);
                break;
            case lk::EventKind::reconnecting:
                Log("[link] reconnecting (attempt %u)", e.attempt);
                break;
            case lk::EventKind::listening:
                Log("[link] listening for the guest");
                break;
            case lk::EventKind::pinned:  // round 48 (M14 G24)
                Log("[link] guest pinned: %s is the only guest this hosting session takes (pin_guest=1)", peer);
                break;
            case lk::EventKind::pin_refused:
                Log("[link] refused a second guest %s with the right code: this session is pinned to its first guest (REJECT pinned; "
                    "at most one line per %u s)", peer, static_cast<unsigned>(lk::kPinRefuseEventMs / 1000));
                break;
            default:
                Log("[link] event %d", static_cast<int>(e.kind));
                break;
        }
    }
}

// g_relay_lock held: player p's queues and filters start over (another session, her new game).
void ExtraRestartLocked(unsigned p) noexcept {
    ExtraRx& x = g_extra[p];
    x.epoch = ++g_extra_epoch;
    x.head = x.count = 0;
    x.have_seq = false;
    x.jhead = x.jcount = 0;
    x.have_jseq = false;
    x.joint_period = 0;
    g_extra_raw[p].head = g_extra_raw[p].count = 0;
}

// The epoch of player `p` whose frames come from session `src_gen`: for the frames that are not queued here (STF1). A new session
// starts her over exactly as her next pose would.
std::uint32_t ExtraEpoch(unsigned p, std::uint32_t src_gen) noexcept {
    AcquireSRWLockExclusive(&g_relay_lock);
    ExtraRx& x = g_extra[p];
    if (!x.epoch || x.src_gen != src_gen) {
        x.src_gen = src_gen;
        ExtraRestartLocked(p);
    }
    const std::uint32_t e = x.epoch;
    ReleaseSRWLockExclusive(&g_relay_lock);
    return e;
}

// ---- More than two players: one presence frame of player `p` (a host: a further guest's own; a guest: a RELAYED one) into her
// queues. `src_gen` is her link session on a host. On a guest it is the guest's own one (RELAYED names no session of the player
// behind it): a seq far behind, or an old one after a quiet spell, is that player's new game or another player in the slot
// (players_rules.hpp TakeSeq): she starts over too, and her relayed name is dropped until her new STN1.
void ExtraTake(unsigned p, const std::uint8_t* d, std::size_t n, std::uint64_t now, std::uint32_t src_gen) noexcept {
    if (!p || p >= lk::kMaxPlayers || !d || n < 4 || d[0] != 'S' || d[1] != 'T') return;
    const bool pose = d[2] == 'P', joints = d[2] == 'J', raw = d[2] == 'C' || d[2] == 'R' || d[2] == 'V' || wire::IsBackpackPose(d, n);
    if ((!pose && !joints && !raw) || (raw && n > star::kFrameMax)) return;
    static thread_local wire::JointFrame f;  // transport thread; decoded before the lock (the game thread pops under it)
    if (joints && !wire::DecodeJoints(d, n, f)) return;
    AcquireSRWLockExclusive(&g_relay_lock);
    ExtraRx& x = g_extra[p];
    if (!x.epoch || x.src_gen != src_gen) {
        x.src_gen = src_gen;
        ExtraRestartLocked(p);
    }
    const auto restart = [&](std::uint32_t seq, std::uint32_t last) {
        ExtraRestartLocked(p);
        if (!g_host) g_have_relay_name[p] = false;
        ++x.restarts;
        x.restart_note = true;
        x.restart_seq = seq;
        x.restart_last = last;
    };
    if (raw) {
        ExtraRawQ& r = g_extra_raw[p];
        ExtraRawQ::Raw& slot = r.q[(r.head + r.count) % 12];
        std::memcpy(slot.bytes, d, n);
        slot.size = static_cast<std::uint16_t>(n);
        slot.generation = x.epoch;
        if (r.count < 12) ++r.count;
        else r.head = (r.head + 1) % 12;
    } else if (pose) {
        wire::Pose ps;
        const bool ok = wire::DecodePose(d, n, ps);
        if (ok) {
            const players::SeqTake t = players::TakeSeq(x.have_seq, x.last_seq, ps.seq, static_cast<double>(now - x.last_ms));
            if (t == players::SeqTake::restart) restart(ps.seq, x.last_seq);
        }
        if (ok && !(x.have_seq && static_cast<std::int32_t>(ps.seq - x.last_seq) <= 0)) {
            x.last_seq = ps.seq;
            x.have_seq = true;
            Rx& slot = x.q[(x.head + x.count) % 32];
            slot.pose = ps;
            slot.ms = now;
            slot.generation = x.epoch;
            if (x.count < 32) ++x.count;
            else x.head = (x.head + 1) % 32;
            x.last_ms = now;
            ++x.poses;
        }
    } else {
        const players::SeqTake t = players::TakeSeq(x.have_jseq, x.last_jseq, f.seq, static_cast<double>(now - x.last_ms));
        if (t == players::SeqTake::restart) restart(f.seq, x.last_jseq);
        if (!(x.have_jseq && static_cast<std::int32_t>(f.seq - x.last_jseq) <= 0)) {
            if (x.have_jseq) x.joint_period = players::JointPeriod(x.joint_period, static_cast<double>(static_cast<std::int32_t>(f.sender_ms - x.joint_ms)));
            x.joint_ms = f.sender_ms;
            x.last_jseq = f.seq;
            x.have_jseq = true;
            RxJ& slot = x.jq[(x.jhead + x.jcount) % 4];
            slot.f = f;
            slot.ms = now;
            slot.generation = x.epoch;
            if (x.jcount < 4) ++x.jcount;
            else x.jhead = (x.jhead + 1) % 4;
            x.last_ms = now;
            ++x.joints;
        }
    }
    ReleaseSRWLockExclusive(&g_relay_lock);
}

// g_tx held: one message to further guest slot `k` on channel 1, 3 or 6: into the channel's window, or behind what already waits
// for it. False when she is not connected or both are full (nothing was taken: the caller keeps the message).
bool StarQueueLocked(unsigned k, unsigned channel, const void* bytes, std::size_t size) noexcept {
    StarPeer& p = g_star_peers[k];
    if (!p.out || k >= g_set.guests() || !g_set.slot(k).CanSendData()) return false;
    const bool ok = (!p.out->size(channel) && p.rel_tx[channel].Queue(bytes, size, lk::ReliableMode::append) == lk::ReliableResult::queued) ||
                    p.out->Push(channel, bytes, size);
    if (ok) ++p.sent;
    return ok;
}

// g_tx held: a further guest slot's link session started, or her queue emptied after an overflow: the host's kept messages (his
// HELLO, his CAPS, ...) go to her first.
void StarKeptSceneLocked(unsigned k) noexcept {
    for (const KeptScene& m : g_kept_scene)
        if (m.size && StarQueueLocked(k, lk::kCombatChannel, m.bytes, m.size)) InterlockedIncrement64(&g_star_scene_sent);
}

// g_tx held: what waits for slot k goes into her channels' windows while they have room. After an overflow, with her queue empty
// again: the kept messages, and a new resync epoch, so the modules send her everything once more.
void StarFlushLocked(unsigned k) noexcept {
    StarPeer& p = g_star_peers[k];
    if (!p.out || !g_set.slot(k).CanSendData()) return;
    for (const unsigned ch : star::kChannelOf) {
        const std::uint8_t* d = nullptr;
        std::size_t n = 0;
        while (p.out->Front(ch, d, n) && p.rel_tx[ch].Queue(d, n, lk::ReliableMode::append) == lk::ReliableResult::queued) p.out->PopFront(ch);
    }
    if (p.overflow && !p.out->size(lk::kCombatChannel)) {
        p.overflow = false;
        ++p.resync;
        StarKeptSceneLocked(k);
        LogLater("[link] guest %u caught up (%llu messages to every guest missed so far): the host's state goes to her again (resync #%u)", k + 1,
                 static_cast<unsigned long long>(p.lost), p.resync);
    }
}

// g_tx held: a message for every guest to the further ones (masked: players_rules.hpp MaskForLater). True when one took it.
bool StarBroadcastLocked(unsigned channel, const std::uint8_t* bytes, std::size_t size) noexcept {
    std::uint8_t later[players::kMaskedMax];
    const std::uint8_t* d = bytes;
    if (size <= sizeof(later)) {
        std::memcpy(later, bytes, size);
        if (players::MaskForLater(later, size, g_star_open)) d = later;
    }
    const int kept = channel == lk::kCombatChannel ? players::KeptMessage(d, size, g_star_open) : -1;
    if (kept >= 0 && size <= sizeof(g_kept_scene[kept].bytes)) {  // for a guest whose session starts later (StarKeptSceneLocked)
        std::memcpy(g_kept_scene[kept].bytes, d, size);
        g_kept_scene[kept].size = static_cast<std::uint16_t>(size);
    }
    bool any = false;
    for (unsigned k = 1; k < g_set.guests(); ++k) {
        StarPeer& p = g_star_peers[k];
        if (!p.out) continue;
        if (!g_set.slot(k).CanSendData()) {
            // The same session may come back without a new handshake: then she has missed this one (StarFlushLocked).
            if (g_set.slot(k).state() == lk::LinkState::lost) p.overflow = true, ++p.lost;
            continue;
        }
        if (!p.overflow && StarQueueLocked(k, channel, d, size)) {
            any = true;
            if (players::SceneType(d, size) >= 0) InterlockedIncrement64(&g_star_scene_sent);
            continue;
        }
        ++p.lost;
        if (!p.overflow) {
            p.overflow = true;
            ++p.overflows;
            LogLater("[link] guest %u is far behind (%u messages wait for her): messages to every guest skip her until she caught up", k + 1,
                     p.out->size(channel) + p.rel_tx[channel].queued());
        }
    }
    return any;
}

// g_tx held: slot k's messages out of her channels 1, 3 and 6: what the modules may see (players_rules.hpp AcceptFromLater) into
// her queue while it has room, the rest dropped and counted. Without room they stay in the channel, whose window slows her down.
void StarDrainLocked(unsigned k, std::uint64_t now) noexcept {
    StarPeer& p = g_star_peers[k];
    star::InFifo* in = g_star_in[k];
    if (!in) return;
    static thread_local std::uint8_t buf[lk::kMaxReliableMessage];  // transport thread
    std::size_t got = 0;
    AcquireSRWLockExclusive(&g_star_in_lock);
    for (const unsigned ch : star::kChannelOf)
        while (in->HasRoom(ch, now) && p.rel_rx[ch].Drain(buf, sizeof(buf), got, now)) {
            if (players::AcceptFromLater(ch, buf, got, g_star_open)) in->Push(ch, p.generation, now, buf, got);
            else StarDropLocked(buf, got);
        }
    ReleaseSRWLockExclusive(&g_star_in_lock);
}

// After slot 0's queue had nothing for a Pop* call: the further guests', in turn. `channel` 0: the frames. Sets RxSlot.
bool StarPop(unsigned channel, std::uint32_t magic, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    if (!g_star || !out) return false;
    bool ok = false;
    AcquireSRWLockExclusive(&g_star_in_lock);
    const unsigned later = g_players - 2;  // slots 1..later
    for (unsigned i = 0; i < later && !ok; ++i) {
        const unsigned k = 1 + (g_star_next - 1 + i) % later;
        star::InFifo* in = g_star_in[k];
        if (!in) continue;
        ok = channel ? in->Pop(channel, magic, out, cap, size, generation) : in->PopFrame(magic, out, cap, size, generation);
        if (ok) {
            g_rx_slot = k;
            g_star_next = 1 + k % later;
        }
    }
    ReleaseSRWLockExclusive(&g_star_in_lock);
    return ok;
}

// ---- More than two players, stage 0 (g_star: a host with max_players 3): the further guest slots.
// The presence frames of one datagram (pointers into it), collected for the relay. Transport thread only.
struct RelayFrames {
    static constexpr unsigned kMax = 24;
    const std::uint8_t* data[kMax];
    std::size_t size[kMax];
    unsigned count = 0;
    void Add(const std::uint8_t* d, std::size_t n) noexcept {
        if (count < kMax && wire::IsPresenceFrame(d, n)) {
            data[count] = d;
            size[count] = n;
            ++count;
        }
    }
};

// g_tx held: guest slot `from_slot`'s presence frames to every other connected guest slot, in RELAYED messages with the
// origin player from_slot + 1, in as many datagrams as they need (a datagram's frames grow by 1 byte each). With five or more
// players, guests far from each other get fewer joint and gear frames (players_rules.hpp RelayThin).
void StarRelayLocked(unsigned from_slot, const RelayFrames& frames, std::uint64_t now) noexcept {
    if (!g_star || !frames.count) return;
    const std::uint8_t origin = static_cast<std::uint8_t>(from_slot + 1);
    const unsigned players_now = g_relay_thin ? g_set.connected() + 1 : 0;
    for (unsigned i = 0; i < frames.count; ++i) {
        wire::Pose p;
        if (frames.data[i][2] != 'P' || !wire::DecodePose(frames.data[i], frames.size[i], p)) continue;
        const bool known = (p.flags & wire::kPoseValid) && !(p.flags & wire::kPoseHidden);
        g_star_place[from_slot] = StarPlace{p.x, p.y, p.z, known ? now : 0};
    }
    const auto distance = [&](unsigned to) noexcept {
        const StarPlace &a = g_star_place[from_slot], &b = g_star_place[to];
        if (!a.ms || !b.ms || now - a.ms > players::kThinStaleMs || now - b.ms > players::kThinStaleMs) return -1.0;
        const double x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
        return std::sqrt(x * x + y * y + z * z);
    };
    for (unsigned to = 0; to < g_set.guests(); ++to) {
        lk::Session& s = g_set.slot(to);
        if (to == from_slot || !s.CanSendData()) continue;
        RelayFrames thinned;
        if (players_now >= players::kThinPlayers) {
            const double m = distance(to);
            for (unsigned i = 0; i < frames.count; ++i) {
                const std::uint8_t kind = frames.data[i][2];
                const bool go = kind == 'J' ? g_star_thin[from_slot][to].Joints(players_now, m)
                                : kind == 'C' || kind == 'R' || kind == 'V' || kind == 'K' ? players::RelayThin::Gear(players_now, m) : true;
                if (go) thinned.Add(frames.data[i], frames.size[i]);
                else InterlockedIncrement64(&g_star_thinned);
            }
        }
        const RelayFrames& f = players_now >= players::kThinPlayers ? thinned : frames;
        unsigned i = 0;
        while (i < f.count) {
            lk::BodyWriter w(g_body, sizeof(g_body));
            unsigned in_body = 0;
            while (i < f.count && w.AddRelayed(origin, f.data[i], f.size[i])) ++i, ++in_body;
            if (!in_body) {  // a frame that cannot go relayed (a full-size one): skipped
                ++i;
                continue;
            }
            if (!s.SendData(g_body, w.size(), now)) break;
            InterlockedAdd64(&g_star_relayed_from[from_slot], in_body);
            InterlockedAdd64(&g_star_relayed_to[to], in_body);
        }
    }
}

// g_tx held: some guest slot past slot 0 can take data (always false in a two-player game).
bool StarAnyLocked() noexcept {
    if (!g_star) return false;
    for (unsigned k = 1; k < g_set.guests(); ++k)
        if (g_set.slot(k).CanSendData()) return true;
    return false;
}

// g_tx held: the host's own presence datagram to every further guest slot too (stage 0). True when one took it.
bool StarSendLocked(const std::uint8_t* body, std::size_t n, std::uint64_t now) noexcept {
    if (!g_star) return false;
    bool any = false;
    for (unsigned k = 1; k < g_set.guests(); ++k)
        if (g_set.slot(k).CanSendData() && g_set.slot(k).SendData(body, n, now)) any = true;
    return any;
}

void LogStarEvents(unsigned slot, const lk::Event* events, unsigned count) noexcept {
    for (unsigned i = 0; i < count; ++i) {
        const lk::Event& e = events[i];
        char peer[48];
        FormatEndpoint(e.peer, peer, sizeof(peer));
        const unsigned g = slot + 1;
        switch (e.kind) {
            case lk::EventKind::connected:
            case lk::EventKind::reconnected:
            case lk::EventKind::rebound:
                Log("[link] guest %u CONNECTED session=%u peer=%s rtt=%ums remote_build=%s (the star: guest slot %u of %u)", g, e.session, peer,
                    e.rtt_ms, e.remote_build, g, g_set.guests());
                break;
            case lk::EventKind::lost:
                Log("[link] guest %u lost peer=%s after %ums of silence", g, peer, e.after_ms);
                break;
            case lk::EventKind::handshake:
                Log("[link] guest %u handshake %s peer=%s", g, lk::HandshakeStepName(e.step), peer);
                break;
            case lk::EventKind::pinned:
                Log("[link] guest %u pinned: %s (pin_guest=1: the first %u accounts are the only ones this hosting session takes)", g, peer,
                    g_set.guests());
                break;
            case lk::EventKind::warn_build:
                Log("[link] guest %u warning: peer build '%s' differs from ours '%s'", g, e.remote_build, ST_BUILD_ID);
                break;
            default:
                Log("[link] guest %u event %d", g, static_cast<int>(e.kind));
                break;
        }
    }
}

// Transport thread: a datagram of further guest slot `k`. Its handshake, keepalives and acknowledgements run on its own session
// and reliable channels; its presence frames are relayed to the other guest slots; of its other messages the modules get those
// players_rules.hpp AcceptFromLater lists (in her own queue: StarPop), the rest is acknowledged, dropped and counted.
void StarDatagram(unsigned k, const std::uint8_t* data, std::size_t size, const lab::Endpoint& from, std::uint64_t now) noexcept {
    constexpr unsigned kMaxEvents = 16;
    lk::Event events[kMaxEvents];
    unsigned event_count = 0;
    RelayFrames frames;
    lab::Endpoint committed{};
    AcquireSRWLockExclusive(&g_tx);
    lk::Session& s = g_set.slot(k);
    StarPeer& p = g_star_peers[k];
    const lk::Delivery d = s.OnDatagram(data, size, from, now);
    if (d.new_session) {
        for (auto& t : p.rel_tx) t.Reset();
        for (auto& r : p.rel_rx) r.Reset();
        ++p.generation;
        p.have_name = false;
        ++p.resync;  // a new session: the modules send her everything
        p.overflow = false;
        if (p.out) p.out->Clear();
        g_star_place[k] = StarPlace{};
        if (g_star_in[k]) {  // hers only: what the other guests sent stays
            AcquireSRWLockExclusive(&g_star_in_lock);
            g_star_in[k]->Clear();
            ReleaseSRWLockExclusive(&g_star_in_lock);
        }
        // stage 1: her channel 4 (the host's save) with this session's own keys, and the host's kept HELLO / CAPS
        StarSave& ss = g_star_save[k];
        ss.head = ss.count = 0;
        ss.tx_logged = ss.rx_logged = false;
        ss.seal.Stop();
        if (g_seal_wanted) {
            std::uint8_t tx[lk::kSealKeyBytes], rx[lk::kSealKeyBytes];
            const bool keys = s.SealKeys(tx, rx);
            const bool ok = keys && ss.seal.Start(tx, rx, true, static_cast<std::uint8_t>(lk::kSaveChannel));
            lk::SecureZero(tx, sizeof(tx));
            lk::SecureZero(rx, sizeof(rx));
            if (!ok) ss.seal.Stop();
            ss.seal_session = s.session_number();
            LogLater(ok ? "[link] guest %u: channel 4 (the save transfer) sealed with AES-256-GCM for session %u"
                        : "[link] guest %u: channel 4: the seal did not start for session %u: nothing is sent on it this session",
                     k + 1, ss.seal_session);
        }
        StarKeptSceneLocked(k);
    }
    unsigned messages = 0;
    if (d.data && lk::ValidateBody(d.body, d.size, messages)) {
        lk::MessageReader reader(d.body, d.size);
        lk::Message m{};
        while (reader.Next(m)) {
            if (m.type == static_cast<std::uint8_t>(lk::MsgType::frame)) {
                if (wire::IsPresenceFrame(m.data, m.size)) {
                    frames.Add(m.data, m.size);
                    InterlockedIncrement64(&g_star_rx[k]);
                    ExtraTake(k + 1, m.data, m.size, now, p.generation);  // her body on the host's own screen
                    FunTake(m.data, m.size, k + 1, p.generation);         // her Fun modes' state
                    wire::NameFrame name;
                    if (m.data[2] == 'N' && wire::DecodeName(m.data, m.size, name)) {
                        p.name = name;
                        p.have_name = true;
                    }
                } else if (g_star_in[k] && players::AcceptFromLater(players::kChFrame, m.data, m.size, g_star_open)) {
                    AcquireSRWLockExclusive(&g_star_in_lock);
                    g_star_in[k]->PushFrame(p.generation, now, m.data, m.size);
                    ReleaseSRWLockExclusive(&g_star_in_lock);
                } else {
                    StarDropLocked(m.data, m.size);
                }
            } else if (m.type == static_cast<std::uint8_t>(lk::MsgType::reliable)) {
                lk::ReliableMsg r{};
                if (lk::DecodeReliable(m, r) && r.channel >= 1 && r.channel < lk::kReliableChannels) p.rel_rx[r.channel].Accept(r.id, r.payload, r.size, now);
            } else if (m.type == static_cast<std::uint8_t>(lk::MsgType::relack)) {
                lk::RelAckMsg a{};
                if (lk::DecodeRelAck(m, a) && a.channel >= 1 && a.channel < lk::kReliableChannels)
                    p.rel_tx[a.channel].OnRelAck(a.next_expected, a.bits, a.free_slots, now);
            } else if (m.type == static_cast<std::uint8_t>(lk::MsgType::close)) {
                s.OnPeerClose(now);
            }
        }
    }
    {
        std::uint8_t buf[lk::kMaxReliableMessage];
        std::size_t got = 0;
        for (unsigned ch = 1; ch < lk::kReliableChannels; ++ch) {
            if (ch == lk::kSaveChannel) {
                // stage 1: her channel 4 into the slot's save queue while it has room (the rest waits in the receiver: the
                // channel's window slows her sender instead of losing data); sealed in UDP mode
                StarSave& ss = g_star_save[k];
                while (ss.count < 16 && p.rel_rx[ch].Drain(buf, sizeof(buf), got, now)) {
                    RxSave& slot = ss.q[(ss.head + ss.count) % 16];
                    if (g_seal_wanted) {
                        std::size_t plain = 0;
                        const lk::OpenResult r = ss.seal.Open(buf, got, slot.bytes, sizeof(slot.bytes), plain);
                        if (r != lk::OpenResult::ok) {
                            InterlockedIncrement64(&g_seal_failed);
                            continue;
                        }
                        if (!ss.rx_logged) {
                            ss.rx_logged = true;
                            LogLater("[link] guest %u: channel 4: first sealed message opened in session %u", k + 1, ss.seal_session);
                        }
                        got = plain;
                    } else {
                        std::memcpy(slot.bytes, buf, got);
                    }
                    slot.size = static_cast<std::uint16_t>(got);
                    slot.generation = p.generation;
                    ++ss.count;
                    ++ss.received;
                }
                continue;
            }
            if (star::ChannelIndex(ch) >= 0) continue;  // StarDrainLocked
            while (p.rel_rx[ch].Drain(buf, sizeof(buf), got, now)) StarDropLocked(buf, got);  // her speech and assets: the first guest's only
        }
        StarDrainLocked(k, now);
    }
    StarRelayLocked(k, frames, now);
    lk::Event e{};
    while (event_count < kMaxEvents && s.PopEvent(e)) events[event_count++] = e;
    committed = s.peer();
    ReleaseSRWLockExclusive(&g_tx);
    if (g_use_steam && d.new_session && committed.address) g_steam.set_peer_slot(k, lab::SteamIdOf(committed));
    LogStarEvents(k, events, event_count);
}

// Transport thread, every idle tick: the further guest slots' acknowledgements, keepalives and timers.
void StarIdle(std::uint64_t now) noexcept {
    if (!g_star) return;
    constexpr unsigned kMaxEvents = 8;
    lk::Event events[lk::kMaxGuests][kMaxEvents];
    unsigned counts[lk::kMaxGuests] = {};
    AcquireSRWLockExclusive(&g_tx);
    if (g_star0_missed && g_session.CanSendData()) {
        g_star0_missed = false;
        ++g_star0_resync;
        LogLater("[link] guest 1 is back in the same session: the host's state goes to her again (resync #%u)", g_star0_resync);
    }
    unsigned saving = 0;  // further guests a save goes to now: one alone may use twice the packets of a tick
    for (unsigned k = 1; k < g_set.guests(); ++k) saving += g_star_peers[k].rel_tx[lk::kSaveChannel].queued() ? 1u : 0u;
    for (unsigned k = 1; k < g_set.guests(); ++k) {
        lk::Session& s = g_set.slot(k);
        StarPeer& p = g_star_peers[k];
        StarDrainLocked(k, now);  // what waited for room in her queue
        StarFlushLocked(k);
        if (s.CanSendData()) {
            const unsigned packets_max = lk::kReliablePacketsPerTick * (saving == 1 && p.rel_tx[lk::kSaveChannel].queued() ? 2u : 1u);
            std::size_t budget = lk::kRetransmitBudgetBytes;
            const std::uint32_t rto = s.rtt().rto_ms();
            for (unsigned packets = 0; packets < packets_max; ++packets) {
                const bool due = lk::ReliableDue(p.rel_tx, now, rto, budget);
                lk::RelAckState acks[lk::kReliableChannels];
                bool any_ack = false;
                for (unsigned ch = 0; ch < lk::kReliableChannels; ++ch) {
                    acks[ch] = lk::RelAckState{};
                    lk::ReliableReceiver& rx = p.rel_rx[ch];
                    if (ch == 0 || !rx.dirty() || (!due && now - rx.dirty_since() < lk::kAckDelayMs)) continue;
                    acks[ch].due = true;
                    rx.AckState(acks[ch].next_expected, acks[ch].bits, acks[ch].free_slots);
                    rx.ClearDirty();
                    any_ack = true;
                }
                if (!due && !any_ack) break;
                lk::BodyWriter w(g_body, sizeof(g_body));
                lk::PackBody(w, nullptr, 0, acks, p.rel_tx, now, rto, budget);
                if (!w.size() || !s.SendData(g_body, w.size(), now)) break;
            }
        }
        s.OnTimer(now);
        lk::Event e{};
        while (counts[k] < kMaxEvents && s.PopEvent(e)) events[k][counts[k]++] = e;
    }
    ReleaseSRWLockExclusive(&g_tx);
    for (unsigned k = 1; k < lk::kMaxGuests; ++k) LogStarEvents(k, events[k], counts[k]);
}

// Every stats line (10 s): the star's slots (a host) or the relayed players (a guest that got any).
void StarStatsLine() noexcept {
    if (g_star) {
        char names[lk::kMaxGuests][wire::kMaxNameBytes + 1] = {};
        AcquireSRWLockShared(&g_rx);
        if (g_have_peer_name) std::snprintf(names[0], sizeof(names[0]), "%s", g_peer_name.name);
        ReleaseSRWLockShared(&g_rx);
        const char* state[lk::kMaxGuests] = {};
        unsigned connected = 0;
        AcquireSRWLockShared(&g_tx);
        for (unsigned k = 0; k < g_set.guests(); ++k) {
            state[k] = lk::LinkStateName(g_set.slot(k).state());
            connected += g_set.slot(k).state() == lk::LinkState::connected ? 1u : 0u;
            if (k > 0 && g_star_peers[k].have_name) std::snprintf(names[k], sizeof(names[k]), "%s", g_star_peers[k].name.name);
        }
        ReleaseSRWLockShared(&g_tx);
        char text[2048];
        int at = std::snprintf(text, sizeof(text), "[link] star 10s: players=%u guests %u/%u connected", g_players, connected, g_set.guests());
        for (unsigned k = 0; k < g_set.guests() && at > 0 && static_cast<std::size_t>(at) < sizeof(text); ++k)
            at += std::snprintf(text + at, sizeof(text) - static_cast<std::size_t>(at), " | g%u %s rx=%lld relayed_from=%lld relayed_to=%lld name='%s'",
                                k + 1, state[k], static_cast<long long>(g_star_rx[k]), static_cast<long long>(g_star_relayed_from[k]),
                                static_cast<long long>(g_star_relayed_to[k]), names[k]);
        Log("%s", text);
        // the further guests' messages, in a line of its own: with eight players both together would not fit one
        at = std::snprintf(text, sizeof(text), "[link] star 10s: further guests:");
        AcquireSRWLockShared(&g_tx);
        for (unsigned k = 1; k < g_set.guests() && at > 0 && static_cast<std::size_t>(at) < sizeof(text); ++k) {
            const StarPeer& p = g_star_peers[k];
            if (!p.generation) continue;  // never here
            at += std::snprintf(text + at, sizeof(text) - static_cast<std::size_t>(at),
                                " g%u save sent=%llu received=%llu, messages=%llu waiting=%u missed=%llu overflows=%llu |", k + 1,
                                static_cast<unsigned long long>(g_star_save[k].sent), static_cast<unsigned long long>(g_star_save[k].received),
                                static_cast<unsigned long long>(p.sent), p.out ? p.out->size(1) + p.out->size(3) + p.out->size(6) : 0u,
                                static_cast<unsigned long long>(p.lost), static_cast<unsigned long long>(p.overflows));
        }
        if (at > 0 && static_cast<std::size_t>(at) < sizeof(text))
            at += std::snprintf(text + at, sizeof(text) - static_cast<std::size_t>(at),
                                " scene to further guests=%lld | not relayed (far away)=%lld | Steam send ring full=%lld | their messages dropped=%lld",
                                static_cast<long long>(g_star_scene_sent), static_cast<long long>(g_star_thinned), static_cast<long long>(g_star_tx_full),
                                static_cast<long long>(g_star_dropped_rel));
        for (const StarDrop& s : g_star_drops) {
            if (!s.n || at <= 0 || static_cast<std::size_t>(at) >= sizeof(text)) break;
            char m[5] = {};
            for (int i = 0; i < 4; ++i) {
                const char ch = static_cast<char>(s.magic >> (8 * i));
                m[i] = ch >= 0x20 && ch < 0x7F ? ch : '?';
            }
            at += std::snprintf(text + at, sizeof(text) - static_cast<std::size_t>(at), " %s %llu", m, static_cast<unsigned long long>(s.n));
        }
        ReleaseSRWLockShared(&g_tx);
        Log("%s", text);
        return;
    }
    long long any = 0;
    for (unsigned o = 0; o <= lk::kMaxGuests; ++o) any += g_relayed_rx[o];
    if (g_host || !any) return;
    char names[lk::kMaxGuests + 1][wire::kMaxNameBytes + 1] = {};
    AcquireSRWLockShared(&g_relay_lock);
    for (unsigned o = 0; o <= lk::kMaxGuests; ++o)
        if (g_have_relay_name[o]) std::snprintf(names[o], sizeof(names[o]), "%s", g_relay_name[o].name);
    ReleaseSRWLockShared(&g_relay_lock);
    char text[1024];
    int at = std::snprintf(text, sizeof(text), "[link] relayed 10s: frames from");
    const auto more = [&] { return at > 0 && static_cast<std::size_t>(at) < sizeof(text); };
    for (unsigned o = 1; o <= lk::kMaxGuests && more(); ++o)
        if (o <= 2 || g_relayed_rx[o]) at += std::snprintf(text + at, sizeof(text) - static_cast<std::size_t>(at), " g%u=%lld", o, static_cast<long long>(g_relayed_rx[o]));
    if (more()) at += std::snprintf(text + at, sizeof(text) - static_cast<std::size_t>(at), " names");
    for (unsigned o = 1; o <= lk::kMaxGuests && more(); ++o)
        if (o <= 2 || g_relayed_rx[o]) at += std::snprintf(text + at, sizeof(text) - static_cast<std::size_t>(at), " g%u='%s'", o, names[o]);
    Log("%s", text);
}

void OnDatagram(void*, const std::uint8_t* data, std::size_t size, const lab::Endpoint& from) noexcept {
    constexpr unsigned kMaxFrames = 32, kMaxEvents = 16, kMaxJoints = 2;
    wire::Pose poses[kMaxFrames];
    unsigned pose_count = 0;
    static thread_local wire::JointFrame joints[kMaxJoints];  // transport thread only
    unsigned joint_count = 0;
    lk::Event events[kMaxEvents];
    unsigned event_count = 0;
    const std::uint64_t now = NowMs();
    if (static_cast<LONG64>(now) < InterlockedCompareExchange64(&g_blackout_until, 0, 0)) {
        InterlockedIncrement64(&g_blackout_dropped);  // hidden tests: a link outage on this side
        return;
    }
    if (g_star) {  // more than two players: a datagram of a further guest slot goes there; slot 0 goes on below as always
        AcquireSRWLockShared(&g_tx);
        const unsigned slot = g_set.Route(data, size, from, now);
        ReleaseSRWLockShared(&g_tx);
        if (slot != 0) {
            StarDatagram(slot, data, size, from, now);
            return;
        }
    }
    RelayFrames star_frames;  // g_star: slot 0's presence frames for the other guest slots
    wire::NameFrame relay_name;  // a guest: a RELAYED name (the newest in the datagram) and its origin
    int relay_name_origin = -1;
    bool new_session = false;
    lab::Endpoint committed{};
    wire::NameFrame name;
    bool have_name = false;
    static thread_local wire::GearFrame gear;  // transport thread only
    bool have_gear = false;
    constexpr unsigned kMaxRes = 4;
    static thread_local wire::GearRes res[kMaxRes];
    unsigned res_count = 0;
    constexpr unsigned kMaxLooks = 4;
    static thread_local wire::GearLook looks[kMaxLooks];
    unsigned look_count = 0;
    static thread_local wire::GearPose gpose;
    bool have_gpose = false;
    constexpr unsigned kMaxSpeech = 16;
    static thread_local wire::Speech speech[kMaxSpeech];
    unsigned speech_count = 0;
    constexpr unsigned kMaxSound = 2;
    static thread_local wire::SoundFrame sound[kMaxSound];  // transport thread only
    unsigned sound_count = 0;
    static thread_local wire::VehicleFrame vehicle;  // transport thread only
    bool have_vehicle = false;
    constexpr unsigned kMaxDrive = 16;
    static thread_local RxD drive[kMaxDrive];  // transport thread only
    unsigned drive_count = 0;
    constexpr unsigned kMaxCombat = 8;
    static thread_local RxC combat[kMaxCombat];  // transport thread only
    static thread_local int combat_kind[kMaxCombat];
    unsigned combat_count = 0;

    AcquireSRWLockExclusive(&g_tx);
    const lk::Delivery d = g_session.OnDatagram(data, size, from, now);
    new_session = d.new_session;
    // Friendly visits (review): over Steam the per-visit code admits only the joiner the host checked; another account that
    // completed the handshake with it is cut before anything of its datagram is taken, and the pin stays open.
    if (new_session && g_visit_host && g_use_steam && !g_star) {
        const lab::Endpoint p = g_session.peer();
        const std::uint64_t got = p.address ? lab::SteamIdOf(p) : 0;
        if (!visit::VisitPeerOk(g_visit_expect, got)) {
            g_session.EndCurrent(now);
            g_session.Unpin(true);
            InterlockedExchange(&g_state, static_cast<long>(g_session.state()));
            ReleaseSRWLockExclusive(&g_tx);
            Log("[link] visit: an account other than the joiner the host took completed the handshake with the per-visit code: cut, "
                "the pin stays open for the visitor");
            return;
        }
    }
    if (new_session) {
        g_star0_missed = false;
        g_name_sends = 0;  // the new partner gets our name with the next sends
        for (auto& t : g_rel_tx) t.Reset();
        for (auto& r : g_rel_rx) r.Reset();
        if (g_seal_wanted) {  // round 48 (M14 G24): the new session's channel 4 keys (counters from 0)
            std::uint8_t tx[lk::kSealKeyBytes], rx[lk::kSealKeyBytes];
            const bool keys = g_session.SealKeys(tx, rx);
            const bool ok = keys && g_seal.Start(tx, rx, g_host, static_cast<std::uint8_t>(lk::kSaveChannel));
            lk::SecureZero(tx, sizeof(tx));
            lk::SecureZero(rx, sizeof(rx));
            if (!ok) g_seal.Stop();
            g_seal_session = g_session.session_number();
            g_seal_tx_logged = g_seal_rx_logged = false;
            LogLater(ok ? "[link] channel 4 (the save transfer) sealed with AES-256-GCM (CNG) for session %u: keys fresh for this session"
                        : "[link] channel 4: the seal did not start for session %u (CNG): nothing is sent on it this session", g_seal_session);
        }
    }
    unsigned messages = 0;
    if (d.data && lk::ValidateBody(d.body, d.size, messages)) {
        lk::MessageReader reader(d.body, d.size);
        lk::Message m{};
        bool any_pose = false;
        while (reader.Next(m)) {
            if (m.type == static_cast<std::uint8_t>(lk::MsgType::frame)) {
                if (g_star && wire::IsPresenceFrame(m.data, m.size)) {
                    star_frames.Add(m.data, m.size);
                    InterlockedIncrement64(&g_star_rx[0]);
                }
                wire::Pose p;
                if (pose_count < kMaxFrames && wire::DecodePose(m.data, m.size, p)) {
                    poses[pose_count++] = p;
                    any_pose = true;
                } else if (joint_count < kMaxJoints && wire::DecodeJoints(m.data, m.size, joints[joint_count])) {
                    ++joint_count;
                } else if (wire::DecodeName(m.data, m.size, name)) {
                    have_name = true;  // the newest in the datagram wins
                } else if (wire::DecodeGear(m.data, m.size, gear)) {
                    have_gear = true;
                } else if (res_count < kMaxRes && wire::DecodeGearRes(m.data, m.size, res[res_count])) {
                    ++res_count;
                } else if (look_count < kMaxLooks && wire::DecodeGearLook(m.data, m.size, looks[look_count])) {
                    ++look_count;
                } else if (wire::DecodeGearPose(m.data, m.size, gpose)) {
                    have_gpose = true;
                } else if (sound_count < kMaxSound && wire::DecodeSound(m.data, m.size, sound[sound_count])) {
                    ++sound_count;
                } else if (wire::DecodeVehicle(m.data, m.size, vehicle)) {
                    have_vehicle = true;  // the newest in the datagram wins
                } else if (LooksLikeDriveFrame(m.data, m.size)) {
                    if (drive_count < kMaxDrive) {
                        std::memcpy(drive[drive_count].bytes, m.data, m.size);
                        drive[drive_count].size = static_cast<std::uint8_t>(m.size);
                        ++drive_count;
                    } else {
                        InterlockedIncrement64(&g_rx_drive_dropped);
                    }
                } else if (LooksLikeFunFrame(m.data, m.size)) {  // Fun modes: from this link's other end (the host's first guest, or the host)
                    FunTake(m.data, m.size, g_host ? 1u : 0u, g_generation + (new_session ? 1u : 0u));
                } else if (const int ck = CombatKindOf(m.data, m.size); ck >= 0) {
                    if (combat_count < kMaxCombat) {
                        std::memcpy(combat[combat_count].bytes, m.data, m.size);
                        combat[combat_count].size = static_cast<std::uint16_t>(m.size);
                        combat_kind[combat_count] = ck;
                        ++combat_count;
                    } else {
                        InterlockedIncrement64(&g_rx_cdropped[ck]);
                    }
                }
            } else if (m.type == static_cast<std::uint8_t>(lk::MsgType::reliable)) {
                lk::ReliableMsg r{};
                if (lk::DecodeReliable(m, r) && r.channel >= 1 && r.channel < lk::kReliableChannels)
                    g_rel_rx[r.channel].Accept(r.id, r.payload, r.size, now);
            } else if (m.type == static_cast<std::uint8_t>(lk::MsgType::relack)) {
                lk::RelAckMsg a{};
                if (lk::DecodeRelAck(m, a) && a.channel >= 1 && a.channel < lk::kReliableChannels)
                    g_rel_tx[a.channel].OnRelAck(a.next_expected, a.bits, a.free_slots, now);
            } else if (m.type == static_cast<std::uint8_t>(lk::MsgType::close)) {
                g_session.OnPeerClose(now);
            } else if (m.type == static_cast<std::uint8_t>(lk::MsgType::relayed) && !g_host) {
                // More than two players (stage 0): another guest's presence frame the host forwarded. Counted per origin and
                // its name kept; stage 1 draws it.
                lk::RelayedMsg rm{};
                if (lk::DecodeRelayed(m, rm)) {
                    InterlockedIncrement64(&g_relayed_rx[rm.origin]);
                    ExtraTake(rm.origin, rm.frame, rm.size, now, g_generation);  // that player's body on this guest's screen
                    if (rm.origin >= 1 && rm.origin < lk::kMaxPlayers && LooksLikeFunFrame(rm.frame, rm.size))
                        FunTake(rm.frame, rm.size, rm.origin, ExtraEpoch(rm.origin, g_generation));  // and her Fun modes' state
                    if (rm.size >= 4 && rm.frame[2] == 'N' && wire::DecodeName(rm.frame, rm.size, relay_name)) relay_name_origin = rm.origin;
                }
            }
        }
        if (any_pose) g_session.jitter().OnPacket(static_cast<std::uint32_t>(now), d.send_ms, now);
    }
    // In-order reliable messages of the speech channel; anything that is not a valid STS1 is dropped
    // (it was delivered, so it is acknowledged either way).
    {
        std::uint8_t buf[lk::kMaxReliableMessage];
        std::size_t got = 0;
        // At most kMaxSpeech per pump: the rest stays in the receiver for the next one (never dropped unseen).
        while (speech_count < kMaxSpeech && g_rel_rx[wire::kSpeechChannel].Drain(buf, sizeof(buf), got, now)) {
            if (wire::DecodeSpeech(buf, got, speech[speech_count])) ++speech_count;
            else InterlockedIncrement64(&g_rx_speech_bad);
        }
        // Channel 4: the save transfer (STX1), queued for its reader. The generation is the session's (bumped below
        // under g_rx for a new one; this thread is its only writer).
        if (new_session) {
            AcquireSRWLockExclusive(&g_save_lock);
            g_save_count = 0;
            ReleaseSRWLockExclusive(&g_save_lock);
        }
        DrainSaveLocked(now, g_generation + (new_session ? 1u : 0u));
        // Channel 3: the vehicle events (SVM1, vehicle_share.cpp), queued for the game thread the same way.
        if (new_session) {
            AcquireSRWLockExclusive(&g_veh_lock);
            g_veh_count = 0;
            ReleaseSRWLockExclusive(&g_veh_lock);
        }
        DrainVehicleEventsLocked(now, g_generation + (new_session ? 1u : 0u));
        // Channel 1: the world events (SWS1, world_share.cpp), the same way.
        if (new_session) {
            AcquireSRWLockExclusive(&g_world_lock);
            g_world_count = 0;
            ReleaseSRWLockExclusive(&g_world_lock);
        }
        DrainWorldEventsLocked(now, g_generation + (new_session ? 1u : 0u));
        // Channel 5: the assets (STT1, texture_share.cpp), the same way.
        if (new_session) {
            AcquireSRWLockExclusive(&g_asset_lock);
            g_asset_count = 0;
            ReleaseSRWLockExclusive(&g_asset_lock);
        }
        DrainAssetsLocked(now, g_generation + (new_session ? 1u : 0u));
        // Channel 6: the combat messages (SCB1, the enemy rounds), the same way.
        if (new_session) {
            AcquireSRWLockExclusive(&g_combat_lock);
            g_combat_count = 0;
            g_odra_count = 0;  // round 28 O3: SOD1
            AcquireSRWLockExclusive(&g_bt_lock);  // round 28 B1: BTS1
            g_bt_count = 0;
            g_bt_head = 0;
            ReleaseSRWLockExclusive(&g_bt_lock);
            AcquireSRWLockExclusive(&g_scn_lock);  // round 32 B: SCN1
            g_scn_count = 0;
            g_scn_head = 0;
            ReleaseSRWLockExclusive(&g_scn_lock);
            AcquireSRWLockExclusive(&g_bst_lock);  // round 34 F: BST1
            g_bst_count = 0;
            g_bst_head = 0;
            g_bht_count = 0;  // round 35 S1: BHT1
            g_bht_head = 0;
            ReleaseSRWLockExclusive(&g_bst_lock);
            AcquireSRWLockExclusive(&g_ord_lock);  // round 39 G40: ORD1
            g_ord_count = 0;
            g_ord_head = 0;
            ReleaseSRWLockExclusive(&g_ord_lock);
            AcquireSRWLockExclusive(&g_sub_lock);  // round 39 G48: SUB1
            g_sub_count = 0;
            g_sub_head = 0;
            ReleaseSRWLockExclusive(&g_sub_lock);
            AcquireSRWLockExclusive(&g_png_lock);  // round 41 G60: PNG1
            g_png_count = 0;
            g_png_head = 0;
            ReleaseSRWLockExclusive(&g_png_lock);
            AcquireSRWLockExclusive(&g_hey_lock);  // round 42: HEY1
            g_hey_count = 0;
            g_hey_head = 0;
            ReleaseSRWLockExclusive(&g_hey_lock);
            AcquireSRWLockExclusive(&g_vis_lock);  // friendly visits: VIS1
            g_vis_count = 0;
            g_vis_head = 0;
            ReleaseSRWLockExclusive(&g_vis_lock);
            AcquireSRWLockExclusive(&g_thr_lock);  // round 46 (M12 G101): THR1
            g_thr_count = 0;
            g_thr_head = 0;
            ReleaseSRWLockExclusive(&g_thr_lock);
            AcquireSRWLockExclusive(&g_bag_lock);  // round 43 G68: BAG1
            g_bag_count = 0;
            g_bag_head = 0;
            ReleaseSRWLockExclusive(&g_bag_lock);
            AcquireSRWLockExclusive(&g_bot_lock);  // round 44 G75: BOT1
            g_bot_count = 0;
            g_bot_head = 0;
            ReleaseSRWLockExclusive(&g_bot_lock);
            AcquireSRWLockExclusive(&g_ldg_lock);  // round 42 G63: LDG1
            g_ldg_count = 0;
            g_ldg_head = 0;
            ReleaseSRWLockExclusive(&g_ldg_lock);
            AcquireSRWLockExclusive(&g_bbs_lock);  // round 42 G64: BBS1
            g_bbs_count = 0;
            g_bbs_head = 0;
            ReleaseSRWLockExclusive(&g_bbs_lock);
            ReleaseSRWLockExclusive(&g_combat_lock);
        }
        DrainCombatLocked(now, g_generation + (new_session ? 1u : 0u));
        // Other channels are not used by this build: drained and dropped so their windows never fill.
        for (unsigned ch = 1; ch < lk::kReliableChannels; ++ch)
            if (ch != wire::kSpeechChannel && ch != lk::kSaveChannel && ch != kVehicleEventChannel && ch != kWorldEventChannel && ch != lk::kAssetChannel &&
                ch != lk::kCombatChannel)
                while (g_rel_rx[ch].Drain(buf, sizeof(buf), got, now)) {
                }
    }
    if (g_star) StarRelayLocked(0, star_frames, now);
    lk::Event e{};
    while (event_count < kMaxEvents && g_session.PopEvent(e)) events[event_count++] = e;
    InterlockedExchange(&g_state, static_cast<long>(g_session.state()));
    committed = g_session.peer();
    ReleaseSRWLockExclusive(&g_tx);
    if (relay_name_origin >= 0) {
        AcquireSRWLockExclusive(&g_relay_lock);
        g_relay_name[relay_name_origin] = relay_name;
        g_have_relay_name[relay_name_origin] = true;
        g_relay_name_generation[relay_name_origin] = g_generation;
        ReleaseSRWLockExclusive(&g_relay_lock);
    }

    if (g_use_steam && new_session && g_host && committed.address) g_steam.set_peer(lab::SteamIdOf(committed));

    if (pose_count || joint_count || have_name || have_gear || res_count || look_count || have_gpose || speech_count || sound_count || have_vehicle ||
        drive_count || combat_count || new_session) {
        AcquireSRWLockExclusive(&g_rx);
        if (new_session) {
            for (unsigned k = 0; k < kCKinds; ++k) g_cq_count[k] = 0;
            g_dq_count = 0;
            g_mq_count = 0;
            g_have_rx_mseq = false;
            g_aq_count = 0;
            g_have_rx_aseq = false;
            g_sq_count = 0;
            g_q_count = 0;
            g_have_rx_seq = false;
            g_jq_count = 0;
            g_have_rx_jseq = false;
            g_have_peer_name = false;
            g_gq_count = 0;
            g_have_rx_gseq = false;
            g_rq_count = 0;
            g_vq_count = 0;
            g_kq_count = 0;
            ++g_generation;
        }
        for (unsigned i = 0; i < sound_count; ++i) {
            const wire::SoundFrame& f = sound[i];
            // Duplicates (and frames older than 64 seqs) are dropped; a reordered frame is kept (its stops matter):
            // a bitmap of the seqs seen behind the newest one.
            if (g_have_rx_aseq) {
                const int diff = static_cast<std::int16_t>(static_cast<std::uint16_t>(f.seq - g_last_rx_aseq));
                if (diff > 0) {
                    g_rx_aseen = diff >= 64 ? 1ull : (g_rx_aseen << diff) | 1ull;
                    g_last_rx_aseq = f.seq;
                } else {
                    const int back = -diff;
                    if (back >= 64 || (g_rx_aseen >> back) & 1ull) continue;
                    g_rx_aseen |= 1ull << back;
                }
            } else {
                g_last_rx_aseq = f.seq;
                g_rx_aseen = 1;
            }
            g_have_rx_aseq = true;
            RxA& slot = g_aqueue[(g_aq_head + g_aq_count) % kAQueue];
            slot.f = f;
            slot.generation = g_generation;
            if (g_aq_count < kAQueue) ++g_aq_count;
            else g_aq_head = (g_aq_head + 1) % kAQueue;
            InterlockedIncrement64(&g_rx_sound);
        }
        for (unsigned i = 0; i < speech_count; ++i) {
            RxS& slot = g_squeue[(g_sq_head + g_sq_count) % kSQueue];
            slot.s = speech[i];
            slot.generation = g_generation;
            if (g_sq_count < kSQueue) ++g_sq_count;
            else g_sq_head = (g_sq_head + 1) % kSQueue;
            InterlockedIncrement64(&g_rx_speech);
        }
        for (unsigned i = 0; i < look_count; ++i) {
            RxV& slot = g_vqueue[(g_vq_head + g_vq_count) % kVQueue];
            slot.l = looks[i];
            slot.generation = g_generation;
            if (g_vq_count < kVQueue) ++g_vq_count;
            else g_vq_head = (g_vq_head + 1) % kVQueue;
        }
        if (have_vehicle && !(g_have_rx_mseq && static_cast<std::int32_t>(vehicle.seq - g_last_rx_mseq) <= 0)) {
            g_last_rx_mseq = vehicle.seq;
            g_have_rx_mseq = true;
            RxM& slot = g_mqueue[(g_mq_head + g_mq_count) % kMQueue];
            slot.f = vehicle;
            slot.generation = g_generation;
            if (g_mq_count < kMQueue) ++g_mq_count;
            else g_mq_head = (g_mq_head + 1) % kMQueue;
            InterlockedIncrement64(&g_rx_vehicle);
        }
        for (unsigned i = 0; i < combat_count; ++i) {
            const unsigned k = static_cast<unsigned>(combat_kind[i]), cap = kCQueueCap[k];
            RxC& slot = g_cqueue[k][(g_cq_head[k] + g_cq_count[k]) % cap];
            std::memcpy(slot.bytes, combat[i].bytes, combat[i].size);
            slot.size = combat[i].size;
            slot.generation = g_generation;
            if (g_cq_count[k] < cap) ++g_cq_count[k];
            else g_cq_head[k] = (g_cq_head[k] + 1) % cap, InterlockedIncrement64(&g_rx_cdropped[k]);
            InterlockedIncrement64(&g_rx_cframes[k]);
        }
        for (unsigned i = 0; i < drive_count; ++i) {
            RxD& slot = g_dqueue[(g_dq_head + g_dq_count) % kDQueue];
            slot = drive[i];
            slot.generation = g_generation;
            if (g_dq_count < kDQueue) ++g_dq_count;
            else g_dq_head = (g_dq_head + 1) % kDQueue, InterlockedIncrement64(&g_rx_drive_dropped);
            InterlockedIncrement64(&g_rx_drive);
        }
        if (have_gpose) {
            RxK& slot = g_kqueue[(g_kq_head + g_kq_count) % kKQueue];
            slot.p = gpose;
            slot.generation = g_generation;
            if (g_kq_count < kKQueue) ++g_kq_count;
            else g_kq_head = (g_kq_head + 1) % kKQueue;
        }
        for (unsigned i = 0; i < res_count; ++i) {
            RxR& slot = g_rqueue[(g_rq_head + g_rq_count) % kRQueue];
            slot.r = res[i];
            slot.generation = g_generation;
            if (g_rq_count < kRQueue) ++g_rq_count;
            else g_rq_head = (g_rq_head + 1) % kRQueue;
        }
        if (have_gear && !(g_have_rx_gseq && static_cast<std::int32_t>(gear.seq - g_last_rx_gseq) <= 0)) {
            g_last_rx_gseq = gear.seq;
            g_have_rx_gseq = true;
            RxG& slot = g_gqueue[(g_gq_head + g_gq_count) % kGQueue];
            slot.f = gear;
            slot.ms = now;
            slot.generation = g_generation;
            if (g_gq_count < kGQueue) ++g_gq_count;
            else g_gq_head = (g_gq_head + 1) % kGQueue;
            InterlockedIncrement64(&g_rx_gears);
        }
        if (have_name) {
            g_peer_name = name;
            g_have_peer_name = true;
            g_peer_name_generation = g_generation;
            InterlockedIncrement64(&g_rx_names);
        }
        for (unsigned i = 0; i < joint_count; ++i) {
            const wire::JointFrame& f = joints[i];
            if (g_have_rx_jseq && static_cast<std::int32_t>(f.seq - g_last_rx_jseq) <= 0) continue;
            g_last_rx_jseq = f.seq;
            g_have_rx_jseq = true;
            RxJ& slot = g_jqueue[(g_jq_head + g_jq_count) % kJQueue];
            slot.f = f;
            slot.ms = now;
            slot.generation = g_generation;
            if (g_jq_count < kJQueue) ++g_jq_count;
            else g_jq_head = (g_jq_head + 1) % kJQueue;
            InterlockedIncrement64(&g_rx_joints);
        }
        for (unsigned i = 0; i < pose_count; ++i) {
            const wire::Pose& p = poses[i];
            // Drop stale/duplicate frames (unsigned wrap-safe "newer").
            if (g_have_rx_seq && static_cast<std::int32_t>(p.seq - g_last_rx_seq) <= 0) continue;
            g_last_rx_seq = p.seq;
            g_have_rx_seq = true;
            const unsigned slot = (g_q_head + g_q_count) % 64;
            g_queue[slot] = Rx{p, now, g_generation};
            if (g_q_count < 64) ++g_q_count;
            else g_q_head = (g_q_head + 1) % 64;
            InterlockedIncrement64(&g_rx_frames);
        }
        ReleaseSRWLockExclusive(&g_rx);
    }
    DeliverSaves();
    LogEvents(events, event_count);
}

void StatsTick(std::uint64_t now) noexcept;  // round 49 (M15 G131): below

void OnIdle(void*) noexcept {
    constexpr unsigned kMaxEvents = 16;
    lk::Event events[kMaxEvents];
    unsigned event_count = 0;
    const std::uint64_t now = NowMs();
    AcquireSRWLockExclusive(&g_tx);
    // The reliable channel (as the link harness drives it): due first transmissions and retransmissions
    // (within the per-tick budget) and the receivers' acknowledgements, in small DATA packets of their own.
    if (g_session.CanSendData()) {
        std::size_t budget = lk::kRetransmitBudgetBytes;
        const std::uint32_t rto = g_session.rtt().rto_ms();
        // 4 packets per tick; up to 16 while the save transfer has data queued at the title / loading screen.
        unsigned cap = lk::ReliablePacketsPerTick(!g_rel_tx[lk::kSaveChannel].idle(), InterlockedCompareExchange(&g_save_burst, 0, 0) != 0);
        if (g_use_steam) {  // round 49 (M15 G131, M2 G07): no more than Steam can send (its pending bytes, our send ring)
            const unsigned paced = lab::PacedReliablePackets(cap, g_steam.pending_bytes());
            if (paced < cap) InterlockedIncrement64(&g_paced);
            cap = paced;
        }
        for (unsigned packets = 0; packets < cap; ++packets) {
            const bool due = lk::ReliableDue(g_rel_tx, now, rto, budget);
            lk::RelAckState acks[lk::kReliableChannels];
            bool any_ack = false;
            for (unsigned ch = 0; ch < lk::kReliableChannels; ++ch) {
                acks[ch] = lk::RelAckState{};
                lk::ReliableReceiver& rx = g_rel_rx[ch];
                if (ch == 0 || !rx.dirty() || (!due && now - rx.dirty_since() < lk::kAckDelayMs)) continue;
                acks[ch].due = true;
                rx.AckState(acks[ch].next_expected, acks[ch].bits, acks[ch].free_slots);
                rx.ClearDirty();
                any_ack = true;
            }
            if (!due && !any_ack) break;
            lk::BodyWriter w(g_body, sizeof(g_body));
            lk::PackBody(w, nullptr, 0, acks, g_rel_tx, now, rto, budget);
            if (!w.size() || !g_session.SendData(g_body, w.size(), now)) break;
        }
    }
    g_session.OnTimer(now);
    // Save messages left in the channel while the queue was full: taken as soon as it has room again.
    DrainSaveLocked(now, g_generation);
    DrainAssetsLocked(now, g_generation);
    DrainCombatLocked(now, g_generation);
    lk::Event e{};
    while (event_count < kMaxEvents && g_session.PopEvent(e)) events[event_count++] = e;
    InterlockedExchange(&g_state, static_cast<long>(g_session.state()));
    ReleaseSRWLockExclusive(&g_tx);
    DeliverSaves();
    LogEvents(events, event_count);
    StarIdle(now);
    StatsTick(now);
}

void SteamReady(void*) noexcept {
    char self[24];
    redact::FormatSteam(steam::SelfId(), self, sizeof(self));  // round 48 (M14 G24): masked
    Log("[net] steam transport ready (self=%s)", self);
    // Round 49 (M15 G131, M2 G10): back after a restart: the link runs again; a host's transport takes its peer again.
    InterlockedExchange(&g_restart_attempt, 0);
    if (InterlockedExchange(&g_restart_pending, 0) || g_failed) {
        InterlockedExchange(&g_failed, 0);
        SetReason("");
        Log("[link] steam transport back after %ld restart(s): the link runs again", static_cast<long>(g_restarts));
    }
    if (g_host) {
        AcquireSRWLockShared(&g_tx);
        const bool has = g_session.has_peer();
        const lab::Endpoint peer = g_session.peer();
        ReleaseSRWLockShared(&g_tx);
        if (has && peer.address) g_steam.set_peer(lab::SteamIdOf(peer));
        for (unsigned k = 1; g_star && k < g_set.guests(); ++k) {  // more than two players
            AcquireSRWLockShared(&g_tx);
            const bool live = g_set.slot(k).live();
            const lab::Endpoint p = g_set.slot(k).peer();
            ReleaseSRWLockShared(&g_tx);
            if (live && p.address) g_steam.set_peer_slot(k, lab::SteamIdOf(p));
        }
    }
}
void SteamFailed(void*, const char* reason) noexcept {
    { char r_[96]; std::snprintf(r_, sizeof(r_), "steam: %s", reason ? reason : "failed"); SetReason(r_); }
    InterlockedExchange(&g_failed, 1);
    Log("[net] steam transport failed: %s", reason ? reason : "?");
    // Round 49 (M15 G131, M2 G10): the restart thread takes it from here (not this thread: it cannot stop itself).
    // Review M15: an acquisition fault (steam_owner latches it) counts as a fault too: one restart a run, not forever.
    const bool fault = g_steam.faulted() || steam::Halted() || (reason && std::strcmp(reason, "fault") == 0);
    if (!g_restart_event || g_restart_stop) return;
    if (!lab::RestartAllowed(fault, static_cast<unsigned>(g_fault_restarts))) {
        Log("[link] steam transport: no restart after a second fault inside steamclient: co-op stays off for this run (restart the game)");
        return;
    }
    InterlockedExchange(&g_restart_fault, fault ? 1 : 0);
    InterlockedExchange(&g_restart_pending, 1);
    SetEvent(g_restart_event);
}

DWORD WINAPI RestartThread(LPVOID) {
    for (;;) {
        WaitForSingleObject(g_restart_event, INFINITE);
        if (g_restart_stop) return 0;
        const bool fault = g_restart_fault != 0;
        const unsigned attempt = static_cast<unsigned>(InterlockedIncrement(&g_restart_attempt)) - 1;
        const std::uint32_t delay = lab::RestartDelayMs(attempt);
        {
            char r_[96];
            std::snprintf(r_, sizeof(r_), "Steam networking not ready: retrying in %u s", delay / 1000);
            SetReason(r_);
        }
        Log("[link] steam transport %s: restarting it in %u s (restart #%ld%s)", fault ? "faulted" : "failed", delay / 1000,
            static_cast<long>(g_restarts) + 1, fault ? ", the one restart after a fault" : "");
        for (std::uint32_t waited = 0; waited < delay && !g_restart_stop; waited += 100) Sleep(100);
        if (g_restart_stop) return 0;
        g_steam.stop();
        steam::RetryAfterFailure(fault);
        if (fault) InterlockedIncrement(&g_fault_restarts);
        InterlockedIncrement(&g_restarts);
        if (!g_steam.start(g_steam_config, g_steam_sink)) {
            Log("[link] steam transport restart #%ld did not start (error %d): trying again", static_cast<long>(g_restarts),
                static_cast<int>(g_steam.error()));
            InterlockedExchange(&g_restart_fault, 0);
            SetEvent(g_restart_event);
            continue;
        }
        if (g_restart_stop) g_steam.request_shutdown();  // the game began to shut down during the start
        Log("[link] steam transport restarted (#%ld): waiting for Steam", static_cast<long>(g_restarts));
    }
}

// Round 49 (M15 G131; M2 G07 / G15): transport thread, every idle tick (g_tx not held).
void StatsTick(std::uint64_t now) noexcept {
    if (now - g_rate_base_ms < kRateWindowMs && g_rate_base_ms) return;
    netstats::Counters c{};
    AcquireSRWLockExclusive(&g_tx);
    const lk::SessionStats& ss = g_session.stats();
    c.tx_bytes = ss.tx_bytes;
    c.rx_bytes = ss.rx_bytes;
    for (unsigned ch = 1; ch < lk::kReliableChannels && ch < netstats::kChannels; ++ch) c.rel_bytes[ch] = g_rel_tx[ch].sent_bytes();
    for (const auto& t : g_rel_tx) c.retransmits += t.retransmits();
    for (unsigned k = 1; g_star && k < g_set.guests(); ++k) {  // more than two players: this host's whole traffic, every guest's
        const lk::SessionStats& gs = g_set.slot(k).stats();
        c.tx_bytes += gs.tx_bytes;
        c.rx_bytes += gs.rx_bytes;
        for (unsigned ch = 1; ch < lk::kReliableChannels && ch < netstats::kChannels; ++ch) c.rel_bytes[ch] += g_star_peers[k].rel_tx[ch].sent_bytes();
        for (const auto& t : g_star_peers[k].rel_tx) c.retransmits += t.retransmits();
    }
    const lk::LinkState state = g_session.state();
    const std::uint32_t loss = state == lk::LinkState::connected ? g_session.loss().Permille(now) : 0;
    const std::uint32_t jitter = state == lk::LinkState::connected ? g_session.jitter().jitter_ms() : 0;
    const std::uint32_t rtt = g_session.rtt().have() ? g_session.rtt().srtt_ms() : 0;
    const lk::RejectReason reject = g_session.reject_reason();
    ReleaseSRWLockExclusive(&g_tx);
    if (state == lk::LinkState::connected) g_connecting_since_ms = 0;
    else if (!g_connecting_since_ms) g_connecting_since_ms = now;
    if (!g_rate_base_ms) {  // the first window starts now
        g_rate_base = g_line_base = c;
        g_rate_base_ms = g_line_base_ms = now;
        return;
    }
    const netstats::Rates r = netstats::RatesOf(g_rate_base, c, now - g_rate_base_ms);
    g_rate_base = c;
    g_rate_base_ms = now;
    AcquireSRWLockExclusive(&g_stats_lock);
    g_rates = r;
    g_loss_permille = loss;
    g_jitter_ms = jitter;
    std::snprintf(g_reject, sizeof(g_reject), "%s", reject == lk::RejectReason::none ? "" : lk::RejectReasonName(reject));
    ReleaseSRWLockExclusive(&g_stats_lock);
    if (now - g_line_base_ms < kStatsLineMs) return;
    netstats::Line l;
    l.state = g_failed ? (g_restart_pending ? "retrying" : "error") : lk::LinkStateName(state);
    l.transport = g_use_steam ? "steam" : "udp";
    l.window_s = static_cast<std::uint32_t>((now - g_line_base_ms + 500) / 1000);
    l.rtt_ms = rtt;
    l.jitter_ms = jitter;
    l.loss_permille = loss;
    l.rates = netstats::RatesOf(g_line_base, c, now - g_line_base_ms);
    g_line_base = c;
    g_line_base_ms = now;
    if (g_use_steam) {
        const lab::SteamTransportStats st = g_steam.steam_stats();
        const auto route = g_steam.route();
        l.steam = true;
        l.route = route == stcoop::steam_net::Route::relay ? "relay" : route == stcoop::steam_net::Route::direct ? "direct" : "";
        l.pending = st.quick_valid ? static_cast<std::int64_t>(st.pending_unreliable) + st.pending_reliable : -1;
        l.send_rate = st.quick_valid ? st.send_rate : -1;
        l.ping_ms = st.quick_valid ? st.ping_ms : -1;
        l.quality_permille = st.quick_valid ? st.quality_local : -1;
        l.send_fail = st.send_fail + st.send_invalid;
        l.send_limit = st.send_limit;
        l.ring_full = st.ring_full;
        l.paced = static_cast<std::uint64_t>(g_paced);
        l.restarts = static_cast<std::uint32_t>(g_restarts);
    }
    Log("[link] %s", netstats::StatsLine(l).c_str());
    StarStatsLine();
}
void SteamShutdown(void*) noexcept {
    // Best-effort goodbye so the peer frees its slot at once.
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData()) {
        lk::BodyWriter w(g_body, sizeof(g_body));
        if (w.Add(lk::MsgType::close, nullptr, 0)) g_session.SendData(g_body, w.size(), NowMs());
    }
    for (unsigned k = 1; g_star && k < g_set.guests(); ++k) {  // more than two players: each further guest too
        lk::BodyWriter w(g_body, sizeof(g_body));
        if (g_set.slot(k).CanSendData() && w.Add(lk::MsgType::close, nullptr, 0)) g_set.slot(k).SendData(g_body, w.size(), NowMs());
    }
    ReleaseSRWLockExclusive(&g_tx);
}

bool ParseIpv4(const std::string& text, std::uint32_t& out) noexcept {
    IN_ADDR a{};
    if (InetPtonA(AF_INET, text.c_str(), &a) != 1) return false;
    out = ntohl(a.S_un.S_addr);
    return true;
}

}  // namespace

double NowMsPrecise() noexcept {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

std::uint64_t NowMs() noexcept { return static_cast<std::uint64_t>(NowMsPrecise()); }

void AllowTestImpairment(bool on) noexcept { g_test_impair_allowed = on; }

static bool StartLink(const Config& c) noexcept;

bool Start(const Config& c) noexcept {
    if (InterlockedCompareExchange(&g_running, 1, 0) != 0) return true;
    g_host = c.role == Role::host;
    g_use_steam = c.transport == Transport::steam;
    if (!g_host && c.visit) {
        // Friendly visits (visit.cpp): a visitor's game boots with no host; the code a visit hands over (the lobby chat, or the
        // hidden runs' test broker) starts the link through Retarget. session.ini's secret and peer are never used for it.
        g_held_cfg = c;
        InterlockedExchange(&g_link_held, 1);
        Log("[link] visit=1: the link is held back until a host is found (session.ini's code is not used; the visit hands one over)");
        return true;
    }
    return StartLink(c);
}

static bool StartLink(const Config& c) noexcept {
    // Secret: from the join code; the UDP dev path may fall back to the lab secret.
    lk::SecretStatus ss = lk::ParseSecretText(c.secret.data(), c.secret.size(), g_secret);
    if (ss != lk::SecretStatus::ok) {
        if (!g_use_steam) {
            std::memcpy(g_secret, lk::kLabSecret, lk::kSecretChars);
            Log("[link] no valid secret in session.ini (%s): using the built-in LAN test secret", lk::SecretStatusName(ss));
        } else {
            { char r_[96]; std::snprintf(r_, sizeof(r_), "secret %s", lk::SecretStatusName(ss)); SetReason(r_); }
            Log("[link] disabled: session.ini secret is %s (paste the full DST1 code in the launcher)",
                lk::SecretStatusName(ss));
            InterlockedExchange(&g_failed, 1);
            return false;
        }
    }
    g_secret_valid = true;

    lk::SessionConfig sc{};
    sc.role = g_host ? lk::Role::host : lk::Role::guest;
    sc.play = true;
    // Round 48 (M14 G24): a Steam host takes only its first guest SteamID (pin_guest, default 1); UDP seals channel 4.
    sc.pin_first_peer = g_host && g_use_steam && c.pin_guest;
    g_pin_default = sc.pin_first_peer;  // friendly visits: what VisitEnd puts back
    g_seal_wanted = !g_use_steam;
    if (g_host && g_use_steam) Log("[link] pin_guest=%d: %s", c.pin_guest ? 1 : 0,
                                   c.pin_guest ? "the first guest SteamID that connects is the only one this hosting session takes"
                                               : "any guest with the code may take a free slot");
    if (g_seal_wanted) Log("[link] UDP: the save transfer (channel 4) is sealed with AES-256-GCM, keys fresh for every link session");
    // More than two players, stage 0: a host with max_players 3 runs one session per guest slot (the star).
    g_star = g_host && c.max_players > 2;
    g_players = g_star ? static_cast<unsigned>(c.max_players > static_cast<int>(kMaxPlayers) ? static_cast<int>(kMaxPlayers) : c.max_players) : 2u;
    for (unsigned k = 1; g_star && k < g_players - 1; ++k) {  // about 1 MB a guest, only on such a host; never freed
        if (!g_star_peers[k].out) g_star_peers[k].out = new (std::nothrow) star::OutFifo;
        if (!g_star_in[k]) g_star_in[k] = new (std::nothrow) star::InFifo;
        if (g_star_peers[k].out && g_star_in[k]) continue;
        g_players = k + 1;  // the guests that have their queues
        g_star = g_players > 2;
        Log("[link] max_players=%d: no memory for more than %u players", c.max_players, g_players);
    }
    g_relay_thin = c.relay_thin;
    if (g_star)
        Log("[link] max_players=%u: this host takes up to %u guests (the star: one link session per guest; every further guest gets the "
            "presence relay, the host's save, his story / cutscene follow, structures, enemies and the sight of the shared vehicles; BTs, cargo and driving "
            "a shared vehicle stay with the first guest)%s; relay_thin=%d (%s)",
            g_players, g_players - 1, sc.pin_first_peer ? "; pin_guest: the first accounts that connect are the only ones" : "", g_relay_thin ? 1 : 0,
            !g_relay_thin ? "every frame is relayed" : g_players < players::kThinPlayers ? "only with five or more players" : "far away players get fewer joint frames");
    std::strncpy(sc.build, ST_BUILD_ID, lk::kBuildSize);
    lk::DerivePsk(g_secret, sc.psk);

    if (g_use_steam) {
        if (!g_host && !stcoop::steam::is_individual_steamid(c.peer_steam_id)) {
            { char r_[96]; std::snprintf(r_, sizeof(r_), "no host SteamID in session.ini"); SetReason(r_); }
            Log("[link] disabled: guest needs peer_steamid (from the host's DST1 code)");
            InterlockedExchange(&g_failed, 1);
            return false;
        }
        sc.exact_filter = true;
        sc.peer = g_host ? lab::Endpoint{} : lab::SteamEndpoint(c.peer_steam_id);
        AcquireSRWLockExclusive(&g_tx);
        if (g_star) g_set.Start(sc, lk::SessionIo{nullptr, &Transmit, &Random}, g_players - 1, NowMs());
        else g_session.Start(sc, lk::SessionIo{nullptr, &Transmit, &Random}, NowMs());
        ReleaseSRWLockExclusive(&g_tx);

        lab::SteamTransportConfig t{};
        t.role = g_host ? lab::SteamRole::host : lab::SteamRole::guest;
        t.leg = lab::SteamLeg::messages;
        t.host_id = g_host ? 0 : c.peer_steam_id;
        t.idle_interval_ms = kIdleMs;
        t.accepting = true;
        t.warm_relay = true;
        t.resolve = &steam::Resolve;
        t.pop_request = g_host ? &stcoop::steam_cb::PopSessionRequest : nullptr;
        t.dispatch = stcoop::steam_dispatch::InstallBits(stcoop::steam_dispatch::Variant::both, g_host);
        t.log = &SteamLog;
        // Round 49 (M15 G131, M2 G07): Steam's send clamps and buffer (session.ini steam_send_*; 0 = Steam's default).
        t.send_rate_min = static_cast<std::int32_t>(c.steam_send_rate_min_kbs) * 1024;
        t.send_rate_max = static_cast<std::int32_t>(c.steam_send_rate_max_kbs) * 1024;
        t.send_buffer = static_cast<std::int32_t>(c.steam_send_buffer_kb) * 1024;
        // self_id is learned on the transport thread through Resolve; the
        // guest filter only needs host_id.
        lab::SteamSink sink{};
        sink.on_datagram = &OnDatagram;
        sink.on_idle = &OnIdle;
        sink.on_ready = &SteamReady;
        sink.on_failed = &SteamFailed;
        sink.on_shutdown = &SteamShutdown;
        g_steam_config = t;  // round 49 (M15 G131, M2 G10): what a restart starts again
        g_steam_sink = sink;
        if (!g_restart_event) {
            g_restart_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            HANDLE th = g_restart_event ? CreateThread(nullptr, 0, &RestartThread, nullptr, 0, nullptr) : nullptr;
            if (th) CloseHandle(th);
            else Log("[link] the steam restart thread did not start: a failed Steam transport stays off for this run");
        }
        if (!g_steam.start(t, sink)) {
            { char r_[96]; std::snprintf(r_, sizeof(r_), "steam transport did not start"); SetReason(r_); }
            Log("[link] steam transport failed to start (error %d)", static_cast<int>(g_steam.error()));
            InterlockedExchange(&g_failed, 1);
            return false;
        }
        {
            char peer_text[24];
            redact::FormatSteam(c.peer_steam_id, peer_text, sizeof(peer_text));  // round 48 (M14 G24): masked
            Log("[link] steam %s started; peer=%s", g_host ? "host" : "guest", g_host ? "(any guest)" : peer_text);
        }
        if (c.test_net_latency_ms || c.test_net_jitter_ms || c.test_net_loss_permille) Log("[link] test_net_* ignored (the UDP link only)");
    } else {
        std::uint32_t peer_addr = 0x7F000001;
        if (!ParseIpv4(c.udp_peer, peer_addr)) Log("[link] udp_peer '%s' is not IPv4; using 127.0.0.1", c.udp_peer.c_str());
        sc.exact_filter = false;
        sc.peer = lab::Endpoint{peer_addr, c.udp_port_peer};
        AcquireSRWLockExclusive(&g_tx);
        if (g_star) g_set.Start(sc, lk::SessionIo{nullptr, &Transmit, &Random}, g_players - 1, NowMs());
        else g_session.Start(sc, lk::SessionIo{nullptr, &Transmit, &Random}, NowMs());
        ReleaseSRWLockExclusive(&g_tx);

        lab::TransportConfig t{};
        t.listen_port = c.udp_port_local;
        t.peer_port = g_host ? 0 : c.udp_port_peer;
        t.idle_interval_ms = kIdleMs;
        t.bind_address = 0;  // any
        t.peer_address = peer_addr;
        t.any_source = true;
        t.allow_ephemeral = false;
        const bool impair = c.test_net_latency_ms || c.test_net_jitter_ms || c.test_net_loss_permille;
        if (impair && g_test_impair_allowed) {
            // hidden tests only: this game's sends go through the transport's lab impairment (play test 3: the vehicle sync
            // over a simulated internet)
            t.impair.latency_ms = c.test_net_latency_ms;
            t.impair.jitter_ms = c.test_net_jitter_ms;
            t.impair.loss_permille = c.test_net_loss_permille;
            t.impair.burst_model = c.test_net_burst > 0;
            t.impair.burst = c.test_net_burst > 0 ? c.test_net_burst : 2;
            t.impair.seed = g_host ? 12345u : 54321u;
            Log("[link] TEST impairment on this game's sends: +%u ms, jitter 0..%u ms, loss %u per mille%s", c.test_net_latency_ms, c.test_net_jitter_ms,
                c.test_net_loss_permille, t.impair.burst_model ? " (bursts)" : "");
        } else if (impair) {
            Log("[link] test_net_* ignored (hidden runs only)");
        }
        lab::DatagramSink sink{};
        sink.on_datagram = &OnDatagram;
        sink.on_idle = &OnIdle;
        if (!g_udp.start(t, sink)) {
            { char r_[96]; std::snprintf(r_, sizeof(r_), "udp bind failed on port %u", c.udp_port_local); SetReason(r_); }
            Log("[link] UDP transport failed to start on port %u (error %d)", c.udp_port_local,
                static_cast<int>(g_udp.error()));
            InterlockedExchange(&g_failed, 1);
            return false;
        }
        {
            char peer_text[32];
            redact::FormatIpv4(peer_addr, c.udp_port_peer, peer_text, sizeof(peer_text));  // round 48 (M14 G24): masked when public
            Log("[link] udp %s started: local port %u, peer %s", g_host ? "host" : "guest", c.udp_port_local, peer_text);
        }
    }
    lk::SecureZero(&sc.psk, sizeof(sc.psk));
    return true;
}

bool Running() noexcept { return g_running != 0 && g_failed == 0; }

// ---------------------------------------------------------------- friendly visits (visit.cpp; docs/coop-session.md "Friendly visits")
bool Held() noexcept { return g_link_held != 0; }

bool Retarget(std::uint64_t host_id, const char (&secret)[stcoop::link::kSecretChars]) noexcept {
    if (g_host || InterlockedCompareExchange(&g_link_held, 0, 1) != 1) return false;
    Config c = g_held_cfg;
    c.secret.assign(secret, stcoop::link::kSecretChars);
    if (g_use_steam) c.peer_steam_id = host_id;
    char peer[24];
    redact::FormatSteam(host_id, peer, sizeof(peer));
    Log("[link] visit: the held link starts now: host %s, the per-visit code", g_use_steam ? peer : "(the UDP peer of session.ini)");
    const bool ok = StartLink(c);
    stcoop::link::SecureZero(c.secret.data(), c.secret.size());
    if (!ok) Log("[link] visit: the held link did not start (see above)");
    return ok;
}

void Park() noexcept {
    if (g_host || !g_running || g_link_held) return;
    AcquireSRWLockExclusive(&g_tx);
    const bool said = g_session.CanSendData();
    if (said) {
        stcoop::link::BodyWriter w(g_body, sizeof(g_body));
        if (w.Add(stcoop::link::MsgType::close, nullptr, 0)) g_session.SendData(g_body, w.size(), NowMs());
    }
    g_session.Stop();
    InterlockedExchange(&g_state, static_cast<long>(g_session.state()));
    ReleaseSRWLockExclusive(&g_tx);
    Log("[link] visit over: the link parks (%s): no HELLO or keepalive from this game any more", said ? "CLOSE sent" : "no session to close");
}

bool VisitBegin(const char (&secret)[stcoop::link::kSecretChars], std::uint64_t visitor) noexcept {
    if (!g_host || !g_running || g_failed || g_star) return false;
    stcoop::link::HmacKey psk{};
    stcoop::link::DerivePsk(secret, psk);
    const std::uint64_t now = NowMs();
    AcquireSRWLockExclusive(&g_tx);
    const bool friend_here = g_session.state() == stcoop::link::LinkState::connected || g_session.pinned();
    bool stale = false;
    if (!friend_here) {
        stale = g_session.EndCurrent(now);  // a lost friend session of earlier: gone (its reconnect is refused during the visit anyway)
        g_session.Rekey(psk);
        g_session.Unpin(true);
        g_visit_host = true;
        g_visit_expect = visitor;
    }
    InterlockedExchange(&g_state, static_cast<long>(g_session.state()));
    ReleaseSRWLockExclusive(&g_tx);
    stcoop::link::SecureZero(&psk, sizeof(psk));
    if (friend_here) {
        Log("[link] visit: refused: a friend is linked or pinned (a visit never replaces a friend)");
        return false;
    }
    Log("[link] visit: the per-visit code is in: the friends' code is refused until the visit ends; the visitor is pinned when it connects%s",
        stale ? " (an old lost session was dropped)" : "");
    return true;
}

bool VisitEnd() noexcept {
    if (!g_host || !g_running || !g_visit_host) return false;
    stcoop::link::HmacKey psk{};
    if (g_secret_valid) stcoop::link::DerivePsk(g_secret, psk);
    AcquireSRWLockExclusive(&g_tx);
    const bool cut = g_session.EndCurrent(NowMs());
    g_session.Unpin(g_pin_default);
    g_session.Rekey(psk);
    g_visit_host = false;
    g_visit_expect = 0;
    InterlockedExchange(&g_state, static_cast<long>(g_session.state()));
    ReleaseSRWLockExclusive(&g_tx);
    stcoop::link::SecureZero(&psk, sizeof(psk));
    Log("[link] visit over: the visitor's session %s; unpinned; the friends' code works again (pin_guest as before: %s)", cut ? "cut" : "was gone already",
        g_pin_default ? "on" : "off");
    return true;
}

bool VisitActive() noexcept { return g_visit_host; }

bool SendVisit(const void* bytes, std::size_t size) noexcept {
    if (!bytes || size < 4 || size > kVisitMax || std::memcmp(bytes, "VIS1", 4) != 0) return false;
    return SendCombat(bytes, size);
}

bool PopVisit(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_vis_lock);
    while (g_vis_count && out && g_vis_q[g_vis_head].size > cap) {  // never left to block the queue
        g_vis_head = (g_vis_head + 1) % kVisQueue;
        --g_vis_count;
    }
    if (g_vis_count && out) {
        const RxVis& s = g_vis_q[g_vis_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_vis_head = (g_vis_head + 1) % kVisQueue;
        --g_vis_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_vis_lock);
    return ok;
}

void VisitCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(g_rx_vis);
    if (dropped) *dropped = static_cast<std::uint64_t>(g_rx_vis_dropped);
}

namespace {
// g_tx held. Adds our STN1 frame to a pose datagram when the schedule says so: the first 10
// datagrams of a session, every 30th after that (~1 s at send_hz=30), and the next one after
// the name changed. True when it was added (counted once the datagram is sent).
bool AddNameFrame(lk::BodyWriter& w) noexcept {
    if (!g_name_send) return false;
    const std::uint32_t n = g_name_sends;
    if (!(n < 10 || n % 30 == 0 || g_name_version != g_name_sent_version)) return false;
    wire::NameFrame f;
    f.flags = g_host ? wire::kNameFromHost : 0;
    f.len = g_local_name_len;
    std::memcpy(f.name, g_local_name, sizeof(f.name));
    std::uint8_t buf[wire::kMaxNameFrameSize];
    const std::size_t size = wire::EncodeName(f, buf, sizeof(buf));
    if (!size || !w.Add(lk::MsgType::frame, buf, size)) return false;  // no room: the next datagram tries again
    g_name_sent_version = g_name_version;
    return true;
}
}  // namespace

bool SendNameAlone() noexcept {
    bool sent = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_name_send && g_local_name_len && (g_session.CanSendData() || StarAnyLocked())) {
        wire::NameFrame f;
        f.flags = g_host ? wire::kNameFromHost : 0;
        f.len = g_local_name_len;
        std::memcpy(f.name, g_local_name, sizeof(f.name));
        std::uint8_t buf[wire::kMaxNameFrameSize];
        const std::size_t size = wire::EncodeName(f, buf, sizeof(buf));
        lk::BodyWriter w(g_body, sizeof(g_body));
        if (size && w.Add(lk::MsgType::frame, buf, size)) {
            sent = g_session.SendData(g_body, w.size(), NowMs());
            if (g_star) sent = StarSendLocked(g_body, w.size(), NowMs()) || sent;
            if (sent) InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(w.size()));
        }
    }
    ReleaseSRWLockExclusive(&g_tx);
    return sent;
}

void SetLocalName(const char* utf8, bool send) noexcept {
    char clean[wire::kMaxNameBytes + 1];
    const std::size_t len = wire::SanitizeName(utf8 ? utf8 : "", utf8 ? std::strlen(utf8) : 0, clean, sizeof(clean));
    AcquireSRWLockExclusive(&g_tx);
    if (send != g_name_send || len != g_local_name_len || std::memcmp(clean, g_local_name, len) != 0) {
        std::memcpy(g_local_name, clean, len + 1);
        g_local_name_len = static_cast<std::uint8_t>(len);
        g_name_send = send;
        ++g_name_version;
    }
    ReleaseSRWLockExclusive(&g_tx);
}

bool PeerName(char* out, std::size_t cap, std::uint32_t* generation, bool* from_host) noexcept {
    if (!out || !cap) return false;
    out[0] = 0;
    bool ok = false;
    AcquireSRWLockShared(&g_rx);
    if (g_have_peer_name) {
        std::snprintf(out, cap, "%s", g_peer_name.name);
        if (generation) *generation = g_peer_name_generation;
        if (from_host) *from_host = (g_peer_name.flags & wire::kNameFromHost) != 0;
        ok = true;
    }
    ReleaseSRWLockShared(&g_rx);
    if (ok) {  // friendly visits (review): the filtered name, or the plain word, in place of the raw one
        AcquireSRWLockShared(&g_shown_lock);
        if (g_shown_on) std::snprintf(out, cap, "%s", g_shown_name);
        ReleaseSRWLockShared(&g_shown_lock);
    }
    return ok;
}

bool PeerNameRaw(char* out, std::size_t cap, std::uint32_t* generation) noexcept {
    if (!out || !cap) return false;
    out[0] = 0;
    bool ok = false;
    AcquireSRWLockShared(&g_rx);
    if (g_have_peer_name) {
        std::snprintf(out, cap, "%s", g_peer_name.name);
        if (generation) *generation = g_peer_name_generation;
        ok = true;
    }
    ReleaseSRWLockShared(&g_rx);
    return ok;
}

void SetShownName(bool on, const char* shown) noexcept {
    AcquireSRWLockExclusive(&g_shown_lock);
    g_shown_on = on;
    std::snprintf(g_shown_name, sizeof(g_shown_name), "%s", on && shown ? shown : "");
    ReleaseSRWLockExclusive(&g_shown_lock);
}

bool PeerName(unsigned slot, char* out, std::size_t cap, std::uint32_t* generation) noexcept {
    if (!out || !cap) return false;
    if (slot == 0) return PeerName(out, cap, generation, nullptr);
    out[0] = 0;
    bool ok = false;
    if (g_host) {
        if (!g_star || slot >= g_set.guests()) return false;
        AcquireSRWLockShared(&g_tx);
        if (g_star_peers[slot].have_name) {
            std::snprintf(out, cap, "%s", g_star_peers[slot].name.name);
            if (generation) *generation = g_star_peers[slot].generation;
            ok = true;
        }
        ReleaseSRWLockShared(&g_tx);
        return ok;
    }
    if (slot > lk::kMaxGuests) return false;
    AcquireSRWLockShared(&g_relay_lock);
    if (g_have_relay_name[slot]) {
        std::snprintf(out, cap, "%s", g_relay_name[slot].name);
        if (generation) *generation = g_relay_name_generation[slot];
        ok = true;
    }
    ReleaseSRWLockShared(&g_relay_lock);
    return ok;
}

unsigned Players() noexcept { return g_players; }

namespace {
// g_tx held, a datagram sent: the STA1 frame that did not fit into it goes in one of its own.
void SendSoundAlone(const std::uint8_t* abuf, std::size_t an) noexcept {
    lk::BodyWriter w(g_body, sizeof(g_body));
    if (an && w.Add(lk::MsgType::frame, abuf, an) &&
        (g_session.SendData(g_body, w.size(), NowMs()) | (g_star && StarSendLocked(g_body, w.size(), NowMs())))) {
        InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(w.size()));
        InterlockedIncrement64(&g_tx_sound);
        InterlockedIncrement64(&g_tx_sound_alone);
    }
}
}  // namespace

bool SendPose(const wire::Pose& pose, const wire::SoundFrame* sound) noexcept {
    std::uint8_t frame[wire::kPoseFrameSize];
    const std::size_t n = wire::EncodePose(pose, frame);
    std::uint8_t abuf[wire::kMaxSoundFrameSize];
    const std::size_t an = sound ? wire::EncodeSound(*sound, abuf, sizeof(abuf)) : 0;
    bool sent = false, with_name = false, with_sound = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData() || StarAnyLocked()) {  // StarAnyLocked: more than two players only
        lk::BodyWriter w(g_body, sizeof(g_body));
        if (w.Add(lk::MsgType::frame, frame, n)) {
            with_sound = an && w.Add(lk::MsgType::frame, abuf, an);
            with_name = AddNameFrame(w);
            sent = g_session.SendData(g_body, w.size(), NowMs());
            if (g_star) sent = StarSendLocked(g_body, w.size(), NowMs()) || sent;
        }
        if (sent) {
            InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(w.size()));
            ++g_name_sends;
            if (an && !with_sound) SendSoundAlone(abuf, an);
        }
    }
    ReleaseSRWLockExclusive(&g_tx);
    if (sent) InterlockedIncrement64(&g_tx_frames);
    if (sent && with_name) InterlockedIncrement64(&g_tx_names);
    if (sent && with_sound) InterlockedIncrement64(&g_tx_sound);
    return sent;
}

bool SendPoseAndJoints(const wire::Pose& pose, const wire::JointFrame& joints, const wire::SoundFrame* sound) noexcept {
    std::uint8_t frame[wire::kPoseFrameSize];
    const std::size_t n = wire::EncodePose(pose, frame);
    std::uint8_t jbuf[wire::kMaxJointFrameSize];
    const std::size_t jn = wire::EncodeJoints(joints, jbuf, sizeof(jbuf));
    std::uint8_t abuf[wire::kMaxSoundFrameSize];
    const std::size_t an = sound ? wire::EncodeSound(*sound, abuf, sizeof(abuf)) : 0;
    bool sent = false, with_joints = false, with_name = false, with_sound = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData() || StarAnyLocked()) {  // StarAnyLocked: more than two players only
        lk::BodyWriter w(g_body, sizeof(g_body));
        if (w.Add(lk::MsgType::frame, frame, n)) {
            with_joints = jn && w.Add(lk::MsgType::frame, jbuf, jn);  // no room: the pose alone still goes
            with_sound = an && w.Add(lk::MsgType::frame, abuf, an);   // no room: a datagram of its own below
            with_name = AddNameFrame(w);
            sent = g_session.SendData(g_body, w.size(), NowMs());
            if (g_star) sent = StarSendLocked(g_body, w.size(), NowMs()) || sent;
            if (sent) {
                InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(w.size()));
                ++g_name_sends;
                if (an && !with_sound) SendSoundAlone(abuf, an);
            }
        }
    }
    ReleaseSRWLockExclusive(&g_tx);
    if (sent) InterlockedIncrement64(&g_tx_frames);
    if (sent && with_joints) InterlockedIncrement64(&g_tx_joints);
    if (sent && with_name) InterlockedIncrement64(&g_tx_names);
    if (sent && with_sound) InterlockedIncrement64(&g_tx_sound);
    return sent;
}

bool PopSound(wire::SoundFrame& out, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_aq_count) {
        out = g_aqueue[g_aq_head].f;
        generation = g_aqueue[g_aq_head].generation;
        g_aq_head = (g_aq_head + 1) % kAQueue;
        --g_aq_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    return ok;
}

bool SendGear(const wire::GearFrame& gear) noexcept {
    std::uint8_t buf[wire::kMaxGearWireSize];  // round 40 (M6 G55): room for the cargo condition trailer
    const std::size_t n = wire::EncodeGear(gear, buf, sizeof(buf));
    if (!n) return false;
    bool sent = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData() || StarAnyLocked()) {  // StarAnyLocked: more than two players only
        lk::BodyWriter w(g_body, sizeof(g_body));
        if (w.Add(lk::MsgType::frame, buf, n)) {
            sent = g_session.SendData(g_body, w.size(), NowMs());
            if (g_star) sent = StarSendLocked(g_body, w.size(), NowMs()) || sent;
            if (sent) InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(w.size()));
        }
    }
    ReleaseSRWLockExclusive(&g_tx);
    if (sent) InterlockedIncrement64(&g_tx_gears);
    return sent;
}

bool SendGearRes(const wire::GearRes& res) noexcept {
    std::uint8_t buf[wire::kMaxGearResFrameSize];
    const std::size_t n = wire::EncodeGearRes(res, buf, sizeof(buf));
    if (!n) return false;
    bool sent = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData() || StarAnyLocked()) {  // StarAnyLocked: more than two players only
        lk::BodyWriter w(g_body, sizeof(g_body));
        if (w.Add(lk::MsgType::frame, buf, n)) {
            sent = g_session.SendData(g_body, w.size(), NowMs());
            if (g_star) sent = StarSendLocked(g_body, w.size(), NowMs()) || sent;
            if (sent) InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(w.size()));
        }
    }
    ReleaseSRWLockExclusive(&g_tx);
    return sent;
}

namespace {
bool SendFrameBytes(const std::uint8_t* buf, std::size_t n) noexcept {
    if (!n) return false;
    bool sent = false;
    // More than two players: a presence frame (look, gear pose, ride) also goes to the further guests, and of the others those
    // players_rules.hpp Broadcast lists; the rest stays between the host and his first guest.
    const bool star = g_star && (wire::IsPresenceFrame(buf, n) || players::Broadcast(players::kChFrame, buf, n, g_star_open));
    std::uint8_t later[players::kMaskedMax];
    const bool masked = star && n <= sizeof(later) && (std::memcpy(later, buf, n), players::MaskForLater(later, n, g_star_open));
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData() || (star && StarAnyLocked())) {
        lk::BodyWriter w(g_body, sizeof(g_body));
        if (w.Add(lk::MsgType::frame, buf, n)) {
            sent = g_session.SendData(g_body, w.size(), NowMs());
            std::size_t size = w.size();
            if (masked) {
                lk::BodyWriter lw(g_body, sizeof(g_body));
                size = lw.Add(lk::MsgType::frame, later, n) ? lw.size() : 0;
            }
            if (star && size) sent = StarSendLocked(g_body, size, NowMs()) || sent;
            if (sent) InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(w.size()));
        }
    }
    ReleaseSRWLockExclusive(&g_tx);
    return sent;
}
}  // namespace

bool SendGearLook(const wire::GearLook& look) noexcept {
    std::uint8_t buf[wire::kMaxGearLookFrameSize];
    return SendFrameBytes(buf, wire::EncodeGearLook(look, buf, sizeof(buf)));
}

bool SendGearPose(const wire::GearPose& pose) noexcept {
    std::uint8_t buf[wire::kMaxGearPoseFrameSize];
    return SendFrameBytes(buf, wire::EncodeGearPose(pose, buf, sizeof(buf)));
}

bool SendVehicle(const wire::VehicleFrame& f) noexcept {
    std::uint8_t buf[wire::kMaxVehicleFrameSize];
    const bool sent = SendFrameBytes(buf, wire::EncodeVehicle(f, buf, sizeof(buf)));
    if (sent) InterlockedIncrement64(&g_tx_vehicle);
    return sent;
}

bool PopVehicle(wire::VehicleFrame& out, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_mq_count) {
        out = g_mqueue[g_mq_head].f;
        generation = g_mqueue[g_mq_head].generation;
        g_mq_head = (g_mq_head + 1) % kMQueue;
        --g_mq_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    return ok;
}

bool SendDrive(const std::uint8_t* bytes, std::size_t size) noexcept {
    if (!LooksLikeDriveFrame(bytes, size)) return false;
    const bool sent = SendFrameBytes(bytes, size);
    if (sent) InterlockedIncrement64(&g_tx_drive);
    return sent;
}

bool PopDrive(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_dq_count && out && g_dqueue[g_dq_head].size <= cap) {
        const RxD& d = g_dqueue[g_dq_head];
        std::memcpy(out, d.bytes, d.size);
        size = d.size;
        generation = d.generation;
        g_dq_head = (g_dq_head + 1) % kDQueue;
        --g_dq_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    g_rx_slot = 0;
    return ok || StarPop(0, star::Magic('S', 'T', 'D', '1'), out, cap, size, generation);
}

bool SendFun(const std::uint8_t* bytes, std::size_t size) noexcept { return LooksLikeFunFrame(bytes, size) && SendFrameBytes(bytes, size); }

bool PopFun(std::uint8_t* out, std::size_t cap, std::size_t* size, unsigned* p, std::uint32_t* generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_fun_lock);
    if (g_fun_count && out && cap >= kFunMax) {
        const RxFun& f = g_fun_q[g_fun_head];
        std::memcpy(out, f.bytes, f.size);
        if (size) *size = f.size;
        if (p) *p = f.p;
        if (generation) *generation = f.generation;
        g_fun_head = (g_fun_head + 1) % kFunQueue;
        --g_fun_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_fun_lock);
    return ok;
}

void DriveCounts(std::uint64_t* sent, std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (sent) *sent = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_tx_drive, 0, 0));
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_drive, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_drive_dropped, 0, 0));
}

void VehicleCounts(std::uint64_t* sent, std::uint64_t* received) noexcept {
    if (sent) *sent = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_tx_vehicle, 0, 0));
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_vehicle, 0, 0));
}

bool PopGearLook(wire::GearLook& out, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_vq_count) {
        out = g_vqueue[g_vq_head].l;
        generation = g_vqueue[g_vq_head].generation;
        g_vq_head = (g_vq_head + 1) % kVQueue;
        --g_vq_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    return ok;
}

bool PopGearPose(wire::GearPose& out, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_kq_count) {
        out = g_kqueue[g_kq_head].p;
        generation = g_kqueue[g_kq_head].generation;
        g_kq_head = (g_kq_head + 1) % kKQueue;
        --g_kq_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    return ok;
}

bool SendSpeech(const wire::Speech& s) noexcept {
    std::uint8_t buf[wire::kMaxSpeechFrameSize];
    const std::size_t n = wire::EncodeSpeech(s, buf, sizeof(buf));
    if (!n) return false;
    bool queued = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData())
        queued = g_rel_tx[wire::kSpeechChannel].Queue(buf, n, lk::ReliableMode::append) == lk::ReliableResult::queued;
    ReleaseSRWLockExclusive(&g_tx);
    if (queued) {
        InterlockedIncrement64(&g_tx_speech);
        InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(n));
    }
    return queued;  // the transport thread puts it on the wire within one idle tick (20 ms)
}

bool SendSave(const void* bytes, std::size_t size) noexcept {
    if (!bytes || size == 0 || size > lk::kMaxReliableMessage) return false;
    bool queued = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData()) {
        if (g_seal_wanted) {
            // Round 48 (M14 G24): UDP: sealed (AES-256-GCM, a fresh counter each time); never sent in the clear. Only with
            // window room, so a full window does not use up counters for nothing (a used counter is never used again anyway).
            if (g_rel_tx[lk::kSaveChannel].queued() < lk::kReliableWindow) {
                const std::size_t n = g_seal.Seal(static_cast<const std::uint8_t*>(bytes), size, g_seal_buf, sizeof(g_seal_buf));
                if (n) {
                    queued = g_rel_tx[lk::kSaveChannel].Queue(g_seal_buf, n, lk::ReliableMode::append) == lk::ReliableResult::queued;
                    if (queued && !g_seal_tx_logged) {
                        g_seal_tx_logged = true;
                        LogLater("[link] channel 4: first sealed message sent in session %u (%zu B -> %zu B, AES-256-GCM)", g_seal_session, size, n);
                    }
                } else if (InterlockedIncrement64(&g_seal_refused) == 1) {
                    LogLater("[link] channel 4: a message (%zu B) could not be sealed (%s): not sent in the clear", size,
                             g_seal.active() ? "too large for the seal" : "no seal this session");
                }
            }
        } else {
            queued = g_rel_tx[lk::kSaveChannel].Queue(bytes, size, lk::ReliableMode::append) == lk::ReliableResult::queued;
        }
    }
    ReleaseSRWLockExclusive(&g_tx);
    if (queued) InterlockedIncrement64(&g_tx_save);
    return queued;
}

bool SendSaveTo(unsigned slot, const void* bytes, std::size_t size) noexcept {
    if (slot == 0) return SendSave(bytes, size);
    if (!g_star || slot >= lk::kMaxGuests || !bytes || size == 0 || size > lk::kMaxReliableMessage) return false;
    bool queued = false;
    AcquireSRWLockExclusive(&g_tx);
    if (slot < g_set.guests() && g_set.slot(slot).CanSendData()) {
        lk::ReliableSender& tx = g_star_peers[slot].rel_tx[lk::kSaveChannel];
        StarSave& ss = g_star_save[slot];
        if (g_seal_wanted) {
            if (tx.queued() < lk::kReliableWindow) {
                const std::size_t n = ss.seal.Seal(static_cast<const std::uint8_t*>(bytes), size, g_seal_buf, sizeof(g_seal_buf));
                if (n) {
                    queued = tx.Queue(g_seal_buf, n, lk::ReliableMode::append) == lk::ReliableResult::queued;
                    if (queued && !ss.tx_logged) {
                        ss.tx_logged = true;
                        LogLater("[link] guest %u: channel 4: first sealed message sent in session %u", slot + 1, ss.seal_session);
                    }
                }
            }
        } else {
            queued = tx.Queue(bytes, size, lk::ReliableMode::append) == lk::ReliableResult::queued;
        }
        if (queued) ++ss.sent;
    }
    ReleaseSRWLockExclusive(&g_tx);
    return queued;
}

unsigned SaveQueuedTo(unsigned slot) noexcept {
    if (slot == 0) return SaveQueued();
    if (!g_star || slot >= lk::kMaxGuests) return lk::kReliableWindow;
    AcquireSRWLockExclusive(&g_tx);
    const unsigned n = g_star_peers[slot].rel_tx[lk::kSaveChannel].queued();
    ReleaseSRWLockExclusive(&g_tx);
    return n;
}

bool PopSaveFrom(unsigned slot, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    if (slot == 0) return PopSave(out, cap, size, generation);
    if (!g_star || slot >= lk::kMaxGuests || !out) return false;
    bool ok = false;
    AcquireSRWLockExclusive(&g_tx);
    StarSave& ss = g_star_save[slot];
    if (ss.count && ss.q[ss.head].size <= cap) {
        const RxSave& m = ss.q[ss.head];
        std::memcpy(out, m.bytes, m.size);
        size = m.size;
        generation = m.generation;
        ss.head = (ss.head + 1) % 16;
        --ss.count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_tx);
    return ok;
}

bool GuestSlotConnected(unsigned slot, std::uint32_t* generation) noexcept {
    if (slot == 0) {
        if (generation) *generation = Generation();
        return InterlockedCompareExchange(&g_state, 0, 0) == static_cast<long>(lk::LinkState::connected);
    }
    if (!g_star || slot >= lk::kMaxGuests) return false;
    AcquireSRWLockShared(&g_tx);
    const bool ok = slot < g_set.guests() && g_set.slot(slot).state() == lk::LinkState::connected;
    if (generation) *generation = g_star_peers[slot].generation;
    ReleaseSRWLockShared(&g_tx);
    return ok;
}

bool PopExtraPose(unsigned p, wire::Pose& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept {
    if (p >= lk::kMaxPlayers) return false;
    bool ok = false;
    AcquireSRWLockExclusive(&g_relay_lock);
    ExtraRx& x = g_extra[p];
    if (x.count) {
        out = x.q[x.head].pose;
        receive_ms = x.q[x.head].ms;
        generation = x.q[x.head].generation;
        x.head = (x.head + 1) % 32;
        --x.count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_relay_lock);
    return ok;
}

bool PopExtraJoints(unsigned p, wire::JointFrame& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept {
    if (p >= lk::kMaxPlayers) return false;
    bool ok = false;
    AcquireSRWLockExclusive(&g_relay_lock);
    ExtraRx& x = g_extra[p];
    if (x.jcount) {
        out = x.jq[x.jhead].f;
        receive_ms = x.jq[x.jhead].ms;
        generation = x.jq[x.jhead].generation;
        x.jhead = (x.jhead + 1) % 4;
        --x.jcount;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_relay_lock);
    return ok;
}

bool PopExtraRaw(unsigned p, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    if (p >= lk::kMaxPlayers || !out) return false;
    bool ok = false;
    AcquireSRWLockExclusive(&g_relay_lock);
    ExtraRawQ& r = g_extra_raw[p];
    while (r.count && !ok) {
        const ExtraRawQ::Raw& m = r.q[r.head];
        if (m.size <= cap) {  // one larger than the caller's buffer is dropped, never left to block the queue
            std::memcpy(out, m.bytes, m.size);
            size = m.size;
            generation = m.generation;
            ok = true;
        }
        r.head = (r.head + 1) % 12;
        --r.count;
    }
    ReleaseSRWLockExclusive(&g_relay_lock);
    return ok;
}

unsigned FirstExtra() noexcept {
    constexpr std::uint64_t kHereMs = 10000;
    const std::uint64_t now = NowMs();
    AcquireSRWLockExclusive(&g_relay_lock);
    const auto here = [&](unsigned p) { return g_extra[p].last_ms && now < g_extra[p].last_ms + kHereMs; };
    if (!g_extra_first || !here(g_extra_first))  // kept while her frames come, and afterwards until another player's do
        for (unsigned p = 1; p < lk::kMaxPlayers; ++p)
            if (here(p)) {
                g_extra_first = p;
                break;
            }
    const unsigned p = g_extra_first;
    ReleaseSRWLockExclusive(&g_relay_lock);
    return p;
}

ExtraInfo GetExtraInfo(unsigned p) noexcept {
    ExtraInfo e;
    if (!p || p >= lk::kMaxPlayers) return e;
    bool restarted = false;
    unsigned restarts = 0;
    std::uint32_t r_seq = 0, r_last = 0;
    AcquireSRWLockExclusive(&g_relay_lock);
    ExtraRx& x = g_extra[p];
    e.origin = x.epoch ? static_cast<int>(p) : -1;
    e.epoch = x.epoch;
    e.last_ms = x.last_ms;
    e.poses = x.poses;
    e.joints = x.joints;
    e.joint_period_ms = x.joint_period;
    if (x.restart_note) {
        restarted = true;
        restarts = x.restarts;
        r_seq = x.restart_seq;
        r_last = x.restart_last;
        x.restart_note = false;
    }
    ReleaseSRWLockExclusive(&g_relay_lock);
    if (restarted)
        Log("[players] second partner (origin %d): seq %u after %u: the player behind it started over (a new game, or another player "
            "in the slot): its frames and name start over (restart #%u)", e.origin, r_seq, r_last, restarts);
    if (e.origin >= 0) e.have_name = PeerName(g_host ? p - 1 : p, e.name, sizeof(e.name));
    e.scene_sent = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_star_scene_sent, 0, 0));
    if (g_star && p >= 2) {
        AcquireSRWLockShared(&g_tx);
        e.save_sent = g_star_save[p - 1].sent;
        e.save_received = g_star_save[p - 1].received;
        ReleaseSRWLockShared(&g_tx);
    }
    return e;
}

unsigned SaveQueued() noexcept {
    AcquireSRWLockExclusive(&g_tx);
    const unsigned n = g_rel_tx[lk::kSaveChannel].queued();
    ReleaseSRWLockExclusive(&g_tx);
    return n;
}

void SetSaveSink(SaveSink sink, void* ctx) noexcept {
    AcquireSRWLockExclusive(&g_save_lock);
    g_save_sink = sink;
    g_save_ctx = ctx;
    ReleaseSRWLockExclusive(&g_save_lock);
}

bool PopSave(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_save_lock);
    if (g_save_count && out && g_save_q[g_save_head].size <= cap) {
        const RxSave& s = g_save_q[g_save_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_save_head = (g_save_head + 1) % kSaveQueue;
        --g_save_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_save_lock);
    return ok;
}

bool SendVehicleEvent(const void* bytes, std::size_t size) noexcept {
    if (!bytes || size == 0 || size > lk::kMaxReliableMessage) return false;
    bool queued = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData())
        queued = g_rel_tx[kVehicleEventChannel].Queue(bytes, size, lk::ReliableMode::append) == lk::ReliableResult::queued;
    ReleaseSRWLockExclusive(&g_tx);
    if (queued) {
        InterlockedIncrement64(&g_tx_veh_events);
        InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(size));
    }
    return queued;
}

unsigned VehicleEventsQueued() noexcept {
    AcquireSRWLockExclusive(&g_tx);
    const unsigned n = g_rel_tx[kVehicleEventChannel].queued();
    ReleaseSRWLockExclusive(&g_tx);
    return n;
}

bool PopVehicleEvent(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_veh_lock);
    if (g_veh_count && out && g_veh_q[g_veh_head].size <= cap) {
        const RxSave& s = g_veh_q[g_veh_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_veh_head = (g_veh_head + 1) % kVehQueue;
        --g_veh_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_veh_lock);
    g_rx_slot = 0;
    return ok || StarPop(kVehicleEventChannel, 0, out, cap, size, generation);
}

void VehicleEventCounts(std::uint64_t* sent, std::uint64_t* received) noexcept {
    if (sent) *sent = static_cast<std::uint64_t>(g_tx_veh_events);
    if (received) *received = static_cast<std::uint64_t>(g_rx_veh_events);
}

bool SendWorldEvent(const void* bytes, std::size_t size) noexcept {
    if (!bytes || size == 0 || size > lk::kMaxReliableMessage) return false;
    bool queued = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData())
        queued = g_rel_tx[kWorldEventChannel].Queue(bytes, size, lk::ReliableMode::append) == lk::ReliableResult::queued;
    ReleaseSRWLockExclusive(&g_tx);
    if (queued) {
        InterlockedIncrement64(&g_tx_world_events);
        InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(size));
    }
    return queued;
}

unsigned WorldEventsQueued() noexcept {
    AcquireSRWLockExclusive(&g_tx);
    const unsigned n = g_rel_tx[kWorldEventChannel].queued();
    ReleaseSRWLockExclusive(&g_tx);
    return n;
}

bool PopWorldEvent(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_world_lock);
    if (g_world_count && out && g_world_q[g_world_head].size <= cap) {
        const RxSave& s = g_world_q[g_world_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_world_head = (g_world_head + 1) % kWorldQueue;
        --g_world_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_world_lock);
    g_rx_slot = 0;
    return ok || StarPop(kWorldEventChannel, 0, out, cap, size, generation);
}

void WorldEventCounts(std::uint64_t* sent, std::uint64_t* received) noexcept {
    if (sent) *sent = static_cast<std::uint64_t>(g_tx_world_events);
    if (received) *received = static_cast<std::uint64_t>(g_rx_world_events);
}

bool SendCombat(const void* bytes, std::size_t size) noexcept {
    if (!bytes || size == 0 || size > lk::kMaxReliableMessage) return false;
    bool queued = false, later = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData())
        queued = g_rel_tx[lk::kCombatChannel].Queue(bytes, size, lk::ReliableMode::append) == lk::ReliableResult::queued;
    if (g_star) {
        // More than two players: what concerns every guest (players_rules.hpp Broadcast: his story, section and cutscene follow, ...)
        // goes to the further ones too. Not while the first guest is there and her window is full: the caller keeps the message
        // and calls again on the next tick, and every such call would have been one more copy for the others.
        const auto* d = static_cast<const std::uint8_t*>(bytes);
        const bool first_up = g_session.CanSendData();
        if ((queued || !first_up) && players::Broadcast(lk::kCombatChannel, d, size, g_star_open)) later = StarBroadcastLocked(lk::kCombatChannel, d, size) && !first_up;
        if (later) g_star0_missed = true;
    }
    ReleaseSRWLockExclusive(&g_tx);
    if (queued) {
        InterlockedIncrement64(&g_tx_combat);
        InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(size));
    }
    return queued || later;  // without the first guest: sent when a further one took it
}

unsigned CombatQueued() noexcept {
    AcquireSRWLockExclusive(&g_tx);
    const unsigned n = g_rel_tx[lk::kCombatChannel].queued();
    ReleaseSRWLockExclusive(&g_tx);
    return n;
}

bool PopCombat(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_combat_lock);
    if (g_combat_count && out && g_combat_q[g_combat_head].size <= cap) {
        const RxSave& s = g_combat_q[g_combat_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_combat_head = (g_combat_head + 1) % kCombatQueue;
        --g_combat_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_combat_lock);
    g_rx_slot = 0;
    return ok || StarPop(lk::kCombatChannel, star::Magic('S', 'C', 'B', '1'), out, cap, size, generation);
}

void CombatChannelCounts(std::uint64_t* sent, std::uint64_t* received) noexcept {
    if (sent) *sent = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_tx_combat, 0, 0));
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_combat, 0, 0));
}

bool PopOdradek(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_combat_lock);
    // a head larger than the caller's buffer is dropped (counted), never left to block the queue
    while (g_odra_count && out && g_odra_q[g_odra_head].size > cap) {
        g_odra_head = (g_odra_head + 1) % kOdraQueue;
        --g_odra_count;
        InterlockedIncrement64(&g_odra_dropped);
        InterlockedIncrement64(&g_odra_oversize);
    }
    if (g_odra_count && out) {
        const RxSave& s = g_odra_q[g_odra_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_odra_head = (g_odra_head + 1) % kOdraQueue;
        --g_odra_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_combat_lock);
    return ok;
}

void OdradekCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_odra, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_odra_dropped, 0, 0));
}

std::uint64_t OdradekOversize() noexcept { return static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_odra_oversize, 0, 0)); }

bool PopBtMessage(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_bt_lock);
    // a head larger than the caller's buffer is dropped (counted), never left to block the queue
    while (g_bt_count && out && g_bt_q[g_bt_head].size > cap) {
        g_bt_head = (g_bt_head + 1) % kBtQueue;
        --g_bt_count;
        InterlockedIncrement64(&g_rx_bt_dropped);
    }
    if (g_bt_count && out) {
        const RxBt& b = g_bt_q[g_bt_head];
        std::memcpy(out, b.bytes, b.size);
        size = b.size;
        generation = b.generation;
        g_bt_head = (g_bt_head + 1) % kBtQueue;
        --g_bt_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_bt_lock);
    return ok;
}

void BtMessageCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bt, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bt_dropped, 0, 0));
}

bool PopScene(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_scn_lock);
    while (g_scn_count && out && g_scn_q[g_scn_head].size > cap) {  // never left to block the queue
        g_scn_head = (g_scn_head + 1) % kScnQueue;
        --g_scn_count;
        InterlockedIncrement64(&g_rx_scn_dropped);
    }
    if (g_scn_count && out) {
        const RxScn& s = g_scn_q[g_scn_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_scn_head = (g_scn_head + 1) % kScnQueue;
        --g_scn_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_scn_lock);
    g_rx_slot = 0;
    return ok || StarPop(lk::kCombatChannel, star::Magic('S', 'C', 'N', '1'), out, cap, size, generation);
}

void SceneCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_scn, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_scn_dropped, 0, 0));
}

bool PopBoss(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_bst_lock);
    while (g_bst_count && out && g_bst_q[g_bst_head].size > cap) {  // never left to block the queue
        g_bst_head = (g_bst_head + 1) % kBstQueue;
        --g_bst_count;
        InterlockedIncrement64(&g_rx_bst_dropped);
    }
    if (g_bst_count && out) {
        const RxBst& s = g_bst_q[g_bst_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_bst_head = (g_bst_head + 1) % kBstQueue;
        --g_bst_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_bst_lock);
    return ok;
}

void BossCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bst, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bst_dropped, 0, 0));
}

bool PopBossHit(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_bst_lock);
    while (g_bht_count && out && g_bht_q[g_bht_head].size > cap) {  // never left to block the queue
        g_bht_head = (g_bht_head + 1) % kBhtQueue;
        --g_bht_count;
        InterlockedIncrement64(&g_rx_bht_dropped);
    }
    if (g_bht_count && out) {
        const RxBst& s = g_bht_q[g_bht_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_bht_head = (g_bht_head + 1) % kBhtQueue;
        --g_bht_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_bst_lock);
    return ok;
}

void BossHitCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bht, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bht_dropped, 0, 0));
}

bool PopOrders(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_ord_lock);
    while (g_ord_count && out && g_ord_q[g_ord_head].size > cap) {  // never left to block the queue
        g_ord_head = (g_ord_head + 1) % kOrdQueue;
        --g_ord_count;
        InterlockedIncrement64(&g_rx_ord_dropped);
    }
    if (g_ord_count && out) {
        const RxOrd& s = g_ord_q[g_ord_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_ord_head = (g_ord_head + 1) % kOrdQueue;
        --g_ord_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_ord_lock);
    return ok;
}

void OrdersCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_ord, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_ord_dropped, 0, 0));
}

bool PopSub(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_sub_lock);
    while (g_sub_count && out && g_sub_q[g_sub_head].size > cap) {  // never left to block the queue
        g_sub_head = (g_sub_head + 1) % kSubQueue;
        --g_sub_count;
        InterlockedIncrement64(&g_rx_sub_dropped);
    }
    if (g_sub_count && out) {
        const RxSub& s = g_sub_q[g_sub_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_sub_head = (g_sub_head + 1) % kSubQueue;
        --g_sub_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_sub_lock);
    return ok;
}

bool PopPing(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_png_lock);
    while (g_png_count && out && g_png_q[g_png_head].size > cap) {  // never left to block the queue
        g_png_head = (g_png_head + 1) % kPngQueue;
        --g_png_count;
        InterlockedIncrement64(&g_rx_png_dropped);
    }
    if (g_png_count && out) {
        const RxPng& s = g_png_q[g_png_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_png_head = (g_png_head + 1) % kPngQueue;
        --g_png_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_png_lock);
    return ok;
}

void PingCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_png, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_png_dropped, 0, 0));
}

bool PopHey(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_hey_lock);
    while (g_hey_count && out && g_hey_q[g_hey_head].size > cap) {  // never left to block the queue
        g_hey_head = (g_hey_head + 1) % kHeyQueue;
        --g_hey_count;
        InterlockedIncrement64(&g_rx_hey_dropped);
    }
    if (g_hey_count && out) {
        const RxHey& s = g_hey_q[g_hey_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_hey_head = (g_hey_head + 1) % kHeyQueue;
        --g_hey_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_hey_lock);
    return ok;
}

void HeyCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_hey, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_hey_dropped, 0, 0));
}

bool PopThrow(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_thr_lock);
    while (g_thr_count && out && g_thr_q[g_thr_head].size > cap) {  // never left to block the queue
        g_thr_head = (g_thr_head + 1) % kThrQueue;
        --g_thr_count;
        InterlockedIncrement64(&g_rx_thr_dropped);
    }
    if (g_thr_count && out) {
        const RxThr& s = g_thr_q[g_thr_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_thr_head = (g_thr_head + 1) % kThrQueue;
        --g_thr_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_thr_lock);
    return ok;
}

void ThrowCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_thr, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_thr_dropped, 0, 0));
}

bool PopWorldCargo(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_bag_lock);
    while (g_bag_count && out && g_bag_q[g_bag_head].size > cap) {  // never left to block the queue
        g_bag_head = (g_bag_head + 1) % kBagQueue;
        --g_bag_count;
        InterlockedIncrement64(&g_rx_bag_dropped);
    }
    if (g_bag_count && out) {
        const RxBag& s = g_bag_q[g_bag_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_bag_head = (g_bag_head + 1) % kBagQueue;
        --g_bag_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_bag_lock);
    return ok;
}

void WorldCargoCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bag, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bag_dropped, 0, 0));
}

bool PopBot(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_bot_lock);
    while (g_bot_count && out && g_bot_q[g_bot_head].size > cap) {  // never left to block the queue
        g_bot_head = (g_bot_head + 1) % kBotQueue;
        --g_bot_count;
        InterlockedIncrement64(&g_rx_bot_dropped);
    }
    if (g_bot_count && out) {
        const RxBot& s = g_bot_q[g_bot_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_bot_head = (g_bot_head + 1) % kBotQueue;
        --g_bot_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_bot_lock);
    return ok;
}

void BotCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bot, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bot_dropped, 0, 0));
}

bool PopLedger(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_ldg_lock);
    while (g_ldg_count && out && g_ldg_q[g_ldg_head].size > cap) {  // never left to block the queue
        g_ldg_head = (g_ldg_head + 1) % kLdgQueue;
        --g_ldg_count;
        InterlockedIncrement64(&g_rx_ldg_dropped);
    }
    if (g_ldg_count && out) {
        const RxLdg& s = g_ldg_q[g_ldg_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_ldg_head = (g_ldg_head + 1) % kLdgQueue;
        --g_ldg_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_ldg_lock);
    g_rx_slot = 0;
    return ok || StarPop(lk::kCombatChannel, star::Magic('L', 'D', 'G', '1'), out, cap, size, generation);
}

void LedgerCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_ldg, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_ldg_dropped, 0, 0));
}

bool PopBb(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_bbs_lock);
    while (g_bbs_count && out && g_bbs_q[g_bbs_head].size > cap) {  // never left to block the queue
        g_bbs_head = (g_bbs_head + 1) % kBbsQueue;
        --g_bbs_count;
        InterlockedIncrement64(&g_rx_bbs_dropped);
    }
    if (g_bbs_count && out) {
        const RxBbs& s = g_bbs_q[g_bbs_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_bbs_head = (g_bbs_head + 1) % kBbsQueue;
        --g_bbs_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_bbs_lock);
    return ok;
}

void BbCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bbs, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_bbs_dropped, 0, 0));
}

void SubCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept {
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_sub, 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_sub_dropped, 0, 0));
}

bool SendCombatFrame(const std::uint8_t* bytes, std::size_t size) noexcept {
    const int k = CombatKindOf(bytes, size);
    if (k < 0) return false;
    const bool sent = SendFrameBytes(bytes, size);
    if (sent) InterlockedIncrement64(&g_tx_cframes[k]);
    return sent;
}

bool PopCombatFrame(CombatFrame kind, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    const unsigned k = static_cast<unsigned>(kind);
    if (k >= kCKinds) return false;
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_cq_count[k] && out && g_cqueue[k][g_cq_head[k]].size <= cap) {
        const RxC& c = g_cqueue[k][g_cq_head[k]];
        std::memcpy(out, c.bytes, c.size);
        size = c.size;
        generation = c.generation;
        g_cq_head[k] = (g_cq_head[k] + 1) % kCQueueCap[k];
        --g_cq_count[k];
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    g_rx_slot = 0;
    return ok || (kind == CombatFrame::beacon && StarPop(0, star::Magic('S', 'E', 'H', '1'), out, cap, size, generation));
}

void CombatCounts(CombatFrame kind, std::uint64_t* sent, std::uint64_t* received, std::uint64_t* dropped) noexcept {
    const unsigned k = static_cast<unsigned>(kind);
    if (k >= kCKinds) return;
    if (sent) *sent = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_tx_cframes[k], 0, 0));
    if (received) *received = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_cframes[k], 0, 0));
    if (dropped) *dropped = static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_rx_cdropped[k], 0, 0));
}

void SetSaveBurst(bool title_or_loading) noexcept { InterlockedExchange(&g_save_burst, title_or_loading ? 1 : 0); }

bool SendAsset(const void* bytes, std::size_t size) noexcept {
    if (!bytes || size == 0 || size > lk::kMaxReliableMessage) return false;
    bool queued = false;
    AcquireSRWLockExclusive(&g_tx);
    if (g_session.CanSendData())
        queued = g_rel_tx[lk::kAssetChannel].Queue(bytes, size, lk::ReliableMode::append) == lk::ReliableResult::queued;
    ReleaseSRWLockExclusive(&g_tx);
    if (queued) {
        InterlockedIncrement64(&g_tx_assets);
        InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(size));
    }
    return queued;
}

unsigned AssetsQueued() noexcept {
    AcquireSRWLockExclusive(&g_tx);
    const unsigned n = g_rel_tx[lk::kAssetChannel].queued();
    ReleaseSRWLockExclusive(&g_tx);
    return n;
}

bool SaveBusy() noexcept {
    AcquireSRWLockExclusive(&g_tx);
    const bool busy = !g_rel_tx[lk::kSaveChannel].idle();
    ReleaseSRWLockExclusive(&g_tx);
    return busy;
}

bool PopAsset(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_asset_lock);
    if (g_asset_count && out && g_asset_q[g_asset_head].size <= cap) {
        const RxSave& s = g_asset_q[g_asset_head];
        std::memcpy(out, s.bytes, s.size);
        size = s.size;
        generation = s.generation;
        g_asset_head = (g_asset_head + 1) % kAssetQueue;
        --g_asset_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_asset_lock);
    return ok;
}

void AssetCounts(std::uint64_t* sent, std::uint64_t* received) noexcept {
    if (sent) *sent = static_cast<std::uint64_t>(g_tx_assets);
    if (received) *received = static_cast<std::uint64_t>(g_rx_assets);
}

void TestBlackout(std::uint32_t ms) noexcept {
    InterlockedExchange64(&g_blackout_until, ms ? static_cast<LONG64>(NowMs() + ms) : 0);
    Log("[link] test blackout: %s", ms ? "every received datagram is dropped from now on" : "ended");
}

std::uint64_t TestBlackoutDropped() noexcept { return static_cast<std::uint64_t>(InterlockedCompareExchange64(&g_blackout_dropped, 0, 0)); }

bool PopSpeech(wire::Speech& out, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_sq_count) {
        out = g_squeue[g_sq_head].s;
        generation = g_squeue[g_sq_head].generation;
        g_sq_head = (g_sq_head + 1) % kSQueue;
        --g_sq_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    return ok;
}

std::uint32_t Generation() noexcept {
    AcquireSRWLockExclusive(&g_rx);
    const std::uint32_t g = g_generation;
    ReleaseSRWLockExclusive(&g_rx);
    return g;
}

bool PopGearRes(wire::GearRes& out, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_rq_count) {
        out = g_rqueue[g_rq_head].r;
        generation = g_rqueue[g_rq_head].generation;
        g_rq_head = (g_rq_head + 1) % kRQueue;
        --g_rq_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    return ok;
}

bool PopGear(wire::GearFrame& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_gq_count) {
        out = g_gqueue[g_gq_head].f;
        receive_ms = g_gqueue[g_gq_head].ms;
        generation = g_gqueue[g_gq_head].generation;
        g_gq_head = (g_gq_head + 1) % kGQueue;
        --g_gq_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    return ok;
}

bool PopJoints(wire::JointFrame& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_jq_count) {
        out = g_jqueue[g_jq_head].f;
        receive_ms = g_jqueue[g_jq_head].ms;
        generation = g_jqueue[g_jq_head].generation;
        g_jq_head = (g_jq_head + 1) % kJQueue;
        --g_jq_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    return ok;
}

bool PopPose(wire::Pose& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept {
    bool ok = false;
    AcquireSRWLockExclusive(&g_rx);
    if (g_q_count) {
        out = g_queue[g_q_head].pose;
        receive_ms = g_queue[g_q_head].ms;
        generation = g_queue[g_q_head].generation;
        g_q_head = (g_q_head + 1) % 64;
        --g_q_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_rx);
    return ok;
}

Info GetInfo() noexcept {
    Info i;
    i.transport = g_use_steam ? "steam" : "udp";
    if (!g_running) {
        i.state = "off";
        return i;
    }
    if (g_link_held) {  // friendly visits: a visitor's link before a host is found
        i.state = lk::LinkStateName(lk::LinkState::waiting);
        return i;
    }
    AcquireSRWLockShared(&g_tx);
    const lk::LinkState s = g_session.state();
    i.connected = s == lk::LinkState::connected;
    i.rtt_ms = g_session.rtt().have() ? g_session.rtt().srtt_ms() : 0;
    const lab::Endpoint peer = g_session.peer();
    const bool has_peer = g_session.has_peer();
    ReleaseSRWLockShared(&g_tx);
    i.state = g_failed ? (g_restart_pending ? "retrying" : "error") : lk::LinkStateName(s);  // round 49: retrying (M2 G10)
    if (has_peer) FormatEndpoint(peer, i.peer, sizeof(i.peer));
    if (g_use_steam) {
        const auto r = g_steam.route();
        i.route = r == stcoop::steam_net::Route::relay ? "relay" : r == stcoop::steam_net::Route::direct ? "direct" : "";
    }
    AcquireSRWLockShared(&g_reason_lock);
    std::strncpy(i.reason, g_fail_reason, sizeof(i.reason) - 1);
    ReleaseSRWLockShared(&g_reason_lock);
    i.rx_frames = static_cast<std::uint64_t>(g_rx_frames);
    i.tx_frames = static_cast<std::uint64_t>(g_tx_frames);
    i.rx_joint_frames = static_cast<std::uint64_t>(g_rx_joints);
    i.tx_joint_frames = static_cast<std::uint64_t>(g_tx_joints);
    i.tx_payload_bytes = static_cast<std::uint64_t>(g_tx_payload);
    i.rx_name_frames = static_cast<std::uint64_t>(g_rx_names);
    i.tx_name_frames = static_cast<std::uint64_t>(g_tx_names);
    i.rx_gear_frames = static_cast<std::uint64_t>(g_rx_gears);
    i.tx_gear_frames = static_cast<std::uint64_t>(g_tx_gears);
    i.rx_speech = static_cast<std::uint64_t>(g_rx_speech);
    i.rx_save = static_cast<std::uint64_t>(g_rx_save);
    i.tx_save = static_cast<std::uint64_t>(g_tx_save);
    i.tx_speech = static_cast<std::uint64_t>(g_tx_speech);
    i.rx_sound = static_cast<std::uint64_t>(g_rx_sound);
    i.tx_sound = static_cast<std::uint64_t>(g_tx_sound);
    i.tx_sound_alone = static_cast<std::uint64_t>(g_tx_sound_alone);

    AcquireSRWLockShared(&g_tx);
    for (const auto& t : g_rel_tx) i.rel_retransmits += t.retransmits();
    i.save_sealed = g_seal_wanted && g_seal.active();  // round 48 (M14 G24)
    i.seal_sent = g_seal.sealed();
    i.seal_opened = g_seal.opened();
    i.pinned = g_star ? g_set.AllPinned() : g_session.pinned();
    // More than two players (stage 0): the guest slots of a star host.
    i.players = g_players;
    for (unsigned k = 0; g_star && k < g_set.guests(); ++k) {
        Info::PeerInfo& pi = i.peers[k];
        const lk::Session& ss = g_set.slot(k);
        pi.state = lk::LinkStateName(ss.state());
        pi.connected = ss.state() == lk::LinkState::connected;
        pi.rtt_ms = ss.rtt().have() ? ss.rtt().srtt_ms() : 0;
        pi.session = ss.session_number();
        if (ss.live()) FormatEndpoint(ss.peer(), pi.peer, sizeof(pi.peer));
        if (k > 0 && g_star_peers[k].have_name) std::snprintf(pi.name, sizeof(pi.name), "%s", g_star_peers[k].name.name);
        pi.rx_frames = static_cast<std::uint64_t>(g_star_rx[k]);
        pi.relayed_from = static_cast<std::uint64_t>(g_star_relayed_from[k]);
        pi.relayed_to = static_cast<std::uint64_t>(g_star_relayed_to[k]);
    }
    ReleaseSRWLockShared(&g_tx);
    if (g_star) {
        AcquireSRWLockShared(&g_rx);
        if (g_have_peer_name) std::snprintf(i.peers[0].name, sizeof(i.peers[0].name), "%s", g_peer_name.name);
        ReleaseSRWLockShared(&g_rx);
    }
    for (unsigned o = 0; o < kMaxPlayers; ++o) i.relayed_rx[o] = static_cast<std::uint64_t>(g_relayed_rx[o]);
    AcquireSRWLockShared(&g_relay_lock);
    for (unsigned o = 0; o < kMaxPlayers; ++o)
        if (g_have_relay_name[o]) std::snprintf(i.relayed_name[o], sizeof(i.relayed_name[o]), "%s", g_relay_name[o].name);
    ReleaseSRWLockShared(&g_relay_lock);
    i.seal_failed = static_cast<std::uint64_t>(g_seal_failed);
    // Round 49 (M15 G131; M2 G07 / G10 / G11 / G15)
    AcquireSRWLockShared(&g_stats_lock);
    i.loss_permille = g_loss_permille;
    i.jitter_ms = g_jitter_ms;
    i.retransmits_x10 = g_rates.retransmits_x10;
    i.tx_bps = g_rates.tx_bps;
    i.rx_bps = g_rates.rx_bps;
    for (unsigned ch = 0; ch < netstats::kChannels; ++ch) i.ch_bps[ch] = g_rates.ch_bps[ch];
    std::snprintf(i.reject, sizeof(i.reject), "%s", g_reject);
    ReleaseSRWLockShared(&g_stats_lock);
    const std::uint64_t since = g_connecting_since_ms;
    const std::uint64_t now = NowMs();
    i.connecting_s = since && now > since && !i.connected ? static_cast<std::uint32_t>((now - since) / 1000) : 0;
    i.restarts = static_cast<std::uint32_t>(g_restarts);
    i.paced = static_cast<std::uint64_t>(g_paced);
    if (g_use_steam) {
        const lab::SteamTransportStats st = g_steam.steam_stats();
        i.steam_quick = st.quick_valid;
        i.steam_pending = st.quick_valid ? static_cast<std::int64_t>(st.pending_unreliable) + st.pending_reliable : -1;
        i.steam_send_rate = st.quick_valid ? st.send_rate : -1;
        i.steam_ping_ms = st.quick_valid ? st.ping_ms : -1;
        i.steam_quality = st.quick_valid ? st.quality_local : -1;
        i.steam_send_fail = st.send_fail + st.send_invalid;
        i.steam_send_limit = st.send_limit;
        i.steam_send_config = lab::SendConfigStateName(static_cast<lab::SendConfigState>(st.send_config));
    }
    return i;
}

bool GuestPinned() noexcept {  // round 48 (M14 G25)
    if (!g_running) return false;
    AcquireSRWLockShared(&g_tx);
    const bool pinned = g_star ? g_set.AllPinned() : g_session.pinned();  // more than two players: every slot pinned
    ReleaseSRWLockShared(&g_tx);
    return pinned;
}

bool AnyUp() noexcept {
    if (InterlockedCompareExchange(&g_state, 0, 0) == static_cast<long>(lk::LinkState::connected)) return true;
    if (!g_star) return false;
    AcquireSRWLockShared(&g_tx);
    const bool up = g_set.connected() != 0;
    ReleaseSRWLockShared(&g_tx);
    return up;
}

bool FreeSlot() noexcept {
    if (!g_running || !g_host) return false;
    AcquireSRWLockShared(&g_tx);
    const bool free = g_set.HasFreeSlot(NowMs());
    ReleaseSRWLockShared(&g_tx);
    return free;
}

bool BuildJoinCode(char* out, std::size_t capacity) noexcept {
    if (!g_host || !g_secret_valid || !g_use_steam) return false;
    const std::uint64_t self = steam::SelfId();
    if (!self) return false;
    // Round 49 (M15 G130): the code carries this build's version ("...@<id>#1.0.0", as the launcher's Host code), so a
    // Steam Join Game / invite code of another version is refused by the partner's launcher with both versions named.
    char version[stcoop::steam_code::kVersionChars + 1] = {};
    stcoop::steam_code::VersionOfBuild(ST_BUILD_ID, version);
    return stcoop::steam_code::Format(g_secret, self, version[0] ? version : nullptr, out, capacity);
}

// ---- More than two players: one guest by her slot.
namespace {
// Further guest `slot`'s copy of a message (masked: players_rules.hpp MaskForLater) on channel 1, 3 or 6.
bool SendToLater(unsigned slot, unsigned channel, const void* bytes, std::size_t size) noexcept {
    if (!g_star || !slot || slot >= lk::kMaxGuests || !bytes || !size || size > lk::kMaxReliableMessage) return false;
    std::uint8_t later[players::kMaskedMax];
    if (size <= sizeof(later)) {
        std::memcpy(later, bytes, size);
        if (players::MaskForLater(later, size, g_star_open)) bytes = later;
    }
    AcquireSRWLockExclusive(&g_tx);
    const bool ok = StarQueueLocked(slot, channel, bytes, size);
    ReleaseSRWLockExclusive(&g_tx);
    if (ok) InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(size));
    return ok;
}
unsigned QueuedToLater(unsigned slot, unsigned channel) noexcept {
    if (!g_star || !slot || slot >= lk::kMaxGuests || !g_star_peers[slot].out) return lk::kReliableWindow + star::OutFifo::kCap;
    AcquireSRWLockShared(&g_tx);
    const unsigned n = g_star_peers[slot].rel_tx[channel].queued() + g_star_peers[slot].out->size(channel);
    ReleaseSRWLockShared(&g_tx);
    return n;
}
// One frame to one guest, in a datagram of its own.
bool FrameToSlot(unsigned slot, const std::uint8_t* bytes, std::size_t size) noexcept {
    bool sent = false;
    AcquireSRWLockExclusive(&g_tx);
    if (slot == 0 || slot < g_set.guests()) {
        lk::Session& s = g_set.slot(slot);
        lk::BodyWriter w(g_body, sizeof(g_body));
        sent = s.CanSendData() && w.Add(lk::MsgType::frame, bytes, size) && s.SendData(g_body, w.size(), NowMs());
        if (sent) InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(w.size()));
    }
    ReleaseSRWLockExclusive(&g_tx);
    return sent;
}
}  // namespace

void TestOpenStar() noexcept {
    AcquireSRWLockExclusive(&g_tx);
    g_star_open = players::Open{true, true, true, true};
    ReleaseSRWLockExclusive(&g_tx);
}

unsigned Slots() noexcept { return g_star ? g_players - 1 : 1; }

bool SlotUp(unsigned slot) noexcept { return GuestSlotConnected(slot); }

unsigned RxSlot() noexcept { return g_rx_slot; }

std::uint32_t SlotGeneration(unsigned slot) noexcept {
    if (slot == 0) return Generation();
    if (!g_star || slot >= lk::kMaxGuests) return 0;
    AcquireSRWLockShared(&g_tx);
    const std::uint32_t g = g_star_peers[slot].generation;
    ReleaseSRWLockShared(&g_tx);
    return g;
}

bool RxCurrent(std::uint32_t generation) noexcept { return generation == SlotGeneration(g_rx_slot); }

bool GuestPlace(unsigned slot, double (&p)[3]) noexcept {
    if (!g_star || slot >= lk::kMaxGuests) return false;
    AcquireSRWLockShared(&g_tx);
    const StarPlace at = g_star_place[slot];
    const bool up = slot < g_set.guests() && g_set.slot(slot).CanSendData();
    ReleaseSRWLockShared(&g_tx);
    if (!up || !at.ms || NowMs() - at.ms > players::kThinStaleMs) return false;
    p[0] = at.x, p[1] = at.y, p[2] = at.z;
    return true;
}

std::uint32_t ResyncEpoch(unsigned slot) noexcept {
    if (!g_star || slot >= lk::kMaxGuests) return slot == 0 ? Generation() : 0;
    AcquireSRWLockShared(&g_tx);
    const std::uint32_t e = slot ? g_star_peers[slot].resync : g_star0_resync;
    ReleaseSRWLockShared(&g_tx);
    return slot ? e : Generation() + e;
}

bool SendWorldTo(unsigned slot, const void* bytes, std::size_t size) noexcept {
    return slot == 0 ? SendWorldEvent(bytes, size) : SendToLater(slot, kWorldEventChannel, bytes, size);
}

bool SendVehicleTo(unsigned slot, const void* bytes, std::size_t size) noexcept {
    return slot == 0 ? SendVehicleEvent(bytes, size) : SendToLater(slot, kVehicleEventChannel, bytes, size);
}

bool SendCombatTo(unsigned slot, const void* bytes, std::size_t size) noexcept {
    if (slot) return SendToLater(slot, lk::kCombatChannel, bytes, size);
    if (!bytes || size == 0 || size > lk::kMaxReliableMessage) return false;
    AcquireSRWLockExclusive(&g_tx);  // the first guest alone: SendCombat without the further ones
    const bool queued = g_session.CanSendData() && g_rel_tx[lk::kCombatChannel].Queue(bytes, size, lk::ReliableMode::append) == lk::ReliableResult::queued;
    ReleaseSRWLockExclusive(&g_tx);
    if (queued) {
        InterlockedIncrement64(&g_tx_combat);
        InterlockedAdd64(&g_tx_payload, static_cast<LONG64>(size));
    }
    return queued;
}

bool SendCombatFrameTo(unsigned slot, const std::uint8_t* bytes, std::size_t size) noexcept {
    const int kind = CombatKindOf(bytes, size);
    if (kind < 0 || slot >= lk::kMaxGuests || (slot && !g_star)) return false;
    std::uint8_t later[players::kMaskedMax];
    if (slot && size <= sizeof(later)) {
        std::memcpy(later, bytes, size);
        if (players::MaskForLater(later, size, g_star_open)) bytes = later;
    }
    const bool sent = FrameToSlot(slot, bytes, size);
    if (sent) InterlockedIncrement64(&g_tx_cframes[kind]);
    return sent;
}

bool SendDriveTo(unsigned slot, const std::uint8_t* bytes, std::size_t size) noexcept {
    if (slot == 0) return SendDrive(bytes, size);
    if (!g_star || slot >= lk::kMaxGuests || !g_star_open.vehicles || !LooksLikeDriveFrame(bytes, size)) return false;
    const bool sent = FrameToSlot(slot, bytes, size);
    if (sent) InterlockedIncrement64(&g_tx_drive);
    return sent;
}

unsigned WorldQueuedTo(unsigned slot) noexcept { return slot == 0 ? WorldEventsQueued() : QueuedToLater(slot, kWorldEventChannel); }
unsigned VehicleQueuedTo(unsigned slot) noexcept { return slot == 0 ? VehicleEventsQueued() : QueuedToLater(slot, kVehicleEventChannel); }
unsigned CombatQueuedTo(unsigned slot) noexcept { return slot == 0 ? CombatQueued() : QueuedToLater(slot, lk::kCombatChannel); }

void Shutdown() noexcept {
    InterlockedExchange(&g_restart_stop, 1);  // round 49 (M2 G10): no transport restart from here on
    if (g_restart_event) SetEvent(g_restart_event);
    if (!g_running) return;
    if (g_use_steam) g_steam.request_shutdown();
    else SteamShutdown(nullptr);
}

}  // namespace st::link
