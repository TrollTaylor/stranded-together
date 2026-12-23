// The further players' gear, the pure part (extra_gear.cpp; docs/coop-session.md "More than two players"): who of them is drawn with
// how much, which of a frame's items that is, and what it may cost. tests/extra_gear_rules_tests.cpp.
#pragma once
#include <cstdint>

#include "players_rules.hpp"
#include "pose_wire.hpp"

namespace st::xgear {

// ---------------------------------------------------------------- who, and how much
inline constexpr unsigned kGearPlayers = 2;  // at most this many further players carry anything on this screen
enum class Tier : std::uint8_t { none, pack, full };  // nothing, the backpack alone, the backpack and all that hangs on her

inline const char* TierText(Tier t) { return t == Tier::full ? "everything" : t == Tier::pack ? "backpack only" : "nothing"; }

// Everything within 30 m, the backpack alone within 60 m; what is drawn is kept 5 m longer.
inline constexpr double kFullM = 30, kPackM = 60, kKeepM = 5;
inline Tier TierOf(double dist_m, Tier now) {
    if (dist_m <= kFullM + (now == Tier::full ? kKeepM : 0)) return Tier::full;
    if (dist_m <= kPackM + (now != Tier::none ? kKeepM : 0)) return Tier::pack;
    return Tier::none;
}

// The most the nearest and the second nearest get at a budget level (Budget below).
inline constexpr int kTopLevel = 3;
inline Tier LevelCap(int level, unsigned rank) {
    if (rank >= kGearPlayers) return Tier::none;
    if (rank == 0) return level >= 2 ? Tier::full : Tier::pack;
    return level >= 3 ? Tier::full : level >= 1 ? Tier::pack : Tier::none;
}

struct Near {
    bool body = false;  // her body is live here
    double dist_m = 0;  // from our Sam
};

// The nearest two, by player number. One of them keeps her place until another is kKeepM nearer, and what a player gets changes only
// when it stayed changed for a second: two players who walk about each other must not load and drop props all the time.
class Tiers {
public:
    static constexpr double kHoldMs = 1000;

    void Step(const Near (&in)[players::kMaxPlayers], int level, double now_ms) {
        // the two
        bool hold[players::kMaxPlayers] = {};
        unsigned rank_of[kGearPlayers] = {};  // 0: nobody
        for (unsigned& r : rank_of) {
            for (unsigned p = 1; p < players::kMaxPlayers; ++p) {
                if (!in[p].body || hold[p] || TierOf(in[p].dist_m, p_[p].tier) == Tier::none) continue;
                if (!r || in[p].dist_m - Bonus(p) < in[r].dist_m - Bonus(r)) r = p;
            }
            if (r) hold[r] = true;
        }
        // the nearer of the two first (it changes places with the same margin)
        if (rank_of[1]) {
            const double a = in[rank_of[0]].dist_m - (first_ == rank_of[0] ? kKeepM : 0), b = in[rank_of[1]].dist_m - (first_ == rank_of[1] ? kKeepM : 0);
            if (b < a) {
                const unsigned t = rank_of[0];
                rank_of[0] = rank_of[1], rank_of[1] = t;
            }
        }
        first_ = rank_of[0];
        // Who gets less goes first, so there are never more than two at once.
        for (int pass = 0; pass < 2; ++pass)
            for (unsigned p = 1; p < players::kMaxPlayers; ++p) {
                One& o = p_[p];
                o.hold = hold[p];
                if (!in[p].body) {  // her props went with her body
                    o = One{};
                    continue;
                }
                Tier want = Tier::none;
                for (unsigned r = 0; r < kGearPlayers; ++r)
                    if (rank_of[r] == p) {
                        want = TierOf(in[p].dist_m, o.tier);
                        if (want > LevelCap(level, r)) want = LevelCap(level, r);
                    }
                if ((want < o.tier) != (pass == 0)) continue;
                if (want == o.tier) {
                    o.since_ms = -1;
                    continue;
                }
                if (o.since_ms < 0 || o.want != want) o.want = want, o.since_ms = now_ms;
                if (now_ms - o.since_ms < kHoldMs || (o.tier == Tier::none && Drawn() >= kGearPlayers)) continue;
                o.tier = want;
                o.since_ms = -1;
            }
    }
    Tier Of(unsigned p) const { return p < players::kMaxPlayers ? p_[p].tier : Tier::none; }
    unsigned Drawn() const {
        unsigned n = 0;
        for (const One& o : p_) n += o.tier != Tier::none;
        return n;
    }

private:
    struct One {
        Tier tier = Tier::none, want = Tier::none;
        double since_ms = -1;
        bool hold = false;
    };
    double Bonus(unsigned p) const { return p_[p].hold ? kKeepM : 0; }
    One p_[players::kMaxPlayers];
    unsigned first_ = 0;
};

// ---------------------------------------------------------------- what of it
inline constexpr unsigned kMaxProps = 24;  // props of one player

// The items of a frame that are drawn, as the list realbody::PublishGear takes: in the frame's order, an item others hang on in it
// even when it has no prop itself, the parents renumbered.
struct Plan {
    unsigned n = 0;                                // entries
    unsigned props = 0;                            // of them drawn
    unsigned left_out = 0;                         // could be drawn, but over kMaxProps
    std::uint8_t item[wire::kMaxGearItems] = {};   // the frame's item
    std::int8_t parent[wire::kMaxGearItems] = {};  // an earlier entry, -1: the item's own joint
    bool draw[wire::kMaxGearItems] = {};           // by entry
};

// The order things are given up in when there are too many: what hangs loose on her first, the backpack last.
inline unsigned Rank(const wire::GearFrame& f, unsigned i) {
    if (f.items[i].kind == wire::GearKind::backpack) return 0;
    if (f.items[i].kind == wire::GearKind::cargo) return 1;
    for (unsigned k = i, n = 0; k < f.count && n < wire::kMaxGearItems; k = f.items[k].parent, ++n)
        if (f.items[k].kind == wire::GearKind::backpack) return 2;
    return 3;
}

// can[i]: this game has something to draw item i with.
inline Plan MakePlan(const wire::GearFrame& f, Tier tier, const bool (&can)[wire::kMaxGearItems]) {
    Plan out;
    if (tier == Tier::none) return out;
    const unsigned count = f.count < wire::kMaxGearItems ? f.count : wire::kMaxGearItems;
    bool draw[wire::kMaxGearItems] = {}, keep[wire::kMaxGearItems] = {};
    for (unsigned rank = 0; rank < (tier == Tier::full ? 4u : 1u); ++rank)
        for (unsigned i = 0; i < count; ++i) {
            if (!can[i] || Rank(f, i) != rank) continue;
            // (DecodeGear refuses a parent that is not an earlier item; an item with one would hang nowhere)
            bool ok = true;
            for (unsigned k = i; f.items[k].parent != wire::kGearNoParent; k = f.items[k].parent)
                if (f.items[k].parent >= k) {
                    ok = false;
                    break;
                }
            if (!ok) continue;
            if (out.props >= kMaxProps) {
                ++out.left_out;
                continue;
            }
            ++out.props;
            draw[i] = true;
            for (unsigned k = i;; k = f.items[k].parent) {
                keep[k] = true;
                if (f.items[k].parent == wire::kGearNoParent) break;
            }
        }
    std::int8_t at[wire::kMaxGearItems] = {};
    for (unsigned i = 0; i < count; ++i) {
        if (!keep[i]) continue;
        const std::uint8_t up = f.items[i].parent;
        out.item[out.n] = static_cast<std::uint8_t>(i);
        out.parent[out.n] = up == wire::kGearNoParent ? std::int8_t{-1} : at[up];
        out.draw[out.n] = draw[i];
        at[i] = static_cast<std::int8_t>(out.n++);
    }
    return out;
}

// ---------------------------------------------------------------- what it may cost
// The module's own time in a frame, as the mean of two seconds. Over kOverUs the next level down is taken (LevelCap); a level comes
// back when the cost stayed under kUnderUs for half a minute, and each time that was wrong the wait doubles. Frames that load or
// remove a prop are not counted: they are rare and long.
class Budget {
public:
    static constexpr double kWindowMs = 2000, kOverUs = 500, kUnderUs = 250, kFirstWaitMs = 30000, kLongestWaitMs = 480000;
    static constexpr unsigned kFewest = 20;  // frames a window needs to say anything

    void Add(double us) {
        if (us < 0) return;
        sum_ += us, ++n_;
        if (us > max_) max_ = us;
    }
    // True: the level changed.
    bool Step(double now_ms) {
        if (start_ < 0) start_ = now_ms;
        if (now_ms - start_ < kWindowMs) return false;
        start_ = now_ms;
        const unsigned n = n_;
        const double mean = n ? sum_ / n : 0;
        sum_ = 0, n_ = 0;
        if (n < kFewest) return false;
        mean_ = mean;
        if (mean > kOverUs) {
            low_since_ = -1;
            if (level_ == 0) return false;
            if (raised_ms_ >= 0 && now_ms - raised_ms_ < 60000) wait_ = wait_ * 2 < kLongestWaitMs ? wait_ * 2 : kLongestWaitMs;
            raised_ms_ = -1;
            --level_;
            return true;
        }
        if (level_ >= kTopLevel || mean > kUnderUs) {
            low_since_ = -1;
            return false;
        }
        if (low_since_ < 0) low_since_ = now_ms;
        if (now_ms - low_since_ < wait_) return false;
        low_since_ = -1;
        raised_ms_ = now_ms;
        ++level_;
        return true;
    }
    int level() const { return level_; }
    double mean_us() const { return mean_; }  // the last full window
    double TakeMaxUs() {                       // since the last call
        const double m = max_;
        max_ = 0;
        return m;
    }

private:
    int level_ = kTopLevel;
    double start_ = -1, sum_ = 0, max_ = 0, mean_ = 0, low_since_ = -1, raised_ms_ = -1, wait_ = kFirstWaitMs;
    unsigned n_ = 0;
};

}  // namespace st::xgear
