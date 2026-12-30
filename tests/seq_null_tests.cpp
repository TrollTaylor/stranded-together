// The null-clip guard's pure part (native/mod/seq_null_rules.hpp) on made-up tracks and poses.
#include <cstdio>
#include <vector>

#include "seq_null_rules.hpp"

namespace {
using namespace st::seqnull;

int g_failed = 0;
void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

struct Fake {
    float joints[3 * 12] = {};
    float channels[4] = {};
    std::uint32_t flags = 0;
    int pushed = 0;
} g_level;

void Push(void* pose) {
    ++g_level.pushed;
    At<void*>(pose, 0x38) = &g_level;
}
void Top(void* levels, Level* out, int) {
    auto* f = static_cast<Fake*>(levels);
    out->joints = f->joints;
    out->channels = f->channels;
    out->flags = &f->flags;
}
}  // namespace

int main() {
    alignas(16) unsigned char track[0x20] = {}, pose[0x40] = {};
    int clip = 0;
    Check(NoClip(track) && !NoClip(nullptr), "a track without a clip");
    At<void*>(track, 0) = &clip;
    Check(!NoClip(track), "a track with a clip");

    Check(SampleNoClip(pose, &Push, &Top) == -1 && g_level.pushed == 0, "no skeleton: the original's -1, nothing pushed");

    // a header with 2 joints and its reference pose 0x28 behind the offset field
    std::vector<unsigned char> head(0x18 + 0x28 + 3 * 0x30, 0);
    At<std::uint16_t>(head.data(), 0x10) = 2;
    At<std::uint32_t>(head.data(), 0x18) = 0x28;
    for (int i = 0; i < 36; ++i) At<float>(head.data(), 0x40 + 4u * i) = 1.0f + i;
    At<void*>(pose, 8) = &clip;
    At<void*>(pose, 0x10) = head.data();
    Check(SampleNoClip(pose, &Push, &Top) == 1 && g_level.pushed == 1, "one level pushed");
    Check(g_level.joints[0] == 1.0f && g_level.joints[23] == 24.0f && g_level.joints[24] == 0.0f, "the reference pose, its 2 joints only");
    Check(g_level.flags == 0x18u, "the level is marked set");

    At<std::uint32_t>(head.data(), 0x18) = 0;
    g_level.flags = 0;
    Check(SampleNoClip(pose, &Push, &Top) == 1 && g_level.pushed == 2 && g_level.flags == 0, "no reference pose: the level is still pushed");

    At<float>(track, 0x10) = 1.5f;
    float seen = -1;
    const int r = AtSpeedZero(track, [&] { return seen = At<float>(track, 0x10), 7; });
    Check(r == 7 && seen == 0.0f && At<float>(track, 0x10) == 1.5f, "speed 0 inside the call, put back after it");
    std::printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
