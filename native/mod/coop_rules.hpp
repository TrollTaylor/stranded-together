// The host-held save session's decision rules (docs/coop-session.md section 5), pure and unit-tested
// (tests/save_xfer_tests.cpp). coop_session.cpp feeds them what the game and the link show.
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "room_outfit_rules.hpp"
#include "save_xfer.hpp"
#include "settings_rules.hpp"

namespace st::coop::rules {

// A local player entity counts once it has been the same entity this long: while a world loads the game re-creates it
// two or three times within ~5 s (hidden run 20261119-065746).
inline constexpr double kStableMs = 5000;
// A load request this soon after a detected load, before a new player is stable, belongs to that load.
inline constexpr double kFollowUpMs = 10000;

// The in-world load request 0x14362D750 (type, index) on the host: the game's own follow-up of a load the host's hooks
// already saw (index -2 right after a title Continue, run 20261118-223454), or a load of its own (Retry for -2, an
// in-world Load otherwise)?
inline bool IsFollowUp(bool session_zero, double now_ms, double last_detect_ms, bool player_since_detect, int type, int index,
                       int last_type, int last_index) noexcept {
    if (session_zero) return true;
    const bool fresh = now_ms - last_detect_ms < kFollowUpMs && !player_since_detect;
    return fresh && (index == -2 || (type == last_type && index == last_index));
}

// The host's phase for STATE.
inline stx::HostPhase HostPhaseOf(bool session, bool stable_player, bool load_pending) noexcept {
    if (session && stable_player && !load_pending) return stx::HostPhase::world;
    if (load_pending || session) return stx::HostPhase::loading;
    return stx::HostPhase::title;
}

// A load has reached the world (the guest's load of the host's save; the host's own load): her Sam has been the same entity for
// kStableMs, and it is not the one from before the load call. Usually its address or GUID differs. Both can be the same: a save of the
// same host session brings the same GUID, and the game may give the new Sam the old one's address (docs/coop-session.md "A load that
// brings the same Sam (r25)": two loads in a tester's log counted as failed after 150 s while she played in the new world). Then it
// counts when the game was seen loading and without a player since the call (`gone_in_load`).
inline bool LoadReachedWorld(bool stable, bool differs, bool gone_in_load) noexcept { return stable && (differs || gone_in_load); }

// The host offers its newest save to a partner without the current world (late join, back at its title after a lost
// link, a failed load): only in the world, with nothing being sent, versions equal, the partner's state fresh, at most
// once per kReofferMs.
inline constexpr double kReofferMs = 30000;
struct LateJoinIn {
    bool connected = false;
    bool have_gstate = false;
    double gstate_age_ms = 1e18;
    stx::HostPhase host_phase = stx::HostPhase::title;
    bool new_game_pending = false;
    bool sender_busy = false;
    bool sender_done = false;            // the current offer reached RESULT ok
    std::uint32_t current_counter = 0;   // the current offer's load_counter
    stx::Sha256 current_sha{};
    bool version_mismatch = false;
    stx::GState gstate;
    double since_last_offer_ms = 1e18;
};
enum class LateJoin : std::uint8_t { none, waiting_partner, older_world };
inline LateJoin WantLateJoin(const LateJoinIn& in) noexcept {
    if (!in.connected || !in.have_gstate || in.gstate_age_ms >= 3000 || in.host_phase != stx::HostPhase::world || in.new_game_pending ||
        in.sender_busy || in.version_mismatch || in.gstate.phase == stx::GuestPhase::refused || in.since_last_offer_ms <= kReofferMs)
        return LateJoin::none;
    if (in.gstate.phase == stx::GuestPhase::waiting) return LateJoin::waiting_partner;
    const bool has_current = in.sender_done && in.gstate.loaded_load_counter == in.current_counter && in.gstate.loaded_sha == in.current_sha;
    if (in.gstate.phase == stx::GuestPhase::world && !has_current) return LateJoin::older_world;
    return LateJoin::none;
}

// On a new link session, an offer nobody answered yet (phase offered) for a title load or a late join is stale once the
// host is in the world: cancelled, and the late-join rule offers the newest save instead. Any other running offer is
// announced again (the guest resumes it).
inline bool StaleOnReconnect(stx::HostPhase host_phase, bool offered_unanswered, stx::Reason reason) noexcept {
    return host_phase == stx::HostPhase::world && offered_unanswered &&
           (reason == stx::Reason::title_continue || reason == stx::Reason::title_load || reason == stx::Reason::late_join);
}

// ---------------------------------------------------------------- more than two players (docs/coop-session.md "More than two players")
// Each guest has a save session of her own on the host (coop_session.cpp GuestSession). These rules are not used with two players.
inline constexpr unsigned kGuestSlots = 7;  // link slots (link::kMaxGuests)

// Which world a guest is in after she loaded a save of the host's. Everything both games keep apart by world (the vehicles, the
// structures, the BTs) compares this number with the host's own. It is the number of the host's load, and a guest's late join gets
// an offer number of its own; so the host says with the STORY before the offer which world that is, and every guest ends up with
// the same number. With two players no STORY comes with a late join: the offer's number is the world's, as the host counts it too.
inline std::uint32_t GuestWorldCounter(stx::Reason reason, std::uint32_t offer_counter, const stx::Story* story) noexcept {
    if (reason == stx::Reason::late_join && story && story->load_counter == offer_counter && story->world_counter) return story->world_counter;
    return offer_counter;
}
// The host's last STORYs: one can come for a newer offer while an older offer's save still loads. The newest with a number counts
// (a restarted host's numbers start over). `session`: the link session it came in.
class StoryBook {
public:
    void Put(const stx::Story& s, std::uint32_t session = 0) noexcept {
        s_[at_] = s;
        session_[at_] = session;
        at_ = (at_ + 1) % kKeep;
        if (n_ < kKeep) ++n_;
    }
    const stx::Story* Find(std::uint32_t load_counter) const noexcept {
        for (unsigned i = 1; i <= n_; ++i)
            if (const stx::Story& s = s_[(at_ + kKeep - i) % kKeep]; s.load_counter == load_counter) return &s;
        return nullptr;
    }
    // ... of that link session only: a late join with two players brings no STORY, and one with its number from before the host's
    // game was restarted must not speak for it.
    const stx::Story* Find(std::uint32_t load_counter, std::uint32_t session) const noexcept {
        for (unsigned i = 1; i <= n_; ++i)
            if (const unsigned k = (at_ + kKeep - i) % kKeep; s_[k].load_counter == load_counter && session_[k] == session) return &s_[k];
        return nullptr;
    }

private:
    static constexpr unsigned kKeep = 8;
    stx::Story s_[kKeep];
    std::uint32_t session_[kKeep] = {};
    unsigned at_ = 0, n_ = 0;
};

// Whose save data goes out now. A save is some megabytes: two at once would halve the speed of both, so they take turns, the next
// one after the last holder's. The holder keeps the turn while its data flows; 10 s without any (her line is dead, or she takes
// nothing) hand it on, so one guest never holds up the others.
class XferTurn {
public:
    static constexpr unsigned kNone = 0xFF;
    static constexpr double kStallMs = 10000;
    struct In {
        bool streaming = false;
        std::uint64_t sent = 0;  // any number that moves with every chunk
    };
    unsigned Step(const In (&in)[kGuestSlots], double now_ms) noexcept {
        if (holder_ != kNone && in[holder_].streaming) {
            if (in[holder_].sent != sent_) sent_ = in[holder_].sent, since_ = now_ms;
            if (now_ms - since_ < kStallMs) return holder_;
        }
        const unsigned from = last_;
        holder_ = kNone;
        for (unsigned i = 1; i <= kGuestSlots; ++i) {
            const unsigned k = (from + i) % kGuestSlots;
            if (!in[k].streaming) continue;
            holder_ = last_ = k;
            sent_ = in[k].sent;
            since_ = now_ms;
            break;
        }
        return holder_;
    }

private:
    unsigned holder_ = kNone, last_ = kGuestSlots - 1;
    std::uint64_t sent_ = 0;
    double since_ = 0;
};

// Who gets a story save of the host's (round 32 D) when there are several guests.
struct StoryGuestIn {
    bool connected = false, have_gstate = false, mismatch = false;
    bool busy = false;                                  // a transfer of hers runs
    stx::GuestPhase phase = stx::GuestPhase::waiting;
    double late_ms = -1e18;                             // her last late join's offer: the newest save there was then
};
struct StoryTargets {
    std::uint8_t to = 0;    // slots that can take it now
    std::uint8_t wait = 0;  // slots that load or receive something: the offer waits for them (kStoryBusyWaitMs)
    std::uint8_t has = 0;   // slots that need nothing: a late join after the save was written gave them that save or a newer one
    std::uint8_t connected = 0;
    bool NobodyNeedsIt() const noexcept { return connected && has == connected; }
};
inline constexpr double kStoryBusyWaitMs = 45000;
// `only`: a save offered again because the story of these slots differs after a load (0: everybody). A guest at her title is left
// to her late join, which brings the newest save.
inline StoryTargets StoryTargetsOf(const StoryGuestIn (&g)[kGuestSlots], double queued_ms, std::uint8_t only) noexcept {
    StoryTargets t;
    for (unsigned k = 0; k < kGuestSlots; ++k) {
        const std::uint8_t bit = static_cast<std::uint8_t>(1u << k);
        if (!g[k].connected) continue;
        t.connected |= bit;
        if ((only && !(only & bit)) || g[k].mismatch || g[k].late_ms >= queued_ms) t.has |= bit;
        else if (!g[k].have_gstate || g[k].phase == stx::GuestPhase::waiting) continue;
        else if (g[k].busy || g[k].phase != stx::GuestPhase::world) t.wait |= bit;
        else t.to |= bit;
    }
    return t;
}

// The guest's GSTATE phase as its game really is: a save loaded earlier but the game back at its title = waiting.
inline stx::GuestPhase GuestPhaseOf(stx::GuestPhase receiver_phase, bool at_title, bool in_world) noexcept {
    return receiver_phase == stx::GuestPhase::world && at_title && !in_world ? stx::GuestPhase::waiting : receiver_phase;
}

// The guest's slots: manualsave5 / manualsave6 alternating (never the one just loaded, never an autosave).
inline int NextGuestSlot(int last) noexcept { return last == 5 ? 6 : 5; }

// The guest's title load is called only once its title menu is up. With the guest's title in the game's own menu
// (title_wait.cpp) the mod sees the title page itself: NativeTitleReady, the relabelled title page on screen without a
// break for kNativeTitleSettleMs (the page's first updates keep its black cover; a player pressing CONTINUE that soon
// is normal). Without it (the native title failed its byte checks) time stands in: the title menu comes about 20 s
// after the game starts (four boot logos, no "press any button" screen; notices such as the offline-mode one are dialogs
// on the title page itself) and the mod's first tick is ~5 s after the start, so: kTitleBootMs after the first tick,
// and the session global 0 without a break for kTitleSettleMs (after QuitGame, the title menu is rebuilt after the
// world's teardown). The time rule also stays the backstop when no title page is ever seen. Until then the received
// save waits. first_tick_ms / title_since_ms: when the first tick ran / since when the session has been 0;
// native_since_ms: since when the relabelled title page has been on screen (0 = not now). All on now_ms's clock.
inline constexpr double kTitleBootMs = 25000;
inline constexpr double kTitleSettleMs = 8000;
inline constexpr double kNativeTitleSettleMs = 3000;
inline bool TitleReady(double now_ms, double first_tick_ms, bool at_title, double title_since_ms) noexcept {
    return at_title && now_ms - first_tick_ms >= kTitleBootMs && now_ms - title_since_ms >= kTitleSettleMs;
}
inline bool NativeTitleReady(double now_ms, bool at_title, double native_since_ms) noexcept {
    return at_title && native_since_ms > 0 && now_ms - native_since_ms >= kNativeTitleSettleMs;
}
// Either rule (the guest's title load may start).
inline bool GuestTitleLoadReady(double now_ms, double first_tick_ms, bool at_title, double title_since_ms, double native_since_ms) noexcept {
    return NativeTitleReady(now_ms, at_title, native_since_ms) || TitleReady(now_ms, first_tick_ms, at_title, title_since_ms);
}

// ---- The guest's title screen (title_wait.cpp): the game's own menu shows the session's state on NEW GAME's label.

// The host's name as the game's font can show it: printable ASCII only, at most 16 characters (cut with "..."); anything
// else (empty, non-ASCII: the font may have no glyph) is "the host".
inline std::string SafeHostName(const char* name) {
    std::string out;
    if (!name) return "the host";
    for (const char* p = name; *p; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c < 0x20 || c > 0x7E) return "the host";
        out.push_back(static_cast<char>(c));
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    std::size_t lead = 0;
    while (lead < out.size() && out[lead] == ' ') ++lead;
    out.erase(0, lead);
    if (out.empty()) return "the host";
    if (out.size() > 16) out = out.substr(0, 13) + "...";
    return out;
}

// What the guest's title says, most important first: a version mismatch, our own load of the host's save, the link,
// the transfer, then where the host is. Short: at most 46 characters (the menu item is about that wide).
struct TitleLabelIn {
    std::string host = "the host";   // SafeHostName
    bool connected = false, ever_connected = false;
    bool version_mismatch = false;
    std::string reject;              // round 49 (G11): the host refused the link, in plain words (netstats::RejectTitle, <= 46 chars)
    bool loading = false;            // the guest's own load of the host's save runs (or the game took it)
    bool receiving = false;
    std::uint32_t have = 0, size = 0;
    bool no_reply = false;           // linked for a while without the host's session messages
    bool have_host_state = false;
    stx::HostPhase host_phase = stx::HostPhase::title;
    bool new_game_pending = false;
    bool ngt_invited = false;        // GitHub issue #3: the host's New Game together invite is open (ngt::InviteLabel)
    // GitHub issue #5: her new world is starting with the host's difficulty (no pages: newgame_together_auto=1).
    bool ngt_autostarting = false;
    std::uint8_t ngt_host_step = 0;  // stx::NgtTitleStep of the host's HOST_TITLE (0 none or stale)
    int ngt_host_diff = -1;          // the host's chosen difficulty 0..4 (-1 not chosen yet)
};
// GitHub issue #3 (New Game together): the label while the host's invite is open: "<host> started a New Game: select to join",
// or the shorter "New Game with <host>: select to join" when that would be longer than 46 characters.
inline std::string InviteLabel(const std::string& host) {
    const std::string longer = host + " started a New Game: select to join";
    return longer.size() <= 46 ? longer : "New Game with " + host + ": select to join";
}
// GitHub issue #5: the label while her new world starts with the host's difficulty (no pages for her).
inline std::string AutoStartLabel(const std::string& host) { return "Starting the New Game with " + host; }
// GitHub issue #5: the label while the host walks the title's New Game pages (step = stx::NgtTitleStep, diff 0..4 or -1).
// At most 46 characters for a SafeHostName (16 characters at most) and every difficulty.
inline std::string HostStepLabel(const std::string& host, std::uint8_t step, int diff) {
    const bool known = diff >= 0 && diff <= 4;
    const std::string d = known ? setrules::DifficultyName(diff) : "";
    std::string s;
    switch (static_cast<stx::NgtTitleStep>(step)) {
        case stx::NgtTitleStep::dialog: s = host + " is starting a New Game"; break;
        case stx::NgtTitleStep::difficulty: s = host + " is choosing the difficulty"; break;
        case stx::NgtTitleStep::confirm: s = known ? host + " chose " + d + ": confirming" : host + " is confirming a difficulty"; break;
        case stx::NgtTitleStep::text_size:
            s = known ? host + " chose " + d + "; text size..." : host + " is choosing the text size";
            if (s.size() > 46 && known) s = d + ": " + host + " picks text size";
            break;
        case stx::NgtTitleStep::starting: s = AutoStartLabel(host); break;
        case stx::NgtTitleStep::none: break;
    }
    if (s.size() > 46) s = "New Game: " + host;
    return s;
}
inline std::string TitleLabel(const TitleLabelIn& in) {
    const std::string& h = in.host;
    if (in.version_mismatch) return "Game versions differ: update both games";
    if (!in.connected && !in.reject.empty()) return in.reject;
    if (in.loading) return "Loading " + h + "'s save...";
    if (!in.connected) return (in.ever_connected ? "Reconnecting to " : "Connecting to ") + h + "...";
    if (in.receiving && in.size) {
        const std::uint64_t pct = std::min<std::uint64_t>(100, static_cast<std::uint64_t>(in.have) * 100 / in.size);
        return "Receiving " + h + "'s save: " + std::to_string(pct) + "%";
    }
    if (in.no_reply) return "No reply from " + h + "'s save session";
    if (!in.have_host_state) return "Waiting for " + h + "...";
    if (in.ngt_autostarting) return AutoStartLabel(h);   // GitHub issue #5 (the invite is open during the fade too)
    if (in.ngt_invited) return InviteLabel(h);
    if (in.new_game_pending) return "Waiting for " + h + "'s first save";
    if (in.ngt_host_step != 0 && in.ngt_host_step <= stx::kNgtTitleStepMax && in.host_phase == stx::HostPhase::title)
        return HostStepLabel(h, in.ngt_host_step, in.ngt_host_diff);   // GitHub issue #5
    switch (in.host_phase) {
        case stx::HostPhase::loading: return "Waiting while " + h + " loads the game";
        case stx::HostPhase::world: return "Joining " + h + "'s game...";
        case stx::HostPhase::title: break;
    }
    return "Waiting for " + h + " to start the game";
}

// The title menu's items (lst_title_menu_list, by element name) the waiting guest's title hides with SetVisible: all but
// NEW GAME (it carries the label) and EXIT GAME (the way out), and the three the data source's bools hide already
// (CONTINUE, LOAD GAME: "has a save"; the PS4->PS5 item: its own bool). An item a later game build adds is hidden too.
inline bool TitleItemHidden(const char* name) {
    if (!name || !*name) return false;
    const std::string n = name;
    return n != "itm_new_game" && n != "itm_exit_game_menu" && n != "itm_continue" && n != "itm_load_game" &&
           n != "itm_load_game_PS4_to_PS5";
}

// "The newest save" (a Retry: autosaves only; a late join or "offer now": any slot) as the host's CURRENT world allows:
// only slots written at or after that world's load (world_ft, FILETIME; 0 = not known: every slot), newest first, at
// most three (one that cannot be read is skipped for the next). None: the current world's own slot (the one the host
// loaded, world_slot; "" = not known), when it is still on disk (in `slots`), and *own_slot = true. An older world's
// newer-looking autosave is never offered for the world the host plays now.
struct SlotTime {
    std::string name;
    std::uint64_t time = 0;   // checkpoint.dat's last write (FILETIME)
};
inline std::vector<std::string> NewestCandidates(std::vector<SlotTime> slots, bool autosave_only, std::uint64_t world_ft, const std::string& world_slot,
                                                 bool* own_slot = nullptr) {
    if (own_slot) *own_slot = false;
    std::vector<SlotTime> ok;
    bool world_there = false;
    for (const SlotTime& s : slots) {
        if (!world_slot.empty() && s.name == world_slot) world_there = true;
        if (autosave_only && s.name.compare(0, 8, "autosave") != 0) continue;
        if (s.time >= world_ft) ok.push_back(s);
    }
    std::sort(ok.begin(), ok.end(), [](const SlotTime& a, const SlotTime& b) { return a.time != b.time ? a.time > b.time : a.name < b.name; });
    std::vector<std::string> out;
    for (std::size_t i = 0; i < ok.size() && i < 3; ++i) out.push_back(ok[i].name);
    if (out.empty() && world_there) {
        out.push_back(world_slot);
        if (own_slot) *own_slot = true;
    }
    return out;
}

// ---------------------------------------------------------------- story follow (round 32 D; docs/coop-session.md "Story follow")
// The host's story (story::Summary: done_crc, which an attempt in progress never moves, and the episode) is watched at 1 Hz
// and at each save start. A change arms the trigger; more changes while it is armed are coalesced (the target moves). The
// host never forces a save: the game's own next save (auto or manual) whose story at its start is the target is offered
// (reason 6), at most one per kStoryMinGapMs (a newer matched save replaces one that waits).
inline constexpr double kStoryMinGapMs = 20000;
inline constexpr double kStoryNoSaveMs = 180000;   // armed this long without a matching save: the host is told (no save forced)
inline std::uint32_t StoryKey(std::uint32_t done_crc, int episode) noexcept {
    return done_crc ^ (static_cast<std::uint32_t>(episode & 0xFF) * 0x9E3779B1u);
}
// Round 32 E (design section 7): a linear section's start, end or move (scene_sync's host area tracker) arms the trigger
// whatever the story (StorySectionArm): the game's next save after it is offered at once (no kStoryMinGapMs), so the guest
// follows into the section, and back out of it, by save. A story that goes back to the partner's then does not disarm it.
// Round 38 (G34): `repatriation`, the host's Retry from the game's in-memory checkpoint (no file): the guest loads his newest
// autosave at once (approx) and is teleported to him; the game's next save after the retry is armed the same way (no gap), so
// his mission state as the retry left it reaches her at his next save. Never set by scene_sync's section edges.
// Round 47 (M13 G112): postgame, the host's post-game return after the staff roll (section_content.cpp): armed whatever the story.
// GitHub issue #2 r5 stage 3: cut_resync, the guest's RESYNC after a followed cutscene her copy may have diverged in
// (docs/coop-session.md "Containment and resync"): armed whatever the story at the end of the host's own cutscene, with the
// follow save (story_follow_quicksave=1): his game's own autosave then replaces her world.
enum class SectionArm : std::uint8_t { none = 0, start = 1, end = 2, moved = 3, repatriation = 4, postgame = 5, cut_resync = 6 };
inline const char* SectionArmName(SectionArm a) noexcept {
    return a == SectionArm::start ? "section start" : a == SectionArm::end ? "section end" : a == SectionArm::moved ? "section moved"
         : a == SectionArm::repatriation                                                                          ? "repatriation"
         : a == SectionArm::postgame                                                                              ? "post-game return"
         : a == SectionArm::cut_resync                                                                            ? "cut resync"
                                                                                                                   : "";
}
struct StoryTrigger {
    bool have_base = false;
    std::uint32_t base = 0;     // the story the partner has (the world's start, or the last story offered)
    bool armed = false;
    double armed_ms = 0;
    std::uint32_t target = 0;   // the newest story seen since the arm
    int changes = 0;            // changes coalesced into this arm
    bool snap = false;          // a save started while armed: the story at its start
    std::uint32_t snap_story = 0;
    bool queued = false;        // a matched save waits (the gap, the sender, the partner)
    int q_type = 0, q_index = 0;
    double last_offer_ms = -1e18;
    bool told_no_save = false;
    SectionArm section = SectionArm::none;    // armed by a section edge (round 32 E)
    SectionArm q_section = SectionArm::none;  // the queued save is a section's: no gap
    // Round 39 (M5 G44): the "major" part of the key (the story without the world progress: done_crc, the orders in progress,
    // the episode). An arm whose major part is the partner's (target_major == base_major) is the world progress alone: low
    // priority (StoryLow), its save offered at most once per the larger gap (StoryDue's low_gap_ms).
    std::uint32_t base_major = 0, target_major = 0;
    bool q_low = false;                       // the queued save is a low-priority one
    // Review fix (round 12, GitHub issue #37): the partner's real story before the first order start that was taken back
    // (StorySkipOrderStart): his story back there (he cancelled that order before any follow) is nothing to follow.
    bool have_skip = false;
    std::uint32_t skip_base = 0, skip_base_major = 0;
    // r25 (StoryQuickDue): the newest quick save of the game's own with the armed story, for when no other save of it comes.
    bool quick = false;
    int quick_index = 0;
    double quick_ms = 0;  // since when it waits: from the save itself, again after every other save or cutscene of his (0: not yet)
    std::uint32_t quick_story = 0;
};
enum class StoryEvent : std::uint8_t { none, armed, coalesced, back };
// `major` (round 39, G44): the key without the world progress (the callers that do not split it pass the key itself: never
// low priority).
inline StoryEvent StoryObserve(StoryTrigger& t, double now_ms, std::uint32_t story, std::uint32_t major) noexcept {
    if (!t.have_base) {
        t.have_base = true;
        t.base = story;
        t.base_major = major;
        return StoryEvent::none;
    }
    if (!t.armed) {
        if (story == t.base) return StoryEvent::none;
        if (t.have_skip && story == t.skip_base) {  // review fix: back to her real story (a skipped start cancelled): nothing to follow
            t.base = story;
            t.base_major = major;
            t.have_skip = false;
            return StoryEvent::none;
        }
        t.armed = true;
        t.armed_ms = now_ms;
        t.target = story;
        t.target_major = major;
        t.changes = 1;
        t.snap = false;
        t.quick = false;
        t.told_no_save = false;
        t.section = SectionArm::none;
        return StoryEvent::armed;
    }
    if (story == t.target) return StoryEvent::none;
    if (story == t.base && t.section == SectionArm::none) {   // back where the partner is: nothing to follow
        t.armed = false;
        t.snap = false;
        return StoryEvent::back;
    }
    t.target = story;
    t.target_major = major;
    ++t.changes;
    return StoryEvent::coalesced;
}
inline StoryEvent StoryObserve(StoryTrigger& t, double now_ms, std::uint32_t story) noexcept { return StoryObserve(t, now_ms, story, story); }
// Round 39 (G44): armed by the world progress alone (a standard order's delivery, a level up, a prepper joining, a new network
// area: done_crc, the orders and the episode as the partner has them). Not a section's arm.
inline bool StoryLow(const StoryTrigger& t) noexcept {
    return t.armed && t.section == SectionArm::none && t.target_major == t.base_major;
}
// The partner's story differs after a story-follow load (its GSTATE story_mismatch): armed again on the current story.
inline void StoryRearm(StoryTrigger& t, double now_ms, std::uint32_t story, std::uint32_t major) noexcept {
    t.have_base = true;
    t.base = ~story;
    t.base_major = ~major;   // the partner's story differs: a normal arm, never low priority
    t.armed = false;
    t.have_skip = false;
    StoryObserve(t, now_ms, story, major);
}
inline void StoryRearm(StoryTrigger& t, double now_ms, std::uint32_t story) noexcept { StoryRearm(t, now_ms, story, story); }
// A section edge: armed on the current story (a save that started before it is not the section's: the snap goes).
inline void StorySectionArm(StoryTrigger& t, double now_ms, std::uint32_t story, SectionArm kind, std::uint32_t major) noexcept {
    if (!t.have_base) {
        t.have_base = true;
        t.base = story;
        t.base_major = major;
    }
    if (!t.armed) {
        t.armed = true;
        t.armed_ms = now_ms;
        t.changes = 0;
        t.told_no_save = false;
    }
    t.target = story;
    t.target_major = major;
    ++t.changes;
    t.snap = false;
    t.quick = false;
    t.section = kind;
}
inline void StorySectionArm(StoryTrigger& t, double now_ms, std::uint32_t story, SectionArm kind) noexcept {
    StorySectionArm(t, now_ms, story, kind, story);
}
// A save started (the save system went busy): the story read at that moment (observed first, so a change and its save in
// the same second still arm).
inline StoryEvent StorySaveStarted(StoryTrigger& t, double now_ms, std::uint32_t story, std::uint32_t major) noexcept {
    const StoryEvent e = StoryObserve(t, now_ms, story, major);
    if (t.armed) {
        t.snap = true;
        t.snap_story = story;
    }
    return e;
}
inline StoryEvent StorySaveStarted(StoryTrigger& t, double now_ms, std::uint32_t story) noexcept { return StorySaveStarted(t, now_ms, story, story); }
// A save finished: true when it is the target's (ok, a manual or auto slot, started while armed with the target's story):
// queued, and the partner's story is the target from now on.
inline bool StoryQueue(StoryTrigger& t, int type, int index) noexcept;
inline bool StorySaveFinished(StoryTrigger& t, bool ok, int type, int index) noexcept {
    const bool match = t.armed && t.snap && t.snap_story == t.target && ok && index >= 0;
    t.snap = false;
    if (match && type == 2) t.quick = true, t.quick_ms = 0, t.quick_index = index, t.quick_story = t.target;  // r25: kept for StoryQuickDue
    if (!match || (type != 1 && type != 4)) return false;
    return StoryQueue(t, type, index);
}
// r25 (docs/coop-session.md "His quick save when no other save comes (r25)"; story_follow_quick_s): after a delivery the game writes a
// quick save and, as a rule, its autosave some seconds later, and that one is offered. In the private room no autosave comes and the
// host's follow save has no safe point: the quick save is the only save of the new story, and it was not used (a tester's log: the
// cremation, the guest without the BB until both restarted). It is queued once it has waited `wait_ms` with no save and no cutscene of
// his running (`busy`), and the story is still that save's: the autosave a few seconds after it is the better one. Not for the world progress alone, and not for a section's or a Retry's arm (they name their own save).
inline bool StoryQuickDue(StoryTrigger& t, double now_ms, double wait_ms, bool busy) noexcept {
    if (!t.quick) return false;
    if (!t.armed || t.quick_story != t.target) {
        t.quick = false;
        return false;
    }
    if (wait_ms <= 0 || StoryLow(t) || (t.section != SectionArm::none && t.section != SectionArm::cut_resync)) return false;
    if (busy) {
        t.quick_ms = 0;
        return false;
    }
    if (t.quick_ms <= 0) t.quick_ms = now_ms;
    if (now_ms - t.quick_ms < wait_ms) return false;
    return StoryQueue(t, 2, t.quick_index);
}
// The save in that slot has the target's story: it waits to be offered.
inline bool StoryQueue(StoryTrigger& t, int type, int index) noexcept {
    // A newer save replacing a queued one keeps the queued one's priority: a normal (or a section's) save still waiting is
    // never turned low priority by a world-progress-only arm landing on it, and a section's offer-at-once stays.
    const bool was_normal = t.queued && !t.q_low;
    const SectionArm was_section = t.queued ? t.q_section : SectionArm::none;
    const bool low = StoryLow(t) && !was_normal;
    t.queued = true;
    t.q_type = type;
    t.q_index = index;
    t.q_section = t.section != SectionArm::none ? t.section : was_section;
    t.q_low = low;
    t.section = SectionArm::none;
    t.base = t.target;
    t.base_major = t.target_major;
    t.armed = false;
    t.quick = false;
    t.have_skip = false;  // her world gets his story with this save
    return true;
}
// Round 39 (G44): the world progress's own minimum gap (story_progress_gap_s, default 120 s): a low-priority save is offered
// at most this long after the last story offer of any kind.
inline constexpr double kStoryProgressGapMs = 120000;
// The queued save is offered now: the partner can take it and the gap since the last story offer is over (a section's save:
// at once; a low-priority one: low_gap_ms, never less than kStoryMinGapMs).
inline double StoryGapMs(const StoryTrigger& t, double low_gap_ms) noexcept {
    if (t.q_section != SectionArm::none) return 0;
    return t.q_low && low_gap_ms > kStoryMinGapMs ? low_gap_ms : kStoryMinGapMs;
}
inline bool StoryDue(StoryTrigger& t, double now_ms, bool can_send, double low_gap_ms = kStoryProgressGapMs) noexcept {
    if (!t.queued || !can_send) return false;
    if (now_ms - t.last_offer_ms < StoryGapMs(t, low_gap_ms)) return false;
    t.queued = false;
    t.q_low = false;
    t.last_offer_ms = now_ms;
    return true;
}
// An announced section entry that did not come (scene_sync: the change did not settle within 3 s; SectionEvents.cancelled):
// its start arm goes. The trigger stays armed, as a plain story arm, only when the story itself has moved off the partner's;
// a section-start save queued meanwhile (written during the change, in the open world) is dropped. True: something dropped.
inline bool StorySectionCancel(StoryTrigger& t, std::uint32_t story) noexcept {
    bool dropped = false;
    if (t.queued && t.q_section == SectionArm::start) {
        t.queued = false;
        t.q_section = SectionArm::none;
        dropped = true;
    }
    if (t.armed && t.section == SectionArm::start) {
        t.section = SectionArm::none;
        dropped = true;
        if (story == t.base) {
            t.armed = false;
            t.snap = false;
        }
    }
    return dropped;
}
inline bool StoryNoSave(StoryTrigger& t, double now_ms) noexcept {
    if (!t.armed || t.told_no_save || now_ms - t.armed_ms < kStoryNoSaveMs) return false;
    t.told_no_save = true;
    return true;
}

// ---------------------------------------------------------------- Round 39 (M5 G42): order edges and the host's follow save
// docs/coop-session.md "Order changes and the host's follow save". The story key (StoryKey) also folds the host's orders in
// progress (story::ReadNow's progress ids: main and sub, the mission state "in progress"), so a main or sub order START and
// a FAIL (or cancel: the order leaves the list, done_crc unchanged) arm the trigger like a completion; they coalesce with any
// change already armed and share kStoryMinGapMs. ProgressKey is order-independent (the ids sorted) and 0 for no order.
inline std::uint32_t ProgressKey(const std::uint64_t* ids, int n) noexcept {
    if (!ids || n <= 0) return 0;
    std::uint64_t s[8] = {};
    const int k = n > 8 ? 8 : n;
    for (int i = 0; i < k; ++i) s[i] = ids[i];
    std::sort(s, s + k);
    std::uint32_t h = 2166136261u;  // FNV-1a over the sorted ids' bytes
    for (int i = 0; i < k; ++i)
        for (int b = 0; b < 8; ++b) {
            h ^= static_cast<std::uint8_t>(s[i] >> (8 * b));
            h *= 16777619u;
        }
    return h ? h : 1u;
}
// What changed between two reads of the host's orders: ids that came into progress (started), ids that left it (ended) and
// whether done_crc moved (completed). An ended order with done_crc unchanged is a fail (or a cancel).
struct OrderEdge {
    int started = 0, ended = 0;
    bool completed = false;
    std::uint64_t start_id = 0, end_id = 0;  // the first of each (the log)
};
inline OrderEdge DiffOrders(const std::uint64_t* before, int nb, std::uint32_t done_before, const std::uint64_t* after, int na,
                            std::uint32_t done_after) noexcept {
    OrderEdge e;
    auto has = [](const std::uint64_t* l, int n, std::uint64_t id) {
        for (int i = 0; i < n; ++i)
            if (l && l[i] == id) return true;
        return false;
    };
    for (int i = 0; i < na; ++i)
        if (after && !has(before, nb, after[i]) && e.started++ == 0) e.start_id = after[i];
    for (int i = 0; i < nb; ++i)
        if (before && !has(after, na, before[i]) && e.ended++ == 0) e.end_id = before[i];
    e.completed = done_before != done_after;
    return e;
}
inline bool AnyOrderEdge(const OrderEdge& e) noexcept { return e.started > 0 || e.ended > 0 || e.completed; }
// GitHub issue #37 (session.ini follow_skip_order_start, the host): an order START alone (none ended, none completed) does not
// make the guest load his save: the trigger this probe armed for it (`e` armed, one change, not a section's) is taken back and
// its story becomes the partner's base (her world gets the order with the next follow save another edge arms: a completion, a
// fail, a section, world progress; another start alone is skipped too; the D2 mirror starts his main order in her world
// meanwhile, a sub or standard order is not in her world until then). Review fix (round 12): his story back at her real one
// (he cancelled the skipped order first) is nothing to follow (have_skip). Before, his order accept asked his game for a follow save and her load of it was a black screen and
// a rollback, with her pack replaced by his. True: taken back (the caller logs it).
inline bool OrderStartOnly(const OrderEdge& e) noexcept { return e.started > 0 && e.ended == 0 && !e.completed; }
inline bool StorySkipOrderStart(StoryTrigger& t, StoryEvent e, const OrderEdge& oe) noexcept {
    if (e != StoryEvent::armed || !t.armed || t.changes != 1 || t.section != SectionArm::none || !OrderStartOnly(oe)) return false;
    if (!t.have_skip) t.have_skip = true, t.skip_base = t.base, t.skip_base_major = t.base_major;
    t.armed = false;
    t.snap = false;
    t.base = t.target;
    t.base_major = t.target_major;
    return true;
}
inline const char* OrderEdgeName(const OrderEdge& e) noexcept {
    if (e.completed) return e.started ? "completed (and another started)" : "completed";
    if (e.started && e.ended) return "changed (one started, one ended)";
    if (e.started) return "started";
    if (e.ended) return "failed or cancelled";
    return "none";
}

// The host's follow save (story_follow_quicksave=1, the default; the user's decision in docs/coop-roadmap.md "Decisions for
// you" 4): right after an order edge, at the host's next safe point, the mod asks the host's game for its OWN autosave (the
// request the mission scripts post at their checkpoints: DSCreateSaveGame type 4, save_guard.cpp FollowSave), so the guest
// follows within seconds instead of at his next save. Never a save file of ours: the game's processor decides, writes it and
// may refuse it (its refusal reasons: enemy territory and combat, no-save areas, the autosave cooldown, ...). The safe point
// (FollowSaveBlock): no cutscene, menu, terminal, private room, radio call, boss fight, result screen, Game Over, Knot Space,
// faint, load or area change, not riding, driving or hanging on the rope, no save of the game's own pending or running; then the game's own rules.
inline const char* FollowSaveBlock(std::uint64_t gs, bool gs_ok, bool loading, bool carried, bool driving, bool on_rope = false) noexcept {
    if (!gs_ok) return "no game state";
    if (roomoutfit::CutsceneState(gs)) return (gs & roomoutfit::kGsMovie) ? "Movie" : (gs & roomoutfit::kGsInGameCut) ? "InGameCutscene" : "Cutscene";
    struct Bit {
        int bit;
        const char* name;
    };
    static constexpr Bit kBits[] = {
        {0, "TerminalOperation"}, {1, "TerminalOperationSimple"}, {2, "PauseMenu"}, {3, "PrivateRoom"}, {4, "BaggageSelect"},
        {5, "HandcuffDevice"},    {7, "WeaponSelector"},          {8, "Subspace"},  {9, "KnotSpace"},   {10, "StrideAreaEvent"},
        {11, "Result"},           {12, "FastTravel"},             {13, "GameOver"}, {14, "Faint"},      {15, "BossBattle"},
        {16, "AfterBeatBoss"},    {17, "Annihilation"},           {20, "InGameActing"}, {21, "RelocateBaggage"}, {22, "Loading"},
        {23, "HeartmanRoom"},     {24, "Renovation"},             {25, "Onsen"},    {26, "Setup"},      {27, "CallingRadio"},
        {28, "SystemPause"},      {29, "AreaChanging"},           {30, "DirectIntoPrivateRoom"}, {34, "HiggsFight"}, {39, "StayPrivateRoom"},
        {42, "PlayerDied"},
        {51, "MemoriesOfCliff"},  {52, "EndingStaffRoll"},   // round 47 (M13 G112): the ending's memories and staff roll
    };
    for (const Bit& b : kBits)
        if (gs & (1ull << b.bit)) return b.name;
    if (loading) return "Loading";
    if (carried) return "riding";
    if (driving) return "driving";
    if (on_rope) return "hanging on the rope";
    return nullptr;
}
inline constexpr double kFollowSaveSettleMs = 3000;   // after the edge: the game's own save may come first, a flicker goes back
inline constexpr double kFollowSaveCleanMs = 2000;    // the safe point held this long
inline constexpr double kFollowSaveRetryMs = 10000;   // after the game refused, or a request of ours wrote nothing that matched
inline constexpr double kFollowSaveMaxMs = 300000;    // then given up: the host's next own save carries it (as before)
inline constexpr double kFollowSaveGapMs = kStoryMinGapMs;  // between two requests of ours
// GitHub issue #2 r5 stage 3: the guest's RESYNC is armed this long after the host's own cutscene ended (a chain's links come
// back to back: its last one's end), never while one plays.
inline constexpr double kCutResyncQuietMs = 3000;
struct FollowSave {
    bool pending = false;       // an order edge waits for its save
    double edge_ms = 0;         // the first edge of this wait (later edges coalesce)
    int edges = 0;
    double clean_since = 0;     // the safe point since (0: blocked)
    double next_try_ms = 0;     // not before (a refusal's retry)
    double posted_ms = 0;       // a request of ours is in the game's hands (0: none)
    bool posted_busy = false;   // ... and the game's save system went busy with it
    double last_post_ms = -1e18;
    int posts = 0, refusals = 0;
};
enum class FollowSaveStep : std::uint8_t { idle, wait, post, done, give_up };
inline const char* FollowSaveStepName(FollowSaveStep s) noexcept {
    switch (s) {
        case FollowSaveStep::idle: return "idle";
        case FollowSaveStep::wait: return "wait";
        case FollowSaveStep::post: return "post";
        case FollowSaveStep::done: return "done";
        case FollowSaveStep::give_up: return "give up";
    }
    return "?";
}
// An order edge (with the switch on and a partner linked): the wait starts, or a running one takes it (coalesced).
inline void FollowSaveEdge(FollowSave& f, double now_ms) noexcept {
    ++f.edges;
    if (f.pending) return;
    f.pending = true;
    f.edge_ms = now_ms;
    f.edges = 1;
    f.clean_since = 0;
    f.next_try_ms = 0;
    f.posted_ms = 0;
    f.posted_busy = false;
}
// The caller's answer to `post`: accepted (the game's holder took it) or refused (try again after kFollowSaveRetryMs).
inline void FollowSavePosted(FollowSave& f, double now_ms, bool accepted) noexcept {
    if (accepted) {
        f.posted_ms = now_ms;
        f.posted_busy = false;
        f.last_post_ms = now_ms;
        ++f.posts;
    } else {
        f.next_try_ms = now_ms + kFollowSaveRetryMs;
        ++f.refusals;
    }
}
// Each tick while pending. `armed`: the story trigger still waits for a save of the new story (false: a save matched,
// the game's own or ours, or the story went back: done). `linked`: a partner is linked (else nothing to follow: give up).
// `save_busy`: a save is pending or running in the game. `block`: FollowSaveBlock's reason (nullptr: safe).
inline FollowSaveStep FollowSaveTick(FollowSave& f, double now_ms, bool armed, bool linked, bool save_busy, const char* block) noexcept {
    if (!f.pending) return FollowSaveStep::idle;
    if (!armed || !linked || now_ms - f.edge_ms > kFollowSaveMaxMs) {
        f.pending = false;
        f.posted_ms = 0;   // ours (if any) is over with the wait (the gap since it stays: last_post_ms)
        f.posted_busy = false;
        return !armed ? FollowSaveStep::done : FollowSaveStep::give_up;
    }
    if (f.posted_ms > 0) {   // ours is in the game's hands: it ends with the trigger (a matching save) or the save going idle
        if (save_busy) {
            f.posted_busy = true;
            return FollowSaveStep::wait;
        }
        if (!f.posted_busy && now_ms - f.posted_ms < kFollowSaveCleanMs) return FollowSaveStep::wait;   // not taken up yet
        f.posted_ms = 0;
        f.posted_busy = false;
        f.next_try_ms = now_ms + kFollowSaveRetryMs;   // it wrote nothing that matched (or was dropped): later again
        return FollowSaveStep::wait;
    }
    if (save_busy) {   // the game's own save runs: it may be the one (the trigger then disarms)
        f.clean_since = 0;
        return FollowSaveStep::wait;
    }
    if (block) {
        f.clean_since = 0;
        return FollowSaveStep::wait;
    }
    if (f.clean_since <= 0) f.clean_since = now_ms;
    if (now_ms - f.edge_ms < kFollowSaveSettleMs || now_ms - f.clean_since < kFollowSaveCleanMs) return FollowSaveStep::wait;
    if (now_ms < f.next_try_ms || now_ms - f.last_post_ms < kFollowSaveGapMs) return FollowSaveStep::wait;
    return FollowSaveStep::post;
}
// The guest's banner while the host's story follow waits for his save (ORD1 kFlagFollowWait).
inline std::string FollowWaitBanner(const std::string& host) { return "Waiting for " + host + " to save: you follow their story then"; }

// ---------------------------------------------------------------- Round 38 (G34): the host's Retry, the guest's repatriation
// The host's Retry (0x14362D750 index -2: the game's in-memory checkpoint, no file) is offered as his newest autosave (approx,
// reason retry). Once that load reaches her world, the guest is teleported to the host's post-retry position: only after the
// host's STATE says he is in the world again (his own checkpoint load may outlast hers) and his pose is known, at the earliest
// kRepatTpDelayMs after her load; at kRepatTpMaxMs without his world: to his last known position (`late`), else none.
inline constexpr double kRepatTpDelayMs = 2000;
inline constexpr double kRepatTpMaxMs = 60000;
enum class RepatTp : std::uint8_t { wait, go, late, give_up };
inline RepatTp RepatriationTpStep(double now_ms, double tp_at_ms, double tp_until_ms, bool host_in_world, bool host_pos) noexcept {
    if (now_ms < tp_at_ms) return RepatTp::wait;
    if (host_in_world && host_pos) return RepatTp::go;
    if (now_ms < tp_until_ms) return RepatTp::wait;
    return host_pos ? RepatTp::late : RepatTp::give_up;
}
inline const char* RepatTpName(RepatTp t) noexcept {
    return t == RepatTp::go ? "go" : t == RepatTp::late ? "late" : t == RepatTp::give_up ? "give up" : "wait";
}

// Round 39 (M5 G43): the guest's own game in a fight. The game's own "in danger" query 0x14339DF50 (what its save refusal
// reasons test as bit 1 and its fast-travel refusal as code 5) reads two bytes its danger manager [0x147BF83C0] refreshes
// every update (0x142E19FB0): +0x60F "combat" (from three inputs not decoded further: Sam's status +0x3A0 below 1000, his
// status flag +4 0x4000, the state 1..3 of the manager [0x147BF9A48]) and +0x60E a BT catcher (the catcher manager
// [0x147BEE060] holds an active one). The game refuses a save and fast travel while either is set. Bits for StoryFollowBlock:
inline constexpr std::uint8_t kStoryCombat = 1, kStoryCatcher = 2;
// The guest's gate for a story-follow load (in the world only): the first reason its game is not in a clean state, or
// nullptr. A cutscene first (roomoutfit::CutsceneState: the playable private room is not one, it is "PrivateRoom"), then
// the DSGameState flags (current | requested) that a load must not cut into, a load or setup, a ride or a drive, a fight.
// Round 39 (G43): also BaggageSelect 4, RelocateBaggage 21, HeartmanRoom 23, Renovation 24, Onsen 25, CallingRadio 27,
// DirectIntoPrivateRoom 30, HiggsFight 34, driving a shared vehicle and the game's own combat / BT catcher flags.
inline const char* StoryFollowBlock(std::uint64_t gs, bool gs_ok, bool loading, bool carried, bool driving = false,
                                    std::uint8_t combat = 0) noexcept {
    if (!gs_ok) return "no game state";
    if (roomoutfit::CutsceneState(gs)) return (gs & roomoutfit::kGsMovie) ? "Movie" : (gs & roomoutfit::kGsInGameCut) ? "InGameCutscene" : "Cutscene";
    struct Bit {
        int bit;
        const char* name;
    };
    static constexpr Bit kBits[] = {
        {13, "GameOver"},   {14, "Faint"},       {17, "Annihilation"},     {15, "BossBattle"},       {16, "AfterBeatBoss"},
        {10, "StrideAreaEvent"}, {11, "Result"},  {12, "FastTravel"},       {29, "AreaChanging"},     {22, "Loading"},
        {26, "Setup"},      {28, "SystemPause"}, {20, "InGameActing"},     {8, "Subspace"},          {9, "KnotSpace"},
        {0, "TerminalOperation"}, {1, "TerminalOperationSimple"}, {2, "PauseMenu"}, {3, "PrivateRoom"}, {39, "StayPrivateRoom"},
        {5, "HandcuffDevice"},   // the cuff menu (the pad's START; run 20261128-145520)
        {30, "DirectIntoPrivateRoom"}, {23, "HeartmanRoom"}, {24, "Renovation"}, {25, "Onsen"}, {27, "CallingRadio"},
        {4, "BaggageSelect"}, {21, "RelocateBaggage"}, {34, "HiggsFight"},   // round 39 (G43)
    };
    for (const Bit& b : kBits)
        if (gs & (1ull << b.bit)) return b.name;
    if (loading) return "Loading";
    if (carried) return "riding";
    if (driving) return "driving";
    if (combat & kStoryCombat) return "combat";
    if (combat & kStoryCatcher) return "BT catcher";
    return nullptr;
}
// The hard never-cut-into set: the first reason, or nullptr. Without the game state nothing is known (no cutscene check is
// possible): never loaded then. A cutscene; the states that end in the game's own load or retry (KnotSpace 9, FastTravel 12,
// GameOver 13, Faint 14, Annihilation 17); a load, a setup or an area change (22, 26, 29); LoadOrSetup. Also what holds a
// load while she is down (rescue::rules::StoryLoadWhileDown: the Seam alone does not).
inline const char* StoryCapHardBlock(std::uint64_t gs, bool gs_ok, bool loading) noexcept {
    if (!gs_ok) return "no game state";
    if (roomoutfit::CutsceneState(gs)) return (gs & roomoutfit::kGsMovie) ? "Movie" : (gs & roomoutfit::kGsInGameCut) ? "InGameCutscene" : "Cutscene";
    struct Bit {
        int bit;
        const char* name;
    };
    static constexpr Bit kBits[] = {
        {13, "GameOver"}, {14, "Faint"}, {17, "Annihilation"}, {12, "FastTravel"}, {9, "KnotSpace"}, {29, "AreaChanging"}, {22, "Loading"}, {26, "Setup"},
    };
    for (const Bit& b : kBits)
        if (gs & (1ull << b.bit)) return b.name;
    if (loading) return "Loading";
    return nullptr;
}
// The never-cut-into set, for the cap (story_follow_wait_s) and for the re-check just before the load call after a cap: the
// hard set, then (round 39, G43) what a cap load must not cut into either and that she leaves by herself: a boss fight and its
// end (BossBattle 15, AfterBeatBoss 16, HiggsFight 34), the result screen (11), a terminal (0, 1), the pause menu (2), the
// private room (3, 30, 39), the cuff menu (5), a ride as a passenger or a drive. These hold the cap load until they end; a
// fight in the open world, a radio call, the baggage menus and the onsen hold only the clean gate (a 10 s countdown first).
inline const char* StoryCapBlock(std::uint64_t gs, bool gs_ok, bool loading, bool carried = false, bool driving = false) noexcept {
    if (const char* hard = StoryCapHardBlock(gs, gs_ok, loading)) return hard;
    struct Bit {
        int bit;
        const char* name;
    };
    static constexpr Bit kBits[] = {
        {15, "BossBattle"}, {16, "AfterBeatBoss"}, {34, "HiggsFight"}, {11, "Result"}, {0, "TerminalOperation"}, {1, "TerminalOperationSimple"},
        {2, "PauseMenu"},   {3, "PrivateRoom"},    {30, "DirectIntoPrivateRoom"}, {39, "StayPrivateRoom"}, {5, "HandcuffDevice"},
    };
    for (const Bit& b : kBits)
        if (gs & (1ull << b.bit)) return b.name;
    if (carried) return "riding";
    if (driving) return "driving";
    return nullptr;
}

// Round 24 (r24, docs/coop-session.md "Her boss state after the host's boss (r24)"; boss_end_follow=1): the game's mission result flow
// clears BossBattle 15 and AfterBeatBoss 16 (read in ds.exe). On the guest the lock refuses the completion of the fight's order (it counts
// on the host's game) and they stay up (a tester's log): she cannot move or open a menu (the game's own lock, from 16), and the host's
// save, whose load ends them, waits for them, past the cap too. They stop holding the gate, the cap and the re-check before the load call
// only when her boss is beaten, its order was refused and the save was made after the host completed that order (BossEndHeld); a fight
// that runs, a second phase and anything not known hold as before.
inline constexpr std::uint64_t kGsBoss = 1ull << 15, kGsBeatBoss = 1ull << 16, kGsHiggs = 1ull << 34;
inline constexpr double kBossEndSettleMs = 5000;  // a tester's log: her ending scene began 31 ms after the refusal
struct BossEndTrack {
    std::uint64_t bits = 0;         // 15 / 16 at the last step
    std::uint32_t world = 0;        // her world then
    std::uint32_t base = 0;         // the lock's refused completions seen so far
    std::uint64_t id = 0;           // the order refused since AfterBeatBoss came up (0: none)
    double refused_ms = 0;
};
// Each guest tick. `refusals` / `refused_id`: storylock::SuccessRefusals. A refusal counts for the boss state it came in: a new
// state (15 or 16 from none, 15 again, 16 gone while 15 stays: a next phase) or a new world starts over. Only with 16 up: an order refused
// while her boss still fights says nothing about the fight's end. True: one was stamped now.
inline bool BossEndStep(BossEndTrack& t, double now_ms, std::uint64_t gs, std::uint32_t world, std::uint32_t refusals, std::uint64_t refused_id) noexcept {
    const std::uint64_t bits = gs & (kGsBoss | kGsBeatBoss);
    const bool rose = bits && (!t.bits || ((bits & kGsBoss) && !(t.bits & kGsBoss)) || ((bits & kGsBoss) && (t.bits & kGsBeatBoss) && !(bits & kGsBeatBoss)));
    const bool fresh = !bits || rose || world != t.world;
    t.bits = bits;
    t.world = world;
    if (fresh) {
        t.base = refusals;
        t.id = 0;
        t.refused_ms = 0;
        return false;
    }
    if (refusals == t.base) return false;
    t.base = refusals;
    if (!(bits & kGsBeatBoss) || !refused_id || refused_id == t.id) return false;  // the game asks again for the same order: the first one counts
    t.id = refused_id;
    t.refused_ms = now_ms;
    return true;
}
// The host's orders as her ORD1s told them, one entry per done crc of his (it moves with every completion; a save's STORY carries the
// one it was made with): which of his stories have an order completed. Fed each tick, so his completion (named for 30 s only) and the
// story he had while he still fought are known when a save waits a minute later.
struct HostOrderBook {
    static constexpr int kEntries = 8, kIds = 12;
    struct Entry {
        std::uint32_t crc = 0;
        std::uint32_t open[kIds] = {};   // in progress at some time with this crc, and not named completed since
        std::uint32_t done[kIds] = {};   // named completed
        int n_open = 0, n_done = 0;
        bool full = false;               // the last list was full: it may leave an order out
    };
    Entry e[kEntries];
    int n = 0;
    static bool Has(const std::uint32_t* a, int k, std::uint32_t id) noexcept {
        for (int i = 0; i < k; ++i)
            if (a[i] == id) return true;
        return false;
    }
    static void Add(std::uint32_t* a, int& k, std::uint32_t id) noexcept {
        if (Has(a, k, id)) return;
        if (k == kIds) {   // the oldest goes
            for (int i = 1; i < k; ++i) a[i - 1] = a[i];
            --k;
        }
        a[k++] = id;
    }
    static void Remove(std::uint32_t* a, int& k, std::uint32_t id) noexcept {
        int w = 0;
        for (int i = 0; i < k; ++i)
            if (a[i] != id) a[w++] = a[i];
        k = w;
    }
    void Note(std::uint32_t crc, const std::uint32_t* open, int n_open, bool full, const std::uint32_t* done, int n_done) noexcept {
        if (!n || e[n - 1].crc != crc) {
            if (n == kEntries) {
                for (int i = 1; i < n; ++i) e[i - 1] = e[i];
                --n;
            }
            e[n] = Entry{};
            e[n++].crc = crc;
        }
        Entry& x = e[n - 1];
        x.full = full;
        for (int i = 0; i < n_open; ++i) {   // in progress again (his Retry) wins over a completion still named
            Remove(x.done, x.n_done, open[i]);
            Add(x.open, x.n_open, open[i]);
        }
        for (int i = 0; i < n_done; ++i) {
            if (Has(open, n_open, done[i])) continue;
            Remove(x.open, x.n_open, done[i]);
            Add(x.done, x.n_done, done[i]);
        }
    }
};
enum class HostOrder : std::uint8_t { unknown, open, completed };
// Order `id` in the host's story now, and (`save`) in his story with `save_crc` (its last entry; unknown: never seen). An order that left
// his list with no completion named and the same crc did not count (failed): still open.
inline HostOrder HostOrderAt(const HostOrderBook& b, std::uint64_t id, std::uint32_t save_crc, HostOrder* save) noexcept {
    HostOrder now = HostOrder::unknown;
    if (save) *save = HostOrder::unknown;
    if (!id || id > 0xFFFFFFFFull) return now;
    const std::uint32_t k = static_cast<std::uint32_t>(id);
    for (int i = 0; i < b.n; ++i) {
        const HostOrderBook::Entry& x = b.e[i];
        if (HostOrderBook::Has(x.done, x.n_done, k)) now = HostOrder::completed;
        else if (HostOrderBook::Has(x.open, x.n_open, k)) now = HostOrder::open;
        else if (!x.full) now = HostOrder::completed;   // hers is in progress (BossEndHeld), so his was too: gone with a new crc
        if (save && x.crc == save_crc) *save = now;
    }
    return now;
}
struct BossEndIn {
    double now_ms = 0;
    HostOrder host = HostOrder::unknown;  // the refused order in his story now (unknown too without a fresh ORD1)
    bool hers_known = false;       // her own story is read
    bool hers_has = false;         // ... and the refused order (main or sub) is still in progress in it
    int her_main = 0, her_sub = 0;
    bool save_known = false;       // the waiting save's STORY is here
    HostOrder save = HostOrder::unknown;  // the refused order in the story that save was made with
    int save_main = 0, save_sub = 0;
    bool host_waits = false;       // his fresh ORD1: a newer story of his still waits for its save or for its way to her
};
inline bool BossEndSaveAhead(const BossEndIn& in) noexcept {
    return in.save_main >= in.her_main && in.save_sub >= in.her_sub && in.save_main + in.save_sub > in.her_main + in.her_sub;
}
// Why her boss state still holds the host's save; nullptr: it no longer does.
inline const char* BossEndHeld(const BossEndTrack& t, const BossEndIn& in) noexcept {
    if (!(t.bits & kGsBeatBoss)) return "her own boss is not beaten";
    if (!t.id) return "no order of hers was refused since her boss was beaten";
    if (in.now_ms - t.refused_ms < kBossEndSettleMs) return "her order was refused under 5 s ago (its ending scene may come)";
    if (in.host == HostOrder::unknown) return "the host's orders are not known";
    if (in.host == HostOrder::open) return "the host still has this order in progress";
    if (!in.hers_known || !in.hers_has) return "the refused order is not in progress here";
    if (!in.save_known) return "the story of the host's save is not known";
    if (in.save != HostOrder::completed) return "the host's save is from before he completed this order";
    if (!BossEndSaveAhead(in)) return "the host's save is not ahead of her story";
    return nullptr;
}
// The waiting save is from before the fight's end (it came while she fought) and keeps his newer one from being sent (one transfer at a
// time; the first run of two-games-boss-end): given up, so that the newer one comes. Also when it is ahead of her story by another order
// (review: it would put her back before a boss he has beaten). Only when all but the save says her fight is over and the host tells that
// a newer story waits.
inline bool BossEndStale(const BossEndTrack& t, const BossEndIn& in) noexcept {
    if (!in.host_waits || !in.save_known || BossEndHeld(t, in) == nullptr) return false;
    BossEndIn good = in;
    good.save = HostOrder::completed;
    good.save_main = in.her_main + 1, good.save_sub = in.her_sub;
    return BossEndHeld(t, good) == nullptr;
}
// The game state the gate sees once BossEndHeld says nullptr: without 15 and 16 (and HiggsFight 34 only when 16 says he is beaten).
inline std::uint64_t BossEndGs(std::uint64_t gs) noexcept { return gs & ~(kGsBoss | kGsBeatBoss | ((gs & kGsBeatBoss) ? kGsHiggs : 0ull)); }
// Load now: clean for kStoryCleanMs and the banner up for kStoryBannerMs; or past the cap (story_follow_wait_s) unless a
// cutscene or a load runs (those are never cut into: the caller passes StoryCapBlock != nullptr as `cutscene`).
// Round 39 (G43): with `count_since` (the caller's countdown start, 0 = none) a cap load comes only after a 10 s countdown
// (the guest's banner counts it down): past the cap, the first tick without a cap block starts it (`countdown`), a cap block
// stops it (back to 0: it starts again once the block ends), and the load (`load_cap`) comes when it ran out. Past the cap the
// clean gate no longer loads by itself: every load then has its countdown. Without `count_since`: the cap loads at once.
inline constexpr double kStoryCleanMs = 3000;
inline constexpr double kStoryBannerMs = 5000;
inline constexpr double kStoryCapCountdownMs = 10000;
enum class StoryGate : std::uint8_t { wait, load, load_cap, countdown };
inline StoryGate StoryFollowGate(double now_ms, double since_ms, double clean_since_ms, double cap_ms, bool cutscene, bool loading,
                                 double* count_since = nullptr) noexcept {
    const bool past = now_ms - since_ms >= cap_ms;
    if (!past || !count_since) {
        if (count_since) *count_since = 0;
        if (clean_since_ms > 0 && now_ms - clean_since_ms >= kStoryCleanMs && now_ms - since_ms >= kStoryBannerMs) return StoryGate::load;
    }
    if (!past) return StoryGate::wait;
    if (cutscene || loading) {
        if (count_since) *count_since = 0;
        return StoryGate::wait;
    }
    if (!count_since) return StoryGate::load_cap;
    if (*count_since <= 0) {
        *count_since = now_ms;
        return StoryGate::countdown;
    }
    return now_ms - *count_since >= kStoryCapCountdownMs ? StoryGate::load_cap : StoryGate::countdown;
}
// The countdown's seconds left (rounded up, at least 1 while it runs) and the guest's banner.
inline int StoryCountdownLeft(double now_ms, double count_since) noexcept {
    if (count_since <= 0) return 0;
    const double left = kStoryCapCountdownMs - (now_ms - count_since);
    if (left <= 0) return 1;
    const int s = static_cast<int>((left + 999.0) / 1000.0);
    return s < 1 ? 1 : s;
}
inline std::string StoryCountdownBanner(const std::string& host, int secs) {
    return "Syncing story with " + host + " in " + std::to_string(secs) + " s: their save loads then";
}

// Round 38 (G32, docs/coop-session.md "The guest's Game Over"): an in-world load request 0x14362D750 on the guest. Her
// Game Over Continue, the Game Over manager's checkpoint Retry, the Load page and a mission retry never load a save of her
// own copy: the request is swallowed and the host's newest save she has loads instead (one that waits for her first, else
// the one she is in), then she is teleported to him. The game's own follow-up inside a load and any caller not known pass.
enum class GuestReqCaller : std::uint8_t { retry, cont, load, mission_retry, test_retry, follow_up, other };
enum class GuestReqAct : std::uint8_t {
    pass,     // the game's own request goes on (the mod's own load call, the title, a follow-up, a caller not known)
    swallow,  // a load of the host's save is already on its way: the request is dropped
    pending,  // the host's save that waits for her (received, not loaded yet) is loaded instead
    current,  // the host's save she is in is loaded again instead
    none,     // no host save to load: the game's own request goes on (logged)
};
struct GuestReqIn {
    bool own = false;        // the mod's own load call (CallPauseLoad) is running
    bool in_world = false;   // a game session (not the title)
    GuestReqCaller caller = GuestReqCaller::other;
    bool load_busy = false;  // the guest's load state machine is not idle (a host save is being loaded)
    bool pending = false;    // a received host save waits (ready, not taken)
    int current_slot = -1;   // the host save the world came from (manualsaveN), -1 none
};
inline GuestReqAct DecideGuestReq(const GuestReqIn& in) noexcept {
    if (in.own || !in.in_world) return GuestReqAct::pass;
    if (in.caller == GuestReqCaller::follow_up || in.caller == GuestReqCaller::other) return GuestReqAct::pass;
    if (in.load_busy) return GuestReqAct::swallow;
    if (in.pending) return GuestReqAct::pending;
    if (in.current_slot >= 0) return GuestReqAct::current;
    return GuestReqAct::none;
}
inline const char* GuestReqCallerName(GuestReqCaller c) noexcept {
    switch (c) {
        case GuestReqCaller::retry: return "Retry";
        case GuestReqCaller::cont: return "Continue";
        case GuestReqCaller::load: return "Load";
        case GuestReqCaller::mission_retry: return "mission retry";
        case GuestReqCaller::test_retry: return "TEST: retry";
        case GuestReqCaller::follow_up: return "the load's follow-up";
        case GuestReqCaller::other: return "caller not known";
    }
    return "?";
}
inline const char* GuestReqActName(GuestReqAct a) noexcept {
    switch (a) {
        case GuestReqAct::pass: return "pass";
        case GuestReqAct::swallow: return "swallow";
        case GuestReqAct::pending: return "pending";
        case GuestReqAct::current: return "current";
        case GuestReqAct::none: return "none";
    }
    return "?";
}
// The game's own quick-save slot folders in the guest's co-op folder: quicksave<N>, N = 0..999 without leading zeros (as
// the game names them). Only their files are removed (the post-load quick save the no-save bit does not cover).
inline bool IsQuickSaveDirName(const wchar_t* n) noexcept {
    if (!n) return false;
    const wchar_t* k = L"quicksave";
    int i = 0;
    for (; k[i]; ++i)
        if (n[i] != k[i]) return false;
    const wchar_t* d = n + i;
    int digits = 0;
    for (; d[digits]; ++digits)
        if (d[digits] < L'0' || d[digits] > L'9') return false;
    if (digits < 1 || digits > 3) return false;
    return !(digits > 1 && d[0] == L'0');
}

// ---- GitHub issue #3: New Game together (newgame_together.cpp; docs/coop-session.md "New Game together").
// When the host starts a New Game the guest starts her own in her sandbox; whoever decides the birthday page first is held on
// the game's own decided panel until the partner is there too. Stages: stx::NgtStage (save_xfer.hpp).
namespace ngt {
inline constexpr double kFreshMs = 10000;      // a partner's stage counts this long after its last NGT message (heartbeat 2 s)
inline constexpr double kHeartbeatMs = 2000;   // stages 1..4 are sent again this often
inline constexpr double kStaleMs = 20000;      // a held page goes on when nothing came from the partner for this long
inline constexpr double kLinkDownMs = 20000;   // ... or the link has been down this long
inline constexpr double kPageAliveMs = 1000;   // the birthday page's update seen this recently: a release from it can be made

// Hold my decided birthday page? Only while the partner is still on her way to her own (stage 1 title pages, 2 loading, 3
// prompts) and said so within kFreshMs, the link is up, and the release path is proved (the page's own update runs).
// Stage 0 (never started), 4 / 5 (already there), 6 (declined) and 7 (passed without a hold): never held.
inline bool ShouldHold(std::uint8_t partner_stage, double partner_msg_age_ms, bool link_up, bool page_alive) noexcept {
    return link_up && page_alive && partner_stage >= 1 && partner_stage <= 3 && partner_msg_age_ms < kFreshMs;
}

enum class Release : std::uint8_t { hold, together, partner_passed, declined, aborted, link, stale, timeout };
inline const char* ReleaseName(Release r) noexcept {
    switch (r) {
        case Release::hold: return "held";
        case Release::together: return "together";
        case Release::partner_passed: return "alone: the partner's opening started without a birthday page";
        case Release::declined: return "alone: the partner declined or left the New Game";
        case Release::aborted: return "alone: the New Game together was cancelled";
        case Release::link: return "alone: the link has been down for 20 s";
        case Release::stale: return "alone: no word from the partner for 20 s";
        case Release::timeout: return "alone: the partner did not finish within newgame_together_wait_s";
    }
    return "?";
}
// A held birthday page goes on: together on the partner's stage 4 / 5; alone on her stage 7, 0 or 6, an ABORT, a link down
// kLinkDownMs, no message for kStaleMs, or after wait_s.
inline Release ReleaseNow(double held_ms, int wait_s, std::uint8_t partner_stage, double link_down_ms, double partner_msg_age_ms,
                          bool aborted) noexcept {
    if (partner_stage == 4 || partner_stage == 5) return Release::together;
    if (partner_stage == 7) return Release::partner_passed;
    if (aborted) return Release::aborted;
    if (partner_stage == 6 || partner_stage == 0) return Release::declined;
    if (link_down_ms >= kLinkDownMs) return Release::link;
    if (partner_msg_age_ms >= kStaleMs) return Release::stale;
    if (held_ms >= wait_s * 1000.0) return Release::timeout;
    return Release::hold;
}

// The guest adopts the host's first save without a load (newgame_together_adopt=1 only): the same New Game together, both
// pages went on together, her world not reloaded since the co-start, the host's story crc known and equal to hers, she is
// in the world and playable, and the host allowed it (FIRST_SAVE flags). Anything false: the save is loaded as always.
struct AdoptIn {
    bool key = false;                 // newgame_together_adopt=1 here
    bool host_allows = false;         // FIRST_SAVE kNgtFlagAdopt for this load counter
    bool same_id = false;             // co-started for this ng_id
    bool released_together = false;
    bool world_unchanged = false;     // LocalWorldSerial as at the co-start
    std::uint32_t host_story_crc = 0, my_story_crc = 0;   // 0 unknown
    bool in_world_playable = false;
};
inline bool Adopt(const AdoptIn& a) noexcept {
    return a.key && a.host_allows && a.same_id && a.released_together && a.world_unchanged && a.host_story_crc != 0 &&
           a.host_story_crc == a.my_story_crc && a.in_world_playable;
}

// GitHub issue #5: where the host is in the title's New Game pages, from the title menu's panels (each tag's visible byte), the
// open dialog's kind (title state +0x83: 1 / 3 "start a new game?", 2 the difficulty's confirm; 4, 5, 7, 9, 10, 11 are other
// dialogs) and the start type (+0x130: 1 once the text-size accept ran, 0xFF after Init, 0 Continue). The text-size panel wins over
// the difficulty panel (the confirm's OK hides one and shows the other in the same call).
inline stx::NgtTitleStep TitleStep(bool menu_vis, bool diff_vis, bool text_vis, bool dialog_vis, std::uint8_t kind,
                                   std::uint8_t start_type) noexcept {
    (void)menu_vis;
    if (start_type == 1) return stx::NgtTitleStep::starting;
    if (text_vis) return stx::NgtTitleStep::text_size;
    if (diff_vis && dialog_vis && kind == 2) return stx::NgtTitleStep::confirm;
    if (diff_vis) return stx::NgtTitleStep::difficulty;
    if (dialog_vis && (kind == 1 || kind == 3)) return stx::NgtTitleStep::dialog;
    return stx::NgtTitleStep::none;
}

// GitHub issue #5: the guest's new world starts at the INVITE with the host's difficulty, without her pages, when the INVITE
// carries his difficulty (a v1.0.2 host's does not), newgame_together_auto=1, the start's byte checks passed, her title page
// shows the plain title with our label, and it has not run for this invite yet. Anything false: the v1.0.2 dialog path.
struct AutoStartIn {
    bool invite_has_diff = false;
    int diff = -1;
    bool key = false;            // newgame_together_auto
    bool sites_ok = false;       // title_wait's kAutoSites
    int plain_title = 0;         // title_wait PlainTitle: 1 the plain title
    bool label_on = false;       // our label is in the title page
    bool done_for_id = false;    // the auto-start (or the dialog) already ran for this invite
};
inline bool AutoStart(const AutoStartIn& a) noexcept {
    return a.invite_has_diff && a.diff >= 0 && a.diff <= 4 && a.key && a.sites_ok && a.plain_title == 1 && a.label_on && !a.done_for_id;
}
inline constexpr double kAutoClaimMs = 10000;   // after her auto-start the invite stays hers this long (H_flow / the ticket)
inline constexpr double kAutoWaitMs = 5000;     // the "starting" label holds this long before the "select to join" fallback
inline constexpr double kHostTitleRepeatMs = 5000;   // HOST_TITLE repeated this often while the host is on a page
inline constexpr unsigned kHostTitleQuietAfter = 3;  // ... but not past this many to a partner that never sent NGT on this link
}  // namespace ngt

}  // namespace st::coop::rules
