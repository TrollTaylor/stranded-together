// GitHub issue #1, the self view's load rules (native/mod/self_load_rules.hpp): keep a load across a player change, the
// stall detector, the failure count and the new-world reset. No game.
#include <cstdint>
#include <cstdio>

#include "self_load_rules.hpp"

using namespace st::selfload;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

void TestKeys() {
    static_assert(kDefaultKeepLoad, "self_keep_load defaults on");
    static_assert(kDefaultLoadTries == 3 && kDefaultStallMs == 4000, "the issue #1 defaults");
    CHECK(ClampTries(0) == 1 && ClampTries(-5) == 1 && ClampTries(1) == 1 && ClampTries(3) == 3 && ClampTries(10) == 10);
    CHECK(ClampTries(11) == 10 && ClampTries(1000) == 10);
    CHECK(ClampStallMs(0) == 0 && ClampStallMs(-1) == 0 && ClampStallMs(1500) == 1500 && ClampStallMs(20000) == 20000);
    CHECK(ClampStallMs(60000) == kMaxStallMs);
}

void TestPlayerChanged() {
    // the user's session: the first spawn still loading when the player changed A -> B: kept (the old code tore it down)
    CHECK(PlayerChanged(true, false, true, true) == OnChange::keep);
    CHECK(PlayerChanged(true, false, true, false) == OnChange::teardown);  // self_keep_load=0: the old teardown
    // a live body belongs to the old player or world: it goes, whatever the key says
    CHECK(PlayerChanged(false, true, true, true) == OnChange::teardown);
    CHECK(PlayerChanged(false, true, true, false) == OnChange::teardown);
    // an idle slot with a spawner left pending: torn down as before
    CHECK(PlayerChanged(false, false, true, true) == OnChange::teardown);
    // nothing in the slot: nothing to do
    CHECK(PlayerChanged(false, false, false, true) == OnChange::none);
    CHECK(PlayerChanged(false, false, false, false) == OnChange::none);
}

void TestStall() {
    // the stuck respawn of the user's log: box prio -7, object set
    CHECK(ResidentAtStart(true, -7, 0x2D6F8161C80ull));
    CHECK(!ResidentAtStart(true, 7, 0));               // a fresh load (prio 7, no object)
    CHECK(!ResidentAtStart(true, -7, 0));              // no object: not resident
    CHECK(!ResidentAtStart(true, 0, 0x1000));          // prio 0: not resident
    CHECK(!ResidentAtStart(false, -7, 0x2D6F8161C80ull));  // unreadable: keeps the 20 s timeout
    CHECK(!StallDue(true, 4000, 2020));   // the slowest healthy resident load seen (2.02 s)
    CHECK(!StallDue(true, 4000, 4000));   // exactly the limit: not yet
    CHECK(StallDue(true, 4000, 4001));
    CHECK(!StallDue(false, 4000, 19000));  // a fresh load: only the 20 s timeout
    CHECK(!StallDue(true, 0, 19000));      // body_stall_ms=0: off
    CHECK(StallDue(true, 1500, 1600));     // the test's 1.5 s (below the 2.53 s rescue minimum)
    CHECK(RetryDelayMs(true) == kRetryAfterStallMs && kRetryAfterStallMs < 1000);
    CHECK(RetryDelayMs(false) == 10000);
}

// GitHub issue #33: body_load_fast (the user's v1.0.6 Local tests: 25.7-26.7 s and 8.2-8.6 s from the load's end to the body)
void TestLoadFast() {
    static_assert(kDefaultLoadFast, "body_load_fast defaults on (hidden run 20261209-232611)");
    // the spawn waits for the load to end, only with the key on, and at most kMaxLoadWaitMs
    CHECK(SpawnWaitsForLoad(true, true, 16562, 16562));
    CHECK(SpawnWaitsForLoad(true, true, 16562, 21889));
    CHECK(!SpawnWaitsForLoad(true, false, 16562, 21890));  // the load is over: spawn
    CHECK(!SpawnWaitsForLoad(false, true, 16562, 16562));  // key off: the v1.0.6 spawn during the load
    CHECK(!SpawnWaitsForLoad(true, true, 0, kMaxLoadWaitMs + 1));  // a load state that never ends no longer holds it
    // the resident stall: prepper resident at 18.578 (2 s after its start), never finished
    CHECK(!ResidentStallDue(true, 0, 4000, 30000));          // not seen resident: the plain 20 s timeout only
    CHECK(!ResidentStallDue(true, 18578, 4000, 22578));      // exactly the limit: not yet
    CHECK(ResidentStallDue(true, 18578, 4000, 22579));       // 4 s after resident: stuck (the user's ran to 36.578)
    CHECK(!ResidentStallDue(false, 18578, 4000, 36578));     // key off: the v1.0.6 20 s timeout
    CHECK(!ResidentStallDue(true, 18578, 0, 36578));         // body_stall_ms=0: off
    // the retry waits
    CHECK(RetryDelayMs(true, false, true) == kRetryAfterStallMs && RetryDelayMs(true, true, false) == kRetryAfterStallMs);
    CHECK(RetryDelayMs(false, true, true) == kRetryAfterGoneMs && kRetryAfterGoneMs < 1000);
    CHECK(RetryDelayMs(false, true, false) == kRetryAfterFailMs);   // key off: the 10 s after "entity gone" as before
    CHECK(RetryDelayMs(false, false, true) == kRetryAfterFailMs);   // a timeout or a cancel still waits 10 s
    CHECK(RetryDelayMs(false, false, false) == RetryDelayMs(false));
}

void TestFailures() {
    FailCount c;
    CHECK(!CountFailure(c, 16, 3) && c.n == 1 && c.body == 16);  // 1 of 3: tried again
    CHECK(!CountFailure(c, 16, 3) && c.n == 2);
    CHECK(CountFailure(c, 16, 3) && c.n == 3);  // the third: refused
    // another body starts its own count
    CHECK(!CountFailure(c, 3, 3) && c.n == 1 && c.body == 3);
    Forget(c);
    CHECK(c.n == 0 && c.body == -1);
    // body_load_tries=1: the old behaviour, refused on the first failure (0 reads as 1)
    CHECK(CountFailure(c, 16, 1));
    Forget(c);
    CHECK(CountFailure(c, 16, 0));
    // the count saturates instead of wrapping
    Forget(c);
    for (int i = 0; i < 300; ++i) CountFailure(c, 16, 10);
    CHECK(c.n == 255);
}

void TestNewWorld() {
    CHECK(!NewWorld(0, 5000));          // a player all along
    CHECK(!NewWorld(124360, 124438));   // the A -> null -> B swap of the user's load (78 ms)
    CHECK(!NewWorld(132266, 132328));   // the same-pointer blip (62 ms)
    CHECK(!NewWorld(1000, 1999));
    CHECK(NewWorld(1000, 2000));        // 1 s without a player
    CHECK(NewWorld(5000, 60000));       // the title and back
    // a load failure's refusal is forgotten, a Validate refusal stays
    const std::uint32_t refused = (1u << 16) | (1u << 3);
    CHECK(RefusedAfterNewWorld(refused, 1u << 16) == (1u << 3));
    CHECK(RefusedAfterNewWorld(refused, 0) == refused);
    CHECK(RefusedAfterNewWorld(0, 1u << 16) == 0);
}
}  // namespace

// The refusal bits past 32 ids (2026-12-08: body_table.cpp has ids 17-86 now): BodyBits holds 256.
void TestBodyBits() {
    BodyBits b;
    CHECK(!b.Any() && !b.Has(0) && !b.Has(86) && !b.Has(255));
    b.Set(3);
    b.Set(64);
    b.Set(86);
    b.Set(255);
    CHECK(b.Any() && b.Has(3) && b.Has(64) && b.Has(86) && b.Has(255) && !b.Has(63) && !b.Has(65) && !b.Has(87));
    BodyBits t;
    t.Set(86);
    t.Set(255);
    const BodyBits r = RefusedAfterNewWorld(b, t);
    CHECK(r.Has(3) && r.Has(64) && !r.Has(86) && !r.Has(255));
    b.Clear(3);
    b.Clear(64);
    CHECK(!b.Has(3) && !b.Has(64) && b.Has(86));
    CHECK(!RefusedAfterNewWorld(t, t).Any());
}

int main() {
    TestKeys();
    TestPlayerChanged();
    TestStall();
    TestLoadFast();
    TestFailures();
    TestNewWorld();
    TestBodyBits();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
