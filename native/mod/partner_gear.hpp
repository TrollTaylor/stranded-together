// Gear: what the player carries, on the partner's real body (and the BB pod on the self view's body;
// the self view keeps Sam's real gear, real_body.cpp) - docs/real-partner-body.md section 12.
//
//   Sender: every 100 ms (game thread), fault-free: every visible gear entity the game shows on Sam
//           (his child entities and theirs: everything on the backpack, shields, hanging boots, the
//           pod's tags ...) that passes the mirror policy, named by its entity resource (a session
//           table sent as STR1), the backpack (the cinematic frame), the BB pod (the cinematic pod),
//           delivery cargo from the baggage carrier (player +0x54D0) as cases, Sam's own gear parts
//           (exoskeleton, BB pod pipe, hip gear: ArtParts shown bits) and the backpack's parts (its bag,
//           rain cover, pouches). Each item has a pose relative to an anchor: a joint of Sam's skeleton
//           or its parent item. STC1 v2 (pose_wire.hpp) goes out when the layout or the parts change
//           and about once a second.
//   Receiver: one prop per item, keyed by what it shows (a cinematic prop or a resource id), loaded
//           by path + GUID like the bodies (realbody::BeginByPath / BeginByPathGuid) from the user's
//           own installed game, validated, spawned invisible, shown with the body, placed every frame
//           by the pose detour on the body's own joints (realbody::PublishGear), retried after a
//           failed start / load, removed with the body. The parts are set on a Sam body and on the
//           backpack prop when their ArtParts are the same resources as ours.
//
// Game thread only (Tick, SetPartnerGear, LocalFrame, DebugCommand); the detour placement lives in
// real_body.cpp.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"
#include "pose_wire.hpp"

namespace st::holo {
struct Spawn;
}  // namespace st::holo

namespace st::gear {

void Init(const Config& config) noexcept;
bool Enabled() noexcept;
// Round 6 T3 (docs/real-partner-body.md section 30): our Sam's boots for her boots pictures: the boot type (EDSPlayerShoesType
// 0..10, -1 unknown), the boots entity's shown ArtParts (0 while not shown) and whether our boots_look is `own`. Game thread.
bool OwnBoots(int* type, std::uint32_t* visible, bool* own_style) noexcept;

// Per tick, after realbody::Tick and the partner body's move: reads our gear (every 100 ms),
// keeps the partner's and the self view's props in step with their bodies.
void Tick(game::Entity* local, bool local_active, double now_ms) noexcept;

// Sender schedule: true when a gear frame should go out now (the layout changed, a pose moved by
// more than 2 cm / 4 deg, or 1 s since the last one); `out` is the frame (seq filled by the caller).
bool TakeSend(double now_ms, wire::GearFrame* out) noexcept;

// The partner's gear (a received or echoed frame); nullptr: none (a new session, link loss; its
// resource table is cleared too).
void SetPartnerGear(const wire::GearFrame* f) noexcept;

// Our gear resource table (STR1): true when an entry should go out now (a new id at once, then one
// entry every 250 ms round-robin). The partner's entries (received or echoed).
bool TakeSendRes(double now_ms, wire::GearRes* out) noexcept;
// An entry (id) or the whole table (-1) goes out again first: a send that failed (not connected yet),
// a new link session (the partner cleared its table).
void MarkResUnsent(int id) noexcept;
// The partner's entries. Checked before anything is loaded (partner_gear.cpp ResAllowed): only the
// proven gear cores, never the resources the mirror policy refuses.
void SetPartnerRes(const wire::GearRes& r) noexcept;

// Gear looks (STV1, docs/real-partner-body.md section 13): the look of one item of our current layout
// when it should go out now (a changed one at once, then one every 250 ms round-robin); the caller may
// ask up to 4 times a tick. MarkLooksUnsent: a new link session (every look and the pose again).
// SetPartnerLook: a received / echoed one (kept per item; used while its layout is the partner's).
bool TakeSendLook(double now_ms, wire::GearLook* out) noexcept;
void MarkLooksUnsent() noexcept;
void SetPartnerLook(const wire::GearLook& l) noexcept;
// The backpack's skinned pose (STK1): ours when it should go out (changed by more than 1 mm / 0.5 deg,
// at most every 100 ms; else every 1 s), the partner's (written onto our copies of its backpack). Also the held item's
// (section 31) and the Odradek arm's and body's (round 29 O2, section 12.10: every 66 ms when changed, flagged
// kGearPoseOdra): one per call, the streams in turn; ask up to 4 times a tick. net: the poses go out on the link (the
// Odradek's only to a partner whose frames carry kGearOdraPoseCap, and only while same_session: player_sync has taken the
// link's current session); else the echo.
bool TakeSendPose(double now_ms, wire::GearPose* out, bool net, bool same_session) noexcept;
void SetPartnerPose(const wire::GearPose& p) noexcept;

// The per-frame sync faulted: the detour stops placing props (they stay where they are).
void EmergencyStop() noexcept;

// Cargo on the partner's vehicle (vsync, docs/real-partner-body.md section 22.12) uses the gear's own tables:
// the EDSBaggage2Model a carried DSBaggage2 is drawn as (the same rules as the cargo on the back: delivery case types
// only, the model from its list item; kGearNone: not drawn), fault-free reads; and the cutscene case prop drawn for a
// model (false: none).
std::uint8_t CargoModelOf(std::uintptr_t bag) noexcept;
// Round 43 (M9 G68, world_cargo.cpp; game thread): a baggage-model prop of EDSBaggage2Model `model` made exactly as the partner's
// carried cargo is (bag_model with the gear's extra components), at `at`; its visibility, collision and removal are the caller's.
bool MakeBagProp(unsigned model, const game::WorldTransform& at, game::Entity** out, char* why, std::size_t cap) noexcept;
bool CargoProp(std::uint8_t model, const char** key, const char** path, const char** guid) noexcept;
// Round 46 (M12 G101, throw_sync.cpp; game thread): a cinematic prop of the gear's table by its key ("w_grenade", "w_blood_grenade",
// "w_electric_grenade", "w_smoke_grenade", "w_multi_rod", ...) started loading at `at` by path + GUID as the gear's props are; the
// caller polls it (holo::SpawnPoll), owns it and ends it with holo::SpawnTeardown. AdoptLooseProp: a realized one checked as the
// gear checks its props (no Humanoid / player / AI / controller / capsule), made invisible and awake, its collision turned off.
bool BeginPropByKey(const char* key, const game::WorldTransform& at, std::uint32_t tag, holo::Spawn* out, char* why, std::size_t cap) noexcept;
bool AdoptLooseProp(game::Entity* e, const char* label, char* why, std::size_t cap) noexcept;

// More than two players (extra_gear.cpp; game thread): what the further players carry, drawn from the same tables, with the same
// checks and by the same loads as the first partner's.
// Whether a partner's resource may ever be loaded here (SetPartnerRes asks it for the first partner's).
bool ResAllowed(const char* path, const std::uint8_t (&guid)[16], const char** why);
inline constexpr int kStillKeys = 192;  // StillDraw::key is below this
struct StillDraw {
    int key = -1;                       // what it shows: the same key, the same kind of prop
    const char* label = "none";
    const char* path = nullptr;         // nullptr: an entity whose resource her table (`res`) does not name yet
    const std::uint8_t* guid = nullptr;
};
int StillEntityKey(unsigned res) noexcept;  // the key of the entities of a resource id
// What item `it` is drawn as: the backpack, cargo and the game's own things on her. False: nothing (her weapon, the Odradek, the BB
// pod, the boots; no prop for it; refused here). `res`: her 64 resources, an empty path for one not known. `out` points into it.
bool StillOf(const wire::GearItem& it, const wire::GearRes* res, const bool (&refused)[kStillKeys], StillDraw* out) noexcept;
// Starts it at `at`: the caller polls it, unless it came at once (Spawn::direct), owns it and ends it with holo::SpawnTeardown.
bool StillBegin(const StillDraw& d, const game::WorldTransform& at, std::uint32_t tag, holo::Spawn* out, char* why, std::size_t cap) noexcept;
// A realized one: checked as the first partner's of that key, then invisible, awake, its collision off. False: never again this session.
bool StillAdopt(int key, game::Entity* e, const char* label, char* why, std::size_t cap) noexcept;
// 1.5 s after it came: true for a baggage model that has no mesh (never drawn).
bool StillUndrawn(int key, game::Entity* e) noexcept;
// The bag, cover and pouches her frame shows, on player p's backpack prop (when it is made of the same parts as our own backpack).
void StillPackParts(unsigned p, game::Entity* local, game::Entity* prop, const wire::GearFrame& f, double now_ms) noexcept;
// Her look of an item on its prop, as ApplyLooks does for the first partner's (docs/real-partner-body.md section 13.4): its colours,
// and which of its parts show (the big bag on the backpack is such a part of its cover).
enum class StillLook : std::uint8_t { shown, applied, partly, failed, off };
// `check`: only when the prop does not show it already (an own component of it changed something back). `why` gets what is missing.
StillLook StillApplyLook(game::Entity* e, const wire::GearLook& want, bool check, char* why, std::size_t cap) noexcept;

// Debug (docs/debug-actions.md "Gear"): 0 log (our gear in full, the props), 1 <0/1> partner props
// off/on, 2 <0/1> self-view props off/on, 3 <n> hidden tests only: n synthetic delivery cases on our
// backpack, 4 <0/1> debug: our own gear on the debug body (real_spawn) on/off, 5 <n> / 6 hidden tests:
// the next n prop starts fail / every partner prop hidden behind our back, 7 <0..2> mirror level,
// 8 <0/1> the BB pod as a copy of the game's pod entity (tests), 9 <0/1/2> census, 10 <0/1> walk cache,
// 11 <0/1> looks of our gear / the partner's props (log), 12 <0/1> looks off / on, 13 <0/1> backpack pose
// sync off / on, 14 / 15 accessories / cap colour (tests), 16 <0/1> head parts, 17 <0/1> weapons off / on
// (section 17: weapons in a hand and on the backpack, drawn as cutscene props). ... 40 the partner's Odradek (round 28 O1,
// section 12.9): 40 <0/1> odradek_gear off / on, 40 2 status, 40 3 <0/1> test hold (ours read as in a cutscene), 40 4 <j | -1>
// its anchor joint (-1 auto: the left shoulder, the chest while the other screen draws us as Fragile); round 29 O2 (section
// 12.10): 40 5 the Odradek pose streams' status (to the log, with the counts since the last 40 5), 40 6 <0/1> odradek_pose off /
// on, 40 7 <0/1> the partner's body prop may follow its arm prop's tip.
bool DebugCommand(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept;

// Round 42 (M8 G64, bb_state.cpp; game thread): the partner body's pod: the live prop of the partner's BB pod item (the
// cinematic pod, GearKind::bb_pod; with gear 8 1 a copy of the game's pod entity), 0 while there is none. Read only here: the
// caller sets its light (shader variables) through gear_look; partner_gear never sets a look on the pod prop.
std::uintptr_t PartnerPodProp() noexcept;
// Round 48 (M14 G128, partner_look.cpp; game thread): the partner slot's exo carrier entity while it is live and its spawn alive
// (the porter suit's tree checked), else 0.
std::uintptr_t PartnerExoCarrier() noexcept;
// v1.5.0 (tether.cpp; game thread): what our own Sam carries (every piece on his back, arms, hips and in his hands), kg, from the
// newest read of our gear; -1 without one in the last five seconds (gear sync off, a menu, a load).
float OwnCargoKg() noexcept;

}  // namespace st::gear
