// The co-op link: DDT's link v2 session (authenticated handshake, HMAC,
// keepalives, RTT) over either Steam Networking Messages or plain UDP.
// Carries pose frames (pose_wire) as unreliable FRAME messages, and speech frames (STS1) on the
// session's reliable ordered channel (link_protocol.hpp ReliableSender / ReliableReceiver).
//
// Threads: the transport thread drives the session (datagrams + timers); the
// game thread sends poses and drains received ones. One SRW lock guards the
// session; the received-pose queue has its own lock.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "pose_wire.hpp"

namespace st::link {

// More than two players: a host's further guests at most, and the players with him. (link_protocol.hpp's numbers; link.cpp checks.)
inline constexpr unsigned kMaxGuests = 7, kMaxPlayers = kMaxGuests + 1;

struct Info {
    const char* state = "off";     // LinkStateName or "off"/"error"
    const char* transport = "";    // "steam" | "udp"
    const char* route = "";        // "relay" | "direct" | ""
    char peer[48] = {};
    std::uint32_t rtt_ms = 0;
    bool connected = false;
    char reason[96] = {};
    std::uint64_t rx_frames = 0, tx_frames = 0;
    // Joint frames (STJ1) sent / accepted, and the link body bytes sent with the poses (the
    // FRAME messages; the link header and encryption come on top): the real body's bandwidth.
    std::uint64_t rx_joint_frames = 0, tx_joint_frames = 0, tx_payload_bytes = 0;
    // Player name frames (STN1, name tags) sent / accepted.
    std::uint64_t rx_name_frames = 0, tx_name_frames = 0;
    // Gear layout frames (STC1, backpack and cargo) sent / accepted.
    std::uint64_t rx_gear_frames = 0, tx_gear_frames = 0;
    // Speech frames (STS1, partner voice) queued on / delivered by the reliable channel, and the
    // reliable channel's retransmissions (all channels).
    std::uint64_t rx_speech = 0, tx_speech = 0, rel_retransmits = 0;
    // Sound event frames (STA1, partner sounds) sent (in a pose datagram or, without room, one of their own) /
    // accepted, and those that went alone.
    std::uint64_t rx_sound = 0, tx_sound = 0, tx_sound_alone = 0;
    // Save transfer messages (STX1, channel 4) queued / delivered.
    std::uint64_t rx_save = 0, tx_save = 0;
    // Round 48 (M14 G24): UDP: channel 4 sealed this session (AES-256-GCM), messages sealed / opened this session, and
    // the ones that did not open (all sessions). A Steam host: its first guest is pinned.
    bool save_sealed = false, pinned = false;
    std::uint64_t seal_sent = 0, seal_opened = 0, seal_failed = 0;
    // Round 49 (M15 G131; M2 G07 / G10 / G11 / G15, net_stats_rules.hpp): the session's loss (per mille, 10 s) and jitter, the
    // reliable retransmissions per second x10, bytes per second sent (total and per channel: [0] frames, [1..6] world,
    // speech, vehicle, save, assets, combat) and received over the last 2 s; how long the link has been connecting (0 while
    // connected); the newest refusal's reason name ("" none); the Steam transport's restarts and the idle ticks paced by
    // Steam's pending bytes. Steam only: Steam's pending bytes, send-rate estimate, ping and quality x1000 (-1 unknown), the
    // failed sends and LimitExceeded ones, the send-config state (off / ok / refused / no_utils / fault).
    std::uint32_t loss_permille = 0, jitter_ms = 0, retransmits_x10 = 0, tx_bps = 0, rx_bps = 0;
    std::uint32_t ch_bps[7] = {};
    std::uint32_t connecting_s = 0, restarts = 0;
    char reject[24] = {};
    std::uint64_t paced = 0;
    bool steam_quick = false;
    std::int64_t steam_pending = -1;
    std::int32_t steam_send_rate = -1, steam_ping_ms = -1, steam_quality = -1;
    std::uint64_t steam_send_fail = 0, steam_send_limit = 0;
    const char* steam_send_config = "";
    // More than two players, stage 0 (max_players, docs/coop-session.md "More than two players"). players: this game's
    // max_players (a host's; 2 on a guest and in every two-player session). A host's guest slots: [0] is the partner above
    // (guest 1, the one every other module talks to), [1] and up the further guests; per slot its own state, rtt, frames and names
    // received, presence frames relayed from it to the other guests and to it from them. A guest: the RELAYED frames it got
    // per origin player (0 the host never relays, 1..7 a guest slot + 1) and the newest name of each.
    struct PeerInfo {
        const char* state = "off";
        bool connected = false;
        char peer[48] = {};
        char name[32] = {};
        std::uint32_t rtt_ms = 0, session = 0;
        std::uint64_t rx_frames = 0, relayed_from = 0, relayed_to = 0;
    };
    unsigned players = 2;
    PeerInfo peers[kMaxGuests] = {};
    std::uint64_t relayed_rx[kMaxPlayers] = {};
    char relayed_name[kMaxPlayers][32] = {};
};

bool Start(const Config& config) noexcept;  // game thread, once
// Hidden runs only (dllmain sets it from automation::Enabled() before Start): session.ini test_net_* impair the UDP link.
void AllowTestImpairment(bool on) noexcept;
bool Running() noexcept;
// `sound` (optional): an STA1 frame (partner sounds, docs/audio-research.md section 16) added to the same
// datagram; when it does not fit there it goes in a datagram of its own right after.
bool SendPose(const wire::Pose& pose, const wire::SoundFrame* sound = nullptr) noexcept;  // game thread; false when not connected
// The pose plus a joint frame (STJ1) in the same datagram (one FRAME message each).
// Only a same-build peer ever receives it: the link runs in play mode, where a HELLO from
// another build is rejected (build_mismatch) before any FRAME is exchanged.
bool SendPoseAndJoints(const wire::Pose& pose, const wire::JointFrame& joints, const wire::SoundFrame* sound = nullptr) noexcept;
// Received sound event frames (STA1), oldest first (a queue of 16; the oldest is dropped when full), with their
// own "newer seq" filter (u16, wrap-safe) and the generation counter.
bool PopSound(wire::SoundFrame& out, std::uint32_t& generation) noexcept;
// Received joint frames, oldest first, with their own "newer seq" filter (the seq is
// shared with the STP1 frame of the same datagram) and the same generation counter.
bool PopJoints(wire::JointFrame& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept;
// Oldest-first; receive_ms is NowMs() at arrival; session changes (a new
// handshake: rejoin, different guest) bump `generation` so the caller can
// reset its interpolation state.
bool PopPose(wire::Pose& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept;
// Name tags (docs/real-partner-body.md section 10). Game thread: the name the partner should
// show above our head (UTF-8; sanitized here; "" with send = false stops sending). The link adds
// a STN1 frame to the pose datagrams: the first 10 of every session, then every 30th, and the
// next one after a change.
void SetLocalName(const char* utf8, bool send) noexcept;
// The partner's name from its newest STN1 frame of the current session (sanitized). False when
// none arrived this session. generation = the link session it came in (as PopPose's).
bool PeerName(char* out, std::size_t cap, std::uint32_t* generation, bool* from_host) noexcept;
// Friendly visits (review): while `on`, PeerName (and every caller: the name tag, the info-log lines) gives `shown` instead of
// the raw STN1 name (visit.cpp: "A porter" until FilterText answers, then its answer). PeerNameRaw: the STN1 name itself (the
// visit's FilterText job only).
void SetShownName(bool on, const char* shown) noexcept;
bool PeerNameRaw(char* out, std::size_t cap, std::uint32_t* generation) noexcept;
// More than two players, stage 0: the name of player `slot`. A host: its guest slot (0 = PeerName above, 1 and up a further
// guest's newest STN1 of its current session). A guest: the origin player of RELAYED frames (0 = PeerName above, the host;
// 1..7 a guest slot's name the host forwarded). False when none arrived.
bool PeerName(unsigned slot, char* out, std::size_t cap, std::uint32_t* generation = nullptr) noexcept;
// A host's max_players (2 unless session.ini max_players says more on a host; a guest always 2).
unsigned Players() noexcept;
// ---- More than two players, stage 1 (docs/coop-session.md "More than two players"). Every guest gets the host's save: a
// host's guest `slot` (0 = guest 1, the calls above; 1 = guest 2) has its own channel 4 (sealed with its own session's keys in
// UDP mode), its own receive queue (16) and its own window. False / the full window for a slot that is not there.
bool SendSaveTo(unsigned slot, const void* bytes, std::size_t size) noexcept;
unsigned SaveQueuedTo(unsigned slot) noexcept;
bool PopSaveFrom(unsigned slot, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
// A host's guest slot is connected now; *generation = that slot's link session counter (bumped by each new handshake).
bool GuestSlotConnected(unsigned slot, std::uint32_t* generation = nullptr) noexcept;
// The presence of the players past the first partner, by player number `p` (0 the host, 1..7 a guest slot + 1): a host's further
// guests are 2 and up, a guest's others whatever number the host relays them under. Poses and joint frames, oldest first (queues
// of 32 / 4, newer-seq filters); `generation` = an epoch that moves when that player starts over (another link session, her new
// game), different for every player, so the caller resets its state.
bool PopExtraPose(unsigned p, wire::Pose& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept;
bool PopExtraJoints(unsigned p, wire::JointFrame& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept;
// Her gear frames as they came (STC1 layout, STR1 resource, STV1 look, STK1 the backpack's pose only), oldest first (a queue of 12, the oldest dropped when full:
// all of them come again), with the same generation. `out` needs 1200 bytes; a larger frame than `cap` is dropped.
bool PopExtraRaw(unsigned p, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
// The player to draw while only one body past the first partner is drawn: the lowest number whose frames come (the last 10 s), kept
// until they stop and another player's come. 0: none yet.
unsigned FirstExtra() noexcept;
struct ExtraInfo {
    int origin = -1;              // p, or -1: no frame of that player yet
    std::uint32_t epoch = 0;
    std::uint64_t last_ms = 0;    // NowMs() of the newest frame
    std::uint64_t poses = 0, joints = 0;
    double joint_period_ms = 0;   // how far apart her joint frames are (more when the host thins the relay); 0 unknown
    bool have_name = false;
    char name[48] = {};           // its newest STN1 name (sanitized)
    std::uint64_t scene_sent = 0;               // a host: scene messages (SCN1) queued for the further guests
    std::uint64_t save_sent = 0, save_received = 0;  // a host: this guest's channel 4 messages
};
ExtraInfo GetExtraInfo(unsigned p) noexcept;
// ---- More than two players: whose message it is, and sending to one guest. All of it is the two-player link when there is no
// further guest: Slots() is 1, RxSlot() 0, and slot 0's calls are the ones without a slot.
// Which guests a message kind may pass to and from: players_rules.hpp (AcceptFromLater, Broadcast, MaskForLater).
unsigned Slots() noexcept;                              // a host's guest slots (max_players - 1); 1 on a guest
bool SlotUp(unsigned slot) noexcept;                    // connected now
// The guest slot of the message this thread's last PopWorldEvent / PopVehicleEvent / PopCombat / PopScene / PopLedger / PopDrive /
// PopCombatFrame returned: those give the first guest's messages first, then the further guests' in turn.
unsigned RxSlot() noexcept;
std::uint32_t SlotGeneration(unsigned slot) noexcept;   // that slot's link session counter (slot 0: Generation())
// `generation` (as that Pop* gave it) is still the sender's current link session. In place of `generation == Generation()`.
bool RxCurrent(std::uint32_t generation) noexcept;
// Moves when this guest needs everything again: a new link session, or she fell so far behind that messages to every guest passed
// her by. A module that keeps "what she has" per slot sends her its whole state when it moved. Nobody else is sent anything.
std::uint32_t ResyncEpoch(unsigned slot) noexcept;
// The host of more than two players: where the guest of `slot` stands (her newest pose, under 5 s old). False: not known, or two players.
bool GuestPlace(unsigned slot, double (&p)[3]) noexcept;
// One guest's own message on channel 1 / 3 / 6 (any thread), and a combat frame. Slot 0 as SendWorldEvent / SendVehicleEvent; and
// SendCombatTo(0) is SendCombat for the first guest alone. A further guest has 256 messages of room behind the channel's window.
// False: not connected, or no room: keep the message and try again later.
bool SendWorldTo(unsigned slot, const void* bytes, std::size_t size) noexcept;
bool SendVehicleTo(unsigned slot, const void* bytes, std::size_t size) noexcept;
bool SendCombatTo(unsigned slot, const void* bytes, std::size_t size) noexcept;
bool SendCombatFrameTo(unsigned slot, const std::uint8_t* bytes, std::size_t size) noexcept;
// A vehicle's frame (STD1, SendDrive below) to one guest: what the host sends a further guest is his own view of the vehicles
// (vehicle_drive.hpp TakeSendTo), never a copy of the first guest's frames.
bool SendDriveTo(unsigned slot, const std::uint8_t* bytes, std::size_t size) noexcept;
// Queued for her and not yet acknowledged (0..288; 288 for a slot that is not there): the sender's flow control.
unsigned WorldQueuedTo(unsigned slot) noexcept;
unsigned VehicleQueuedTo(unsigned slot) noexcept;
unsigned CombatQueuedTo(unsigned slot) noexcept;
// Unit tests only (tests/link_star_tests.cpp): every part of players_rules.hpp's tables open, whatever kOpen says. Before the first
// guest joins.
void TestOpenStar() noexcept;
// Round 48 (M14 G124): our STN1 frame alone in a datagram of its own (the title screen, loads, menus: no pose datagrams
// carry it then), so the partner's title knows our name before any pose. False when not sending a name or not connected.
bool SendNameAlone() noexcept;
// Gear (docs/real-partner-body.md section 12). Game thread: our backpack / cargo layout (STC1) in a
// datagram of its own (one FRAME message). False when not connected or it does not encode.
bool SendGear(const wire::GearFrame& gear) noexcept;
// Received gear frames, oldest first (a small queue), with their own "newer seq" filter and the
// same generation counter as PopPose.
bool PopGear(wire::GearFrame& out, std::uint64_t& receive_ms, std::uint32_t& generation) noexcept;
// One entry of our gear resource table (STR1) in a datagram of its own; received ones, oldest first
// (a queue of 16, no sequence filter: an entry is idempotent), with the generation counter.
bool SendGearRes(const wire::GearRes& res) noexcept;
bool PopGearRes(wire::GearRes& out, std::uint32_t& generation) noexcept;
// The look of one item of our gear (STV1: its art-parts variations and shader variables) and the
// skinned pose of one item (STK1: the backpack's joints), each in a datagram of its own; received
// ones, oldest first (queues of 16 / 4, no sequence filter: the newest per item wins), with the
// generation counter (docs/real-partner-body.md section 13).
bool SendGearLook(const wire::GearLook& look) noexcept;
bool PopGearLook(wire::GearLook& out, std::uint32_t& generation) noexcept;
bool SendGearPose(const wire::GearPose& pose) noexcept;
bool PopGearPose(wire::GearPose& out, std::uint32_t& generation) noexcept;
// The vehicle we ride or have just left (STM1, docs/real-partner-body.md section 22) in a datagram of its own;
// received ones, oldest first (a queue of 8, newer-seq filter), with the generation counter. Counts both ways.
bool SendVehicle(const wire::VehicleFrame& f) noexcept;
bool PopVehicle(wire::VehicleFrame& out, std::uint32_t& generation) noexcept;
void VehicleCounts(std::uint64_t* sent, std::uint64_t* received) noexcept;
// The real shared vehicles' driven / parked vehicle frames (STD1, vehicle_wire.hpp DriveFrame; docs/real-partner-body.md
// section 23.11): one FRAME message in a datagram of its own (only "STD1" with one of its two sizes is sent); received
// ones as raw bytes, oldest first (a queue of 64, the oldest dropped when full; no sequence filter: the drive module keeps
// one per vehicle), with the generation counter. The game thread decodes them (vwire::DecodeDrive).
bool SendDrive(const std::uint8_t* bytes, std::size_t size) noexcept;
bool PopDrive(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void DriveCounts(std::uint64_t* sent, std::uint64_t* received, std::uint64_t* dropped) noexcept;
// The Fun modes' state (STF1, fun_rules.hpp; only while the host's rule has a mode on): one FRAME message in a datagram of its own
// (a presence frame: with more than two players the host's goes to every guest and he relays every guest's to the others); received
// ones as raw bytes, oldest first (a queue of 64, the oldest dropped when full; `out` needs fun::kStfMax bytes), with the player
// they are from (0 the host, 1.. the guests) and a generation that moves when that player starts over: her link session's, or on
// a guest, for another guest, GetExtraInfo's epoch. fun.cpp decodes them.
bool SendFun(const std::uint8_t* bytes, std::size_t size) noexcept;
bool PopFun(std::uint8_t* out, std::size_t cap, std::size_t* size, unsigned* p, std::uint32_t* generation) noexcept;
// Partner voice (docs/audio-research.md section 15). Game thread: one STS1 frame queued on the link's
// reliable ordered channel (wire::kSpeechChannel; resent until acknowledged, in order). False when not
// connected, the frame does not encode, or the channel's window (32 unacknowledged messages) is full.
bool SendSpeech(const wire::Speech& s) noexcept;
// Received speech frames in order (a queue of 32; the oldest is dropped when full), with the
// generation counter. Delivered at most once per link session by the reliable channel.
bool PopSpeech(wire::Speech& out, std::uint32_t& generation) noexcept;
// The current link session counter (the `generation` the Pop* calls report; bumped by each new
// handshake). Game thread: tells the sender that the partner's tables were cleared.
std::uint32_t Generation() noexcept;
// ---- Save transfer (STX1, save_xfer.hpp; docs/coop-session.md): the reliable ordered channel 4.
// Any thread: queues one STX1 message (1..1024 bytes; resent until acknowledged, in order). False when not connected,
// too large, or the channel's window (32 unacknowledged messages) is full: keep the message and try again later.
// Round 48 (M14 G24): with the UDP transport the message is sealed first (AES-256-GCM, stcoop/link_seal.hpp: +24 bytes,
// so at most 1000 bytes there; STX1's largest, a CHUNK, is 998) and the receiver opens it before PopSave / the sink.
bool SendSave(const void* bytes, std::size_t size) noexcept;
// Channel 4 messages queued and not yet acknowledged (0..32): the sender's flow control.
unsigned SaveQueued() noexcept;
// The received channel 4 messages, in order, exactly once per link session. With a sink registered they are handed
// to it on the transport thread, outside the link's locks, as they complete (keep it short: decode and queue, no
// file I/O); without one they wait in a queue of 64 for PopSave (any thread). Only while the queue has room are
// messages taken from the channel, so a slow reader slows the sender (the channel's window) instead of losing data.
// A new link session clears the queue; `generation` is the session (as PopPose's).
using SaveSink = void (*)(void* ctx, const std::uint8_t* bytes, std::size_t size, std::uint32_t generation);
void SetSaveSink(SaveSink sink, void* ctx) noexcept;   // nullptr: back to the queue
bool PopSave(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
// The sender's phase for the burst cap (link_protocol.hpp ReliablePacketsPerTick): true while this game is at the
// title or on a loading screen. Default false (4 packets per tick).
void SetSaveBurst(bool title_or_loading) noexcept;
// ---- Vehicle events (SVM1, vehicle_wire.hpp; docs/real-partner-body.md section 23): the reliable ordered channel 3.
inline constexpr unsigned kVehicleEventChannel = 3;
// Any thread: queues one message (1..1024 bytes; resent until acknowledged, in order). Append only: the channel mixes
// message types, so a "latest" replacement could drop another type's message. False when not connected, too large, or the
// channel's window (32 unacknowledged messages) is full: keep it and try again later.
bool SendVehicleEvent(const void* bytes, std::size_t size) noexcept;
// Channel 3 messages queued and not yet acknowledged (0..32): the sender's flow control.
unsigned VehicleEventsQueued() noexcept;
// The received channel 3 messages, in order, exactly once per link session (a queue of 64; taken from the channel only
// while it has room, so a slow reader slows the sender instead of losing data). A new link session clears the queue;
// `generation` is the session (as PopPose's). Any thread (vehicle_share pops on the game thread).
bool PopVehicleEvent(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void VehicleEventCounts(std::uint64_t* sent, std::uint64_t* received) noexcept;
// ---- World events (SWS1, world_wire.hpp; docs/world-sync.md): the reliable ordered channel 1 ("world"), the same contract
// as the vehicle events above (append only, a receive queue of 64, cleared by a new link session).
inline constexpr unsigned kWorldEventChannel = 1;
// ---- Assets (STT1, texture_wire.hpp; docs/textures.md): the reliable ordered channel 5, the same contract as the world events
// (append only, 1..1024 bytes, a receive queue of 64, cleared by a new link session). The sender paces itself.
bool SendAsset(const void* bytes, std::size_t size) noexcept;
unsigned AssetsQueued() noexcept;
bool SaveBusy() noexcept;  // the save channel (4) has data queued: the assets wait
bool PopAsset(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void AssetCounts(std::uint64_t* sent, std::uint64_t* received) noexcept;
bool SendWorldEvent(const void* bytes, std::size_t size) noexcept;
unsigned WorldEventsQueued() noexcept;
bool PopWorldEvent(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void WorldEventCounts(std::uint64_t* sent, std::uint64_t* received) noexcept;
// ---- Combat (docs/enemy-sync.md): the reliable ordered channel 6 (SCB1, the enemy rounds), the same contract as the world
// events (append only, 1..1024 bytes, a receive queue of 64, cleared by a new link session). Nothing may be queued on it before
// the partner's SEH1 beacon says it has the part (an older lab-mode peer drops channel 6 unacknowledged).
// More than two players: what players_rules.hpp Broadcast lists goes to every further guest too, when the first guest took it or is
// not there (then true means a further one took it).
bool SendCombat(const void* bytes, std::size_t size) noexcept;
unsigned CombatQueued() noexcept;
bool PopCombat(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void CombatChannelCounts(std::uint64_t* sent, std::uint64_t* received) noexcept;
// Round 28 O3: channel 6 messages that start "SOD1" (the Odradek scan sync) go to a queue of their own (8, the oldest dropped,
// counted; cleared by a new link session); PopCombat never returns them. One over kOdradekMax bytes is dropped on receipt, and
// PopOdradek drops (counts) a head larger than its `cap` instead of leaving it to block the queue.
inline constexpr std::size_t kOdradekMax = 64;
bool PopOdradek(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void OdradekCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
std::uint64_t OdradekOversize() noexcept;  // of the dropped: the oversized ones
// Round 28 lane B1 (bt_sync.cpp): BTS1 messages on channel 6 (sent with SendCombat), split out of PopCombat's queue on receipt;
// oldest first, 32 deep (the oldest dropped when full, counted), with the generation; a new link session clears them.
bool PopBtMessage(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void BtMessageCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 32 B (scene_sync.cpp): SCN1 messages on channel 6 (the reliable send above), split out the same way; 16 deep, at most
// kSceneMax bytes (a larger one is dropped on receipt, counted); a new link session clears them.
inline constexpr std::size_t kSceneMax = 64;
bool PopScene(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void SceneCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 34 F (boss_sync.cpp): BST1 messages on channel 6 (the boss status, boss_rules.hpp), split out the same way; 8 deep (the
// oldest dropped), at most kBossMax bytes (a larger one is dropped on receipt, counted); a new link session clears them.
inline constexpr std::size_t kBossMax = 404;
bool PopBoss(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void BossCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 35 S1 (boss_share.cpp): BHT1 messages on channel 6 (a hit on the shared Cliff, the guest to the host, and its result
// back; boss_share_rules.hpp), split out into their own queue, 16 deep (the oldest dropped), at most kBossMax bytes; a new link
// session clears them.
bool PopBossHit(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void BossHitCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 41 M7 G60 (ping_relay.cpp): PNG1 messages on channel 6 (a ping: the partner's new map marker, ping_rules.hpp), split out
// the same way; 8 deep (the oldest dropped, counted), at most kPingMax bytes (a larger one is dropped on receipt); a new link
// session clears them. Sent only to a game that says kCapPing in its SCN1 HELLO.
inline constexpr std::size_t kPingMax = 32;
bool PopPing(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void PingCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 42 (the Hey relay, hey_relay.cpp): HEY1 messages on channel 6 (the partner's 'Hey' call, hey_rules.hpp), split out the
// same way; 8 deep (the oldest dropped, counted), at most kHeyMax bytes (a larger one is dropped on receipt); a new link session
// clears them. Sent only to a game whose scene CAPS says kCap2Hey.
inline constexpr std::size_t kHeyMax = 32;
bool PopHey(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void HeyCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 46 (M12 G101, throw_sync.cpp): THR1 messages on channel 6 (the partner's throw samples and ends, throw_rules.hpp), split out
// the same way; 64 deep (the oldest dropped, counted: a few throws at 10 samples a second), at most kThrowMax bytes (a larger one is
// dropped on receipt); a new link session clears them. Sent only to a game whose scene CAPS says kCap2Throw.
inline constexpr std::size_t kThrowMax = 64;
bool PopThrow(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void ThrowCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 43 M9 G68 (world_cargo.cpp): BAG1 messages on channel 6 (the partner's census of cargo on the ground near its Sam, the
// guest's pick-up requests, the host's answers; world_cargo_rules.hpp), split out the same way; 16 deep (the oldest dropped,
// counted; a census goes again every 5 s), at most kWorldCargoMax bytes; a new link session clears them. Sent only to a game whose
// scene CAPS says kCap2WorldCargo.
inline constexpr std::size_t kWorldCargoMax = 1024;
bool PopWorldCargo(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void WorldCargoCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 44 M10 G75 (bot_share.cpp): BOT1 messages on channel 6 (the host's bots out of their hangars, bot_rules.hpp), split out the
// same way; 8 deep (the oldest dropped, counted; the host sends 5 a second), at most kBotMax bytes; a new link session clears them.
// Sent only to a game whose scene CAPS says kCap2Bots.
inline constexpr std::size_t kBotMax = 800;
bool PopBot(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void BotCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 42 M8 G63 (res_ledger.cpp): LDG1 messages on channel 6 (the guest's spend records and the host's answers,
// ledger_rules.hpp), split out the same way; 16 deep (the oldest dropped, counted; the guest resends what was not answered), at
// most kLedgerMax bytes; a new link session clears them. Sent only to a game that says kCapLedger in its SCN1 HELLO.
inline constexpr std::size_t kLedgerMax = 192;
bool PopLedger(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void LedgerCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 42 M8 G64 (bb_state.cpp): BBS1 messages on channel 6 (the partner's BB state, bb_rules.hpp), split out the same way; 4
// deep (the oldest dropped, counted: only the newest state matters), at most kBbMax bytes (a larger one is dropped on receipt); a
// new link session clears them. Sent only to a game that says kCapBb in its SCN1 HELLO.
inline constexpr std::size_t kBbMax = 32;
bool PopBb(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void BbCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 39 G40 (order_relay.cpp): ORD1 messages on channel 6 (the host's orders, order_rules.hpp), split out the same way; 4
// deep (the oldest dropped), at most kOrdersMax bytes (a larger one is dropped on receipt, counted); a new link session clears
// them. Sent only to a game that says kCapOrders in its SCN1 HELLO. (200 since round 39 G44: the world progress trails it;
// 288 since G46: up to 4 order timers trail that; 304 since round 40: up to 4 completed order ids trail those; 356 since
// round 40 M6: up to 4 story cargo pieces trail those, only to a guest with kCapCargo; orderrules::kMaxSize 356.)
inline constexpr std::size_t kOrdersMax = 356;
bool PopOrders(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void OrdersCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Round 39 (M5 G48, sub_relay.cpp): SUB1 messages on channel 6 (the host's subtitle lines and their removals, sub_rules.hpp),
// split out the same way; 16 deep (the oldest dropped, counted), at most kSubMax bytes (subrules::kMaxSize; a larger one is
// dropped on receipt); a new link session clears them. Sent only to a game that says kCapSub in its SCN1 HELLO.
inline constexpr std::size_t kSubMax = 460;
bool PopSub(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void SubCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
// The combat frames, unreliable: SEH1 (the beacon, 24 B), SEN1 (enemy states), SEP1 (enemy poses), SFX1 (shots), SPV1 (the
// player's own visibility, 32 B; round 27 M2), SBS1 (round 35 S1: the shared boss, >= 60 B; boss_share_rules.hpp), each one FRAME
// message in a datagram of its own; received ones as raw bytes per kind (the magic and the size checked here; the strict
// decoders run on the game thread), oldest first, in queues of 2 / 8 / 16 / 32 / 4 (the oldest dropped when full, counted), with
// the generation counter. A new link session clears them. (Round 35 S1: SBS1's queue 4.)
enum class CombatFrame : std::uint8_t { beacon = 0, enemies = 1, poses = 2, shots = 3, visibility = 4, boss = 5 };
bool SendCombatFrame(const std::uint8_t* bytes, std::size_t size) noexcept;
bool PopCombatFrame(CombatFrame kind, std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void CombatCounts(CombatFrame kind, std::uint64_t* sent, std::uint64_t* received, std::uint64_t* dropped) noexcept;
// Hidden tests only (the co-op link-loss scenario; coop_session.cpp allows it only in automation runs): every datagram
// this game receives is dropped for `ms` (0: ends now), so its session times out and reconnects as after a real outage.
void TestBlackout(std::uint32_t ms) noexcept;
std::uint64_t TestBlackoutDropped() noexcept;
// Millisecond clock from QueryPerformanceCounter (shared by link and sync).
std::uint64_t NowMs() noexcept;
double NowMsPrecise() noexcept;
Info GetInfo() noexcept;
// Host only: "DST1-...@<id>" once Steam knows our id; false otherwise.
bool BuildJoinCode(char* out, std::size_t capacity) noexcept;
// Round 48 (M14 G25): a Steam host whose first guest is pinned (pin_guest): steam_invite then drops its 'connect' presence.
bool GuestPinned() noexcept;
// Anybody is connected: the partner (guest 1, or a guest's host) or, on a host of more than two players, any later guest.
bool AnyUp() noexcept;
// A host: a guest place is free (not connected, not pinned): somebody new could join now. Join Game stays up while it is.
bool FreeSlot() noexcept;
// ---- Friendly visits (visit.cpp, visit_rules.hpp; docs/coop-session.md "Friendly visits"). Game thread.
// A visitor (session.ini visit=1 on a guest): Start holds the link back (Held; GetInfo says "waiting"); the code a visit hands over
// starts it: Retarget(the host's SteamID (Steam; ignored on UDP: session.ini's peer), the per-visit secret). Once only (one visit
// per game run); false when not held. Park: the visit is over: one CLOSE, then the session stops for good.
bool Held() noexcept;
bool Retarget(std::uint64_t host_id, const char (&secret)[20]) noexcept;
void Park() noexcept;
// A host (two players only): VisitBegin swaps in the per-visit secret's key for new handshakes (the friends' code is refused
// while it runs), drops a lost old session and pins the visitor when it connects (both transports); false while a friend is
// connected or pinned. VisitEnd cuts the visitor's session, clears the pin (the hosting session's pin_guest rule back) and puts
// the friends' code back. VisitActive: between the two. `visitor` (review): the joiner's SteamID the host checked; over Steam a
// session another account completes with the per-visit code is cut at once and the pin stays open (0 = the test broker).
bool VisitBegin(const char (&secret)[20], std::uint64_t visitor) noexcept;
bool VisitEnd() noexcept;
bool VisitActive() noexcept;
// VIS1 messages (visit_rules.hpp) on channel 6, the reliable send (SendCombat); received ones split out into a queue of 4 (the
// oldest dropped, counted), at most kVisitMax bytes; a new link session clears them.
inline constexpr std::size_t kVisitMax = 16;
bool SendVisit(const void* bytes, std::size_t size) noexcept;
bool PopVisit(std::uint8_t* out, std::size_t cap, std::size_t& size, std::uint32_t& generation) noexcept;
void VisitCounts(std::uint64_t* received, std::uint64_t* dropped) noexcept;
void Shutdown() noexcept;  // process exit: one CLOSE, best effort

}  // namespace st::link
