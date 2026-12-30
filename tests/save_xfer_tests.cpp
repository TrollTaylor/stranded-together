// STX1 (native/mod/save_xfer.*), the host-held save's transfer: SHA-256 known answers, every decoder rejection,
// the sender and receiver state machines against each other (resume, supersede, SHA mismatch retries, version
// refusal, disk errors), checkpoint.dat validation, the guest paths, the link's burst cap, and the Windows wrappers
// (read-only reader, sandbox writer, part store) on temporary folders. Never a real save.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "coop_rules.hpp"
#include "save_xfer.hpp"
#include "story_rules.hpp"
#include "stcoop/link_protocol.hpp"

using namespace st::stx;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        ++g_checks;                                                      \
        if (!(c)) {                                                      \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
            ++g_fail;                                                    \
        }                                                                \
    } while (0)

using Bytes = std::vector<std::uint8_t>;

// A checkpoint.dat as the game writes it: 3 x 8-byte decimal sizes, [Slot] ini, PNG, data (magic + payload).
Bytes MakeCheckpoint(std::size_t payload = 3000, std::uint8_t seed = 7, const char* time = "63865424165000000") {
    std::string ini = "[Slot]\r\nTitle                           = Order 79\r\nSubTitle                        = Auto Save\r\n"
                      "ModificationTime                = ";
    ini += time;
    ini += "\r\n";
    Bytes png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 1, 2, 3, 4};
    Bytes data = {0x1D, 0x1E, 0x39, 0xC0};
    for (std::size_t i = 0; i < payload; ++i) data.push_back(static_cast<std::uint8_t>((i * 31 + seed) & 0xFF));
    Bytes out(24, 0);
    const auto put = [&](std::size_t at, std::size_t v) {
        const std::string s = std::to_string(v);
        std::memcpy(out.data() + at, s.data(), s.size());
    };
    put(0, ini.size());
    put(8, png.size());
    put(16, data.size());
    out.insert(out.end(), ini.begin(), ini.end());
    out.insert(out.end(), png.begin(), png.end());
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

GameVersion Version(const char* build = "dsq 179/4027081", std::uint32_t ver = 67, std::uint32_t flags = 0) {
    GameVersion v;
    SetBuild(v, build);
    v.savegame_version = ver;
    v.save_flags = flags;
    return v;
}

Offer MakeOffer(std::uint32_t load_counter, const char* slot = "manualsave0", Reason reason = Reason::title_continue) {
    Offer o;
    o.load_counter = load_counter;
    o.slot_type = 0xF;
    o.slot_index = -1;
    SetSlotName(o, slot);
    o.reason = reason;
    o.version = Version();
    return o;
}

// A one-way pipe of encoded messages, decoded on arrival (as the link's channel 4 would hand them over).
template <class From>
std::vector<Bytes> Drain(From& from, unsigned limit = 100000) {
    std::vector<Bytes> out;
    std::uint8_t buf[kMaxMessage];
    while (limit--) {
        const std::size_t n = from.Build(buf, sizeof(buf));
        if (!n) break;
        out.emplace_back(buf, buf + n);
        from.Advance();
    }
    return out;
}

template <class To>
void Deliver(To& to, const std::vector<Bytes>& msgs) {
    for (const Bytes& b : msgs) {
        Message m;
        if (Decode(b.data(), b.size(), m)) to.OnMessage(m);
    }
}

Kind KindOf(const Bytes& b) {
    Message m;
    return Decode(b.data(), b.size(), m) ? m.h.kind : static_cast<Kind>(0);
}

// ---- SHA-256 ----------------------------------------------------------------------------------------------------
void TestSha256() {
    CHECK(ShaHex(Sha256Of("", 0)) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(ShaHex(Sha256Of("abc", 3)) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const char* two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(ShaHex(Sha256Of(two, std::strlen(two))) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    const char* four = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    CHECK(ShaHex(Sha256Of(four, std::strlen(four))) == "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
    // One million 'a', fed in odd pieces (the block boundary paths).
    Sha256Ctx c;
    const std::string piece(997, 'a');
    std::size_t left = 1000000;
    while (left) {
        const std::size_t n = left < piece.size() ? left : piece.size();
        c.Update(piece.data(), n);
        left -= n;
    }
    CHECK(ShaHex(c.Final()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    // 55 / 56 / 64 bytes: the padding edges.
    const std::string a55(55, 'a'), a56(56, 'a'), a64(64, 'a');
    CHECK(ShaHex(Sha256Of(a55.data(), 55)) == "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    CHECK(ShaHex(Sha256Of(a56.data(), 56)) == "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
    CHECK(ShaHex(Sha256Of(a64.data(), 64)) == "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
    CHECK(ShaIsZero(Sha256{}) && !ShaIsZero(Sha256Of("", 0)));
}

// ---- Wire ----------------------------------------------------------------------------------------------------------
void TestRoundTrips() {
    std::uint8_t buf[kMaxMessage];
    Message m;
    State s;
    s.phase = HostPhase::loading;
    s.load_counter = 7;
    s.current_save_sha = Sha256Of("x", 1);
    s.offer_xfer_id = 3;
    s.version = Version();
    s.new_game_pending = true;
    std::size_t n = EncodeState(s, buf, sizeof(buf));
    CHECK(n == kHeaderSize + kStateBody && n == 82);
    CHECK(Decode(buf, n, m) && m.h.kind == Kind::state && m.h.xfer_id == 0 && m.state.phase == HostPhase::loading && m.state.load_counter == 7 &&
          m.state.current_save_sha == s.current_save_sha && m.state.offer_xfer_id == 3 && SameVersion(m.state.version, s.version) &&
          m.state.new_game_pending);

    GState g;
    g.phase = GuestPhase::receiving;
    g.loaded_load_counter = 2;
    g.loaded_sha = Sha256Of("y", 1);
    g.have_bytes = 5000;
    g.refuse_reason = 3;
    n = EncodeGState(g, buf, sizeof(buf));
    CHECK(n == kHeaderSize + kGStateBody && n == 51);
    CHECK(Decode(buf, n, m) && m.h.kind == Kind::gstate && m.gstate.phase == GuestPhase::receiving && m.gstate.have_bytes == 5000 &&
          m.gstate.refuse_reason == 3 && m.gstate.loaded_sha == g.loaded_sha);

    Offer o = MakeOffer(9, "autosave18", Reason::in_world_load);
    o.slot_index = -2;
    o.approx = true;
    o.size = 1762768;
    o.sha = Sha256Of("z", 1);
    n = EncodeOffer(42, o, buf, sizeof(buf));
    CHECK(n == kHeaderSize + kOfferBody && n == 108);
    CHECK(Decode(buf, n, m) && m.h.kind == Kind::offer && m.h.xfer_id == 42 && m.offer.load_counter == 9 && m.offer.slot_index == -2 &&
          std::strcmp(m.offer.slot_name, "autosave18") == 0 && m.offer.size == 1762768 && m.offer.approx &&
          m.offer.reason == Reason::in_world_load && SameVersion(m.offer.version, o.version) && m.offer.sha == o.sha);

    Want w;
    w.next_offset = 4000;
    w.sha = o.sha;
    n = EncodeWant(42, w, buf, sizeof(buf));
    CHECK(n == 44 && Decode(buf, n, m) && m.h.kind == Kind::want && m.want.next_offset == 4000 && m.want.sha == o.sha);

    std::uint8_t data[kMaxChunk];
    for (std::size_t i = 0; i < sizeof(data); ++i) data[i] = static_cast<std::uint8_t>(i);
    n = EncodeChunk(42, 1000, data, kMaxChunk, buf, sizeof(buf));
    CHECK(n == kHeaderSize + kChunkHead + kMaxChunk && n <= kMaxMessage && n <= stcoop::link::kMaxReliableMessage);
    CHECK(Decode(buf, n, m) && m.h.kind == Kind::chunk && m.chunk.offset == 1000 && m.chunk.len == kMaxChunk &&
          std::memcmp(m.chunk.data, data, kMaxChunk) == 0);

    End e;
    e.size = 1762768;
    e.sha = o.sha;
    n = EncodeEnd(42, e, buf, sizeof(buf));
    CHECK(n == 44 && Decode(buf, n, m) && m.h.kind == Kind::end && m.end.size == 1762768 && m.end.sha == o.sha);

    Result r;
    r.ok = false;
    r.code = ResultCode::load_failed;
    n = EncodeResult(42, r, buf, sizeof(buf));
    CHECK(n == 11 && Decode(buf, n, m) && m.h.kind == Kind::result && !m.result.ok && m.result.code == ResultCode::load_failed);
    n = EncodeAbort(42, AbortCode::superseded, buf, sizeof(buf));
    CHECK(n == 10 && Decode(buf, n, m) && m.h.kind == Kind::abort && m.abort.code == AbortCode::superseded);

    // GitHub issue #5: HOST_TITLE (op 5): stage 1 only, reason = the title step 0..5, story_crc = the difficulty with its flag.
    {
        Ngt ht;
        ht.op = NgtOp::host_title;
        ht.ng_id = 1;
        ht.stage = 1;
        ht.flags = kNgtFlagDifficulty;
        ht.story_crc = 3;
        for (std::uint8_t step = 0; step <= kNgtTitleStepMax; ++step) {
            ht.reason = step;
            n = EncodeNgt(ht, buf, sizeof(buf));
            CHECK(n == 24 && buf[8] == 5 && Decode(buf, n, m) && m.ngt.op == NgtOp::host_title && m.ngt.reason == step && m.ngt.stage == 1 &&
                  m.ngt.flags == kNgtFlagDifficulty && m.ngt.story_crc == 3 && m.ngt.ng_id == 1);
        }
        // a v1.0.2 peer's decode rule (op 1..4) refuses it: it is dropped there, nothing else changes
        const auto old_rule_takes = [](const std::uint8_t* p) { return p[8] >= 1 && p[8] <= 4; };
        CHECK(!old_rule_takes(buf));
        Ngt bad = ht;
        bad.reason = kNgtTitleStepMax + 1;
        CHECK(EncodeNgt(bad, buf, sizeof(buf)) == 0);
        for (std::uint8_t st = 0; st <= kNgtStageMax; ++st) {
            bad = ht;
            bad.reason = 2;
            bad.stage = st;
            CHECK((EncodeNgt(bad, buf, sizeof(buf)) != 0) == (st == 1));
        }
        ht.reason = 2;
        n = EncodeNgt(ht, buf, sizeof(buf));
        Bytes b(buf, buf + n);
        b[14] = 6;   // reason (the step) 6: refused
        CHECK(!Decode(b.data(), b.size(), m));
        b[14] = 2;
        b[13] = 2;   // stage 2: refused for HOST_TITLE
        CHECK(!Decode(b.data(), b.size(), m));
        CHECK(std::strcmp(NgtOpName(NgtOp::host_title), "HOST_TITLE") == 0 && std::strcmp(NgtTitleStepName(4), "text size") == 0 &&
              std::strcmp(NgtTitleStepName(6), "?") == 0);
        // INVITE with the difficulty flag: the v1.0.2 fields are unchanged, the difficulty rides in story_crc
        Ngt iv;
        iv.op = NgtOp::invite;
        iv.ng_id = 7;
        iv.stage = static_cast<std::uint8_t>(NgtStage::loading);
        iv.load_counter = 12;
        iv.flags = kNgtFlagDifficulty;
        iv.story_crc = 3;
        n = EncodeNgt(iv, buf, sizeof(buf));
        CHECK(n == 24 && old_rule_takes(buf) && Decode(buf, n, m) && m.ngt.op == NgtOp::invite && m.ngt.ng_id == 7 && m.ngt.stage == 2 &&
              m.ngt.load_counter == 12 && m.ngt.flags == kNgtFlagDifficulty && m.ngt.story_crc == 3 && m.ngt.reason == 0);
    }

    // GitHub issue #3: NGT (kind 10), xfer_id 0, every op and stage.
    {
        Ngt ng;
        ng.op = NgtOp::first_save;
        ng.ng_id = 3;
        ng.stage = 5;
        ng.reason = 9;
        ng.load_counter = 0x01020304u;
        ng.flags = kNgtFlagAdopt;
        ng.story_crc = 0xCAFEF00Du;
        n = EncodeNgt(ng, buf, sizeof(buf));
        CHECK(n == kHeaderSize + kNgtBody && n == 24 && Decode(buf, n, m) && m.h.kind == Kind::ngt && m.h.xfer_id == 0 && m.h.flags == 0 &&
              m.ngt.op == NgtOp::first_save && m.ngt.ng_id == 3 && m.ngt.stage == 5 && m.ngt.reason == 9 && m.ngt.load_counter == 0x01020304u &&
              m.ngt.flags == kNgtFlagAdopt && m.ngt.story_crc == 0xCAFEF00Du);
        CHECK(std::strcmp(KindName(Kind::ngt), "NGT") == 0 && std::strcmp(NgtOpName(NgtOp::invite), "INVITE") == 0 &&
              std::strcmp(NgtStageName(4), "held") == 0 && std::strcmp(NgtStageName(7), "passed") == 0 && std::strcmp(NgtStageName(8), "?") == 0);
        for (std::uint8_t op = 1; op <= 4; ++op)
            for (std::uint8_t st = 0; st <= kNgtStageMax; ++st) {
                Ngt x = ng;
                x.op = static_cast<NgtOp>(op);
                x.stage = st;
                const std::size_t k = EncodeNgt(x, buf, sizeof(buf));
                CHECK(k == 24 && Decode(buf, k, m) && m.ngt.op == x.op && m.ngt.stage == st);
            }
        Ngt bad = ng;
        bad.stage = 8;
        CHECK(EncodeNgt(bad, buf, sizeof(buf)) == 0);
        bad = ng;
        bad.ng_id = 0;
        CHECK(EncodeNgt(bad, buf, sizeof(buf)) == 0);
        bad = ng;
        bad.op = static_cast<NgtOp>(6);
        CHECK(EncodeNgt(bad, buf, sizeof(buf)) == 0);
        bad.op = static_cast<NgtOp>(0);
        CHECK(EncodeNgt(bad, buf, sizeof(buf)) == 0);
        n = EncodeNgt(ng, buf, sizeof(buf));
        Bytes b(buf, buf + n);
        b[8] = 0;   // op 0
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 6;   // op 6
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 5;   // op 5 (HOST_TITLE) with stage 5: only stage 1 is allowed
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 2;
        b[13] = 8;  // stage 8
        CHECK(!Decode(b.data(), b.size(), m));
        b[13] = 7;
        CHECK(Decode(b.data(), b.size(), m) && m.ngt.op == NgtOp::stage && m.ngt.stage == 7);
        b[3] = 1;   // header flags: still refused for every kind
        CHECK(!Decode(b.data(), b.size(), m));
        b[3] = 0;
        b[4] = 1;   // xfer_id non-zero on NGT
        CHECK(!Decode(b.data(), b.size(), m));
        b[4] = 0;
        std::memset(b.data() + 9, 0, 4);   // ng_id 0
        CHECK(!Decode(b.data(), b.size(), m));
        CHECK(!Decode(buf, n - 1, m));      // short by one
    }

    // Round 32 D: STORY (kind 9), the story-follow offer's reason 6, GSTATE refuse_reason 7 (story_mismatch).
    Story story;
    story.load_counter = 12;
    story.world_counter = 9;
    story.episode = 3;
    story.main_done = 21;
    story.sub_done = 4;
    story.done_crc = 0xDEADBEEFu;
    n = EncodeStory(42, story, buf, sizeof(buf));
    CHECK(n == kHeaderSize + kStoryBody && n == 25 && Decode(buf, n, m) && m.h.kind == Kind::story && m.h.xfer_id == 42 &&
          m.story.load_counter == 12 && m.story.world_counter == 9 && m.story.episode == 3 && m.story.main_done == 21 && m.story.sub_done == 4 &&
          m.story.done_crc == 0xDEADBEEFu);
    CHECK(std::strcmp(KindName(Kind::story), "STORY") == 0 && std::strcmp(ReasonName(Reason::story_follow), "story_follow") == 0 &&
          std::strcmp(ResultCodeName(ResultCode::story_mismatch), "story_mismatch") == 0);
    story.episode = 0xFF;
    CHECK(EncodeStory(42, story, buf, sizeof(buf)) == n && Decode(buf, n, m) && m.story.episode == 0xFF);
    CHECK(EncodeStory(0, story, buf, sizeof(buf)) == 0);   // xfer_id 0
    {
        Story bad_story = story;
        bad_story.episode = 16;
        CHECK(EncodeStory(42, bad_story, buf, sizeof(buf)) == 0);
        bad_story = story;
        bad_story.load_counter = 0;
        CHECK(EncodeStory(42, bad_story, buf, sizeof(buf)) == 0);
    }
    {
        n = EncodeStory(42, story, buf, sizeof(buf));
        Bytes b(buf, buf + n);
        b[16] = 16;   // episode 16
        CHECK(!Decode(b.data(), b.size(), m));
        b[16] = 15;
        CHECK(Decode(b.data(), b.size(), m) && m.story.episode == 15);
        std::memset(b.data() + 4, 0, 4);   // xfer_id 0
        CHECK(!Decode(b.data(), b.size(), m));
        CHECK(!Decode(buf, n - 1, m));   // short by one
        Bytes longer(buf, buf + n);
        longer.push_back(0);
        CHECK(!Decode(longer.data(), longer.size(), m));
        Bytes zero(buf, buf + n);
        std::memset(zero.data() + 8, 0, 4);   // load_counter 0
        CHECK(!Decode(zero.data(), zero.size(), m));
    }
    {
        Offer so = MakeOffer(13, "autosave4", Reason::story_follow);
        so.size = 4096;
        n = EncodeOffer(43, so, buf, sizeof(buf));
        CHECK(n && Decode(buf, n, m) && m.h.kind == Kind::offer && m.offer.reason == Reason::story_follow);
        GState sg;
        sg.phase = GuestPhase::refused;
        sg.refuse_reason = static_cast<std::uint16_t>(ResultCode::story_mismatch);
        n = EncodeGState(sg, buf, sizeof(buf));
        CHECK(n && Decode(buf, n, m) && m.gstate.refuse_reason == 7);
        sg.refuse_reason = 8;
        CHECK(EncodeGState(sg, buf, sizeof(buf)) == 0);
        Result sr;
        sr.ok = false;
        sr.code = ResultCode::story_mismatch;   // GSTATE only: RESULT codes stay 0..6
        CHECK(EncodeResult(42, sr, buf, sizeof(buf)) == 0);
    }

    // Encoders refuse what the decoder would refuse.
    CHECK(EncodeOffer(0, o, buf, sizeof(buf)) == 0);   // xfer_id 0
    Offer bad = o;
    bad.size = 0;
    CHECK(EncodeOffer(1, bad, buf, sizeof(buf)) == 0);
    bad = o;
    bad.size = kMaxSaveBytes + 1;
    CHECK(EncodeOffer(1, bad, buf, sizeof(buf)) == 0);
    bad = o;
    bad.slot_name[0] = 'x';
    CHECK(EncodeOffer(1, bad, buf, sizeof(buf)) == 0);
    bad = o;
    bad.version.build[0] = 0;
    CHECK(EncodeOffer(1, bad, buf, sizeof(buf)) == 0);
    CHECK(EncodeChunk(1, 0, data, 0, buf, sizeof(buf)) == 0 && EncodeChunk(1, 0, data, kMaxChunk + 1, buf, sizeof(buf)) == 0);
    CHECK(EncodeChunk(1, kMaxSaveBytes - 10, data, 11, buf, sizeof(buf)) == 0);
    CHECK(EncodeChunk(1, 0, data, 100, buf, 50) == 0);   // short buffer
    Result incoherent;
    incoherent.ok = true;
    incoherent.code = ResultCode::disk;
    CHECK(EncodeResult(1, incoherent, buf, sizeof(buf)) == 0);
    CHECK(EncodeAbort(1, static_cast<AbortCode>(0), buf, sizeof(buf)) == 0 && EncodeAbort(1, static_cast<AbortCode>(6), buf, sizeof(buf)) == 0);
    CHECK(EncodeAbort(0, AbortCode::cancelled, buf, sizeof(buf)) == 0);
    GState gbad;
    gbad.phase = static_cast<GuestPhase>(5);
    CHECK(EncodeGState(gbad, buf, sizeof(buf)) == 0);
    GameVersion v;
    CHECK(!SetBuild(v, "") && !SetBuild(v, "0123456789012345678901234") && !SetBuild(v, "tab\there") && SetBuild(v, "012345678901234567890123"));
}

// Every rejection of the strict decoder.
void TestDecoderRejections() {
    std::uint8_t buf[kMaxMessage];
    Message m;
    Offer o = MakeOffer(1);
    o.size = 100;
    const std::size_t n = EncodeOffer(5, o, buf, sizeof(buf));
    CHECK(Decode(buf, n, m));
    const auto mutated = [&](std::size_t at, std::uint8_t value) {
        Bytes b(buf, buf + n);
        b[at] = value;
        Message x;
        return Decode(b.data(), b.size(), x);
    };
    CHECK(!Decode(nullptr, n, m) && !Decode(buf, 0, m) && !Decode(buf, kHeaderSize - 1, m));
    CHECK(!mutated(0, 0x54));    // magic
    CHECK(!mutated(1, 2));       // version
    CHECK(!mutated(2, 0));       // kind 0
    CHECK(!mutated(2, 10));      // kind 10 (NGT: the OFFER's length then refuses it)
    CHECK(!mutated(2, 11));      // kind 11
    CHECK(!mutated(2, 9));       // kind 9 with an OFFER's body
    CHECK(!mutated(3, 1));       // flags
    {
        Bytes b(buf, buf + n);
        std::memset(b.data() + 4, 0, 4);   // xfer_id 0 on an OFFER
        CHECK(!Decode(b.data(), b.size(), m));
    }
    CHECK(!Decode(buf, n - 1, m));   // short by one
    {
        Bytes b(buf, buf + n);
        b.push_back(0);   // one byte too many
        CHECK(!Decode(b.data(), b.size(), m));
    }
    // OFFER body: slot name, size, approx, reason, build.
    const std::size_t body = kHeaderSize;
    CHECK(!mutated(body + 6, 'x'));                 // slot name "xanualsave0"
    CHECK(!mutated(body + 6 + 12, 'z'));            // text after the NUL
    CHECK(!mutated(body + 6, 0));                   // empty slot name
    CHECK(!mutated(body + 7, 0x01));                // control character
    {
        Bytes b(buf, buf + n);
        std::memset(b.data() + body + 30, 0, 4);    // size 0
        CHECK(!Decode(b.data(), b.size(), m));
        const std::uint32_t big = kMaxSaveBytes + 1;
        std::memcpy(b.data() + body + 30, &big, 4);
        CHECK(!Decode(b.data(), b.size(), m));
    }
    CHECK(!mutated(body + 66, 2));                  // approx 2
    CHECK(!mutated(body + 67, 7));                  // reason 7
    CHECK(mutated(body + 67, 6));                   // reason 6: story_follow (round 32 D)
    CHECK(!mutated(body + 68, 0));                  // empty build
    CHECK(!mutated(body + 68, 0x80));               // non-ASCII build
    // STATE / GSTATE: xfer_id must be 0; phases and booleans in range.
    State s;
    s.version = Version();
    std::uint8_t sb[kMaxMessage];
    const std::size_t sn = EncodeState(s, sb, sizeof(sb));
    CHECK(Decode(sb, sn, m));
    {
        Bytes b(sb, sb + sn);
        b[4] = 1;
        CHECK(!Decode(b.data(), b.size(), m));
        b[4] = 0;
        b[8] = 4;   // phase 4
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 0;
        b[sn - 1] = 2;   // new_game_pending 2
        CHECK(!Decode(b.data(), b.size(), m));
        b[sn - 1] = 0;
        b.pop_back();
        CHECK(!Decode(b.data(), b.size(), m));
    }
    GState g;
    const std::size_t gn = EncodeGState(g, sb, sizeof(sb));
    CHECK(Decode(sb, gn, m));
    {
        Bytes b(sb, sb + gn);
        b[8] = 5;
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 0;
        b[gn - 2] = 8;   // refuse_reason 8
        CHECK(!Decode(b.data(), b.size(), m));
        b[gn - 2] = 7;   // refuse_reason 7: story_mismatch (round 32 D)
        CHECK(Decode(b.data(), b.size(), m) && m.gstate.refuse_reason == 7);
        b[gn - 2] = 0;
        const std::uint32_t big = kMaxSaveBytes + 1;
        std::memcpy(b.data() + 8 + 37, &big, 4);   // have_bytes
        CHECK(!Decode(b.data(), b.size(), m));
    }
    // WANT: offset beyond the largest save; wrong length.
    Want w;
    std::size_t wn = EncodeWant(3, w, sb, sizeof(sb));
    CHECK(Decode(sb, wn, m));
    {
        Bytes b(sb, sb + wn);
        const std::uint32_t big = kMaxSaveBytes + 1;
        std::memcpy(b.data() + 8, &big, 4);
        CHECK(!Decode(b.data(), b.size(), m));
        CHECK(!Decode(sb, wn - 1, m));
    }
    // CHUNK: len 0, len > 1000, length disagreeing with len, past the largest save.
    std::uint8_t data[kMaxChunk] = {};
    std::size_t cn = EncodeChunk(3, 0, data, 10, sb, sizeof(sb));
    CHECK(Decode(sb, cn, m));
    {
        Bytes b(sb, sb + cn);
        b[12] = 0;
        b[13] = 0;   // len 0
        CHECK(!Decode(b.data(), b.size(), m));
        b[12] = 11;   // len 11 with 10 bytes
        CHECK(!Decode(b.data(), b.size(), m));
        b[12] = 9;
        CHECK(!Decode(b.data(), b.size(), m));
        Bytes big(kHeaderSize + kChunkHead + kMaxChunk + 1, 0);
        std::memcpy(big.data(), sb, 8);
        const std::uint16_t len = kMaxChunk + 1;
        std::memcpy(big.data() + 12, &len, 2);
        CHECK(!Decode(big.data(), big.size(), m));
        b[12] = 10;
        const std::uint32_t off = kMaxSaveBytes - 5;
        std::memcpy(b.data() + 8, &off, 4);
        CHECK(!Decode(b.data(), b.size(), m));
        CHECK(!Decode(sb, kHeaderSize + kChunkHead, m));   // no data at all
    }
    // END: size 0 / too large.
    End e;
    e.size = 10;
    std::size_t en = EncodeEnd(3, e, sb, sizeof(sb));
    CHECK(Decode(sb, en, m));
    {
        Bytes b(sb, sb + en);
        std::memset(b.data() + 8, 0, 4);
        CHECK(!Decode(b.data(), b.size(), m));
        const std::uint32_t big = kMaxSaveBytes + 1;
        std::memcpy(b.data() + 8, &big, 4);
        CHECK(!Decode(b.data(), b.size(), m));
    }
    // RESULT: ok and code must agree; code in range; ok 0/1.
    Result r;
    std::size_t rn = EncodeResult(3, r, sb, sizeof(sb));
    CHECK(Decode(sb, rn, m) && m.result.ok);
    {
        Bytes b(sb, sb + rn);
        b[8] = 0;   // not ok with code 0
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 1;
        b[9] = 4;   // ok with code 4
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 0;
        b[9] = 7;   // code 7
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 2;
        b[9] = 1;
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 0;
        b[9] = 1;
        CHECK(Decode(b.data(), b.size(), m) && m.result.code == ResultCode::sha_mismatch);
    }
    // ABORT: code 0 / 6; xfer_id 0.
    std::size_t an = EncodeAbort(3, AbortCode::cancelled, sb, sizeof(sb));
    CHECK(Decode(sb, an, m));
    {
        Bytes b(sb, sb + an);
        b[8] = 0;
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 6;
        CHECK(!Decode(b.data(), b.size(), m));
        b[8] = 1;
        std::memset(b.data() + 4, 0, 4);
        CHECK(!Decode(b.data(), b.size(), m));
    }
    // Longer than a reliable message: never.
    Bytes huge(kMaxMessage + 1, 0);
    std::memcpy(huge.data(), buf, 8);
    CHECK(!Decode(huge.data(), huge.size(), m));
}

void TestSlotNamesAndPaths() {
    CHECK(IsSlotName("autosave0") && IsSlotName("autosave22") && IsSlotName("manualsave20") && IsSlotName("quicksave2") && IsSlotName("manualsave999"));
    CHECK(!IsSlotName("autosave") && !IsSlotName("autosave01") && !IsSlotName("autosave1000") && !IsSlotName("AutoSave1") &&
          !IsSlotName("profile") && !IsSlotName("autosave1x") && !IsSlotName(nullptr) && !IsSlotName("manualsave-1"));
    const Sha256 sha = Sha256Of("abc", 3);
    CHECK(ClassifyGuestPath(IncomingPartRel(sha)) == GuestPath::incoming_part);
    CHECK(ClassifyGuestPath(ManualSlotRel(104729, 5)) == GuestPath::manual_slot);
    CHECK(ManualSlotRel(104729, 6) == L"DeathStrandingDC\\104729\\manualsave6\\checkpoint.dat");
    CHECK(ManualSlotRel(0, 5).empty() && ManualSlotRel(1, -1).empty() && ManualSlotRel(1, 1000).empty());
    for (const wchar_t* bad : {L"", L"DeathStrandingDC\\104729\\autosave0\\checkpoint.dat", L"DeathStrandingDC\\104729\\quicksave0\\checkpoint.dat",
                               L"DeathStrandingDC\\104729\\manualsave5\\profile.dat", L"DeathStrandingDC\\104729\\profile\\profile.dat",
                               L"DeathStrandingDC\\..\\manualsave5\\checkpoint.dat", L"..\\incoming\\x.part", L"incoming\\abc.part",
                               L"C:\\Users\\player\\AppData\\Local\\KojimaProductions\\DeathStrandingDC\\104729\\manualsave5\\checkpoint.dat",
                               L"\\DeathStrandingDC\\104729\\manualsave5\\checkpoint.dat", L"DeathStrandingDC/104729/manualsave5/checkpoint.dat",
                               L"DeathStrandingDC\\0\\manualsave5\\checkpoint.dat", L"DeathStrandingDC\\104729\\manualsave05\\checkpoint.dat",
                               L"DeathStrandingDC\\x\\manualsave5\\checkpoint.dat", L"incoming\\sub\\a.part"})
        CHECK(ClassifyGuestPath(bad) == GuestPath::invalid);
    std::wstring upper = IncomingPartRel(sha);
    for (wchar_t& c : upper)
        if (c >= L'a' && c <= L'f') c = static_cast<wchar_t>(c - 32);
    CHECK(ClassifyGuestPath(upper) == GuestPath::invalid);   // lower-case hex only
}

void TestCheckpoint() {
    const Bytes good = MakeCheckpoint();
    CheckpointInfo info;
    CHECK(ValidateCheckpoint(good.data(), good.size(), &info) == CheckpointError::ok);
    CHECK(info.modification_time == 63865424165000000ull && info.title == "Order 79" && info.subtitle == "Auto Save" && info.png_size == 12);
    CHECK(ValidateCheckpoint(good.data(), 10) == CheckpointError::too_small);
    CHECK(ValidateCheckpoint(nullptr, 0) == CheckpointError::too_small);
    Bytes b = good;
    b.push_back(0);   // one byte more than the sizes say
    CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::size_mismatch);
    b = good;
    b.pop_back();
    CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::size_mismatch);
    b = good;
    b[0] = 'x';   // not a number
    CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::bad_size_field);
    b = good;
    b[7] = '1';   // bytes after the NUL are the game's leftovers, not checked (run 20261119-074751: "410\0p\x05\0\0")
    CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::ok);
    b = good;
    b[4] = 'p';
    b[5] = 0x05;   // the real autosave's leftovers after the NUL
    CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::ok);
    b = good;
    b[3] = 'x';   // no NUL right after the digits
    CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::bad_size_field);
    b = good;
    b[8] = 0;   // empty field
    CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::bad_size_field);
    b = good;
    std::memcpy(b.data() + 16, "0", 1);   // a leading zero ("0" + the old digits)
    CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::bad_size_field);
    {
        // The data magic.
        b = good;
        std::uint32_t ini = 0, png = 0;
        ini = static_cast<std::uint32_t>(std::atoi(reinterpret_cast<const char*>(good.data())));
        png = static_cast<std::uint32_t>(std::atoi(reinterpret_cast<const char*>(good.data() + 8)));
        b[24 + ini + png] ^= 0xFF;
        CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::bad_magic);
        // The ini: header, ModificationTime, characters.
        b = good;
        b[25] = 'X';   // "[Xlot]"
        CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::bad_ini);
        b = good;
        b[30] = 0x01;
        CHECK(ValidateCheckpoint(b.data(), b.size()) == CheckpointError::bad_ini);
    }
    const Bytes no_time = MakeCheckpoint(100, 1, "");
    CHECK(ValidateCheckpoint(no_time.data(), no_time.size()) == CheckpointError::bad_ini);
    const Bytes bad_time = MakeCheckpoint(100, 1, "12a4");
    CHECK(ValidateCheckpoint(bad_time.data(), bad_time.size()) == CheckpointError::bad_ini);
}

// ---- State machines ----------------------------------------------------------------------------------------------
struct Pair {
    Sender host;
    MemoryPartStore store;
    Receiver guest{store};
    Pair() { guest.SetLocalVersion(Version()); }
    // Moves everything both ways until nothing is left (the reliable channel delivers in order).
    void Run(unsigned rounds = 100) {
        for (unsigned i = 0; i < rounds; ++i) {
            const auto down = Drain(host);
            Deliver(guest, down);
            const auto up = Drain(guest);
            Deliver(host, up);
            if (down.empty() && up.empty()) return;
        }
    }
};

void TestTransfer() {
    Pair p;
    const Bytes save = MakeCheckpoint(4321);   // several chunks, the last one short
    CHECK(p.host.Offer(MakeOffer(1), save.data(), save.size()));
    CHECK(p.host.phase() == Sender::Phase::offered && p.host.offer().size == save.size() && p.host.offer().sha == Sha256Of(save.data(), save.size()));
    p.Run();
    CHECK(p.guest.phase() == Receiver::Phase::complete && p.store.bytes == save);
    CHECK(p.host.phase() == Sender::Phase::ended && p.host.chunks_sent == (save.size() + kMaxChunk - 1) / kMaxChunk);
    CHECK(p.guest.Status().phase == GuestPhase::loading);
    Bytes got;
    Offer offer;
    CHECK(p.guest.TakeComplete(got, offer) && got == save && offer.load_counter == 1 && p.guest.phase() == Receiver::Phase::loading);
    CHECK(!p.guest.TakeComplete(got, offer));
    p.guest.LoadDone(ResultCode::ok);
    p.Run();
    CHECK(p.host.phase() == Sender::Phase::done && p.host.result() == ResultCode::ok);
    CHECK(p.guest.phase() == Receiver::Phase::loaded && p.guest.Status().phase == GuestPhase::world && p.guest.Status().loaded_load_counter == 1 &&
          p.guest.Status().loaded_sha == p.host.offer().sha);
    // Every message fits one reliable message.
    // The same save offered again (a reconnect after the load): RESULT ok, nothing transferred.
    const std::uint64_t chunks = p.host.chunks_sent;
    p.host.Reannounce();
    p.Run();
    CHECK(p.host.phase() == Sender::Phase::done && p.host.chunks_sent == chunks);
    // A load failure is reported.
    CHECK(p.host.Offer(MakeOffer(2, "autosave3", Reason::in_world_load), save.data(), save.size()));
    p.Run();
    CHECK(p.guest.TakeComplete(got, offer) && offer.reason == Reason::in_world_load);
    p.guest.LoadDone(ResultCode::load_failed);
    p.Run();
    CHECK(p.host.phase() == Sender::Phase::failed && p.host.result() == ResultCode::load_failed && p.guest.phase() == Receiver::Phase::failed);
    // Lower load counters are refused by the sender; equal with other bytes too.
    const Bytes other = MakeCheckpoint(500, 9);
    CHECK(!p.host.Offer(MakeOffer(1), other.data(), other.size()));
    CHECK(!p.host.Offer(MakeOffer(2), other.data(), other.size()));
    CHECK(!p.host.Offer(MakeOffer(3), nullptr, 0));
    Bytes too_big(kMaxSaveBytes + 1, 0);
    CHECK(!p.host.Offer(MakeOffer(3), too_big.data(), too_big.size()));
    Offer badslot = MakeOffer(3);
    badslot.slot_name[0] = 0;
    CHECK(!p.host.Offer(badslot, save.data(), save.size()));
}

void TestResume() {
    Pair p;
    const Bytes save = MakeCheckpoint(9000);
    CHECK(p.host.Offer(MakeOffer(5), save.data(), save.size()));
    // OFFER -> WANT 0 -> three chunks, then the link drops (everything in flight lost).
    Deliver(p.guest, Drain(p.host, 1));
    Deliver(p.host, Drain(p.guest));
    CHECK(p.host.phase() == Sender::Phase::streaming);
    Deliver(p.guest, Drain(p.host, 3));
    CHECK(p.guest.have_bytes() == 3 * kMaxChunk && p.guest.Status().have_bytes == 3 * kMaxChunk);
    (void)Drain(p.host, 2);   // lost on the old session
    // New link session: the host offers again; the guest resumes at 3000.
    p.host.Reannounce();
    const auto offer = Drain(p.host, 1);
    CHECK(offer.size() == 1 && KindOf(offer[0]) == Kind::offer);
    Deliver(p.guest, offer);
    const auto want = Drain(p.guest);
    Message m;
    CHECK(want.size() == 1 && Decode(want[0].data(), want[0].size(), m) && m.h.kind == Kind::want && m.want.next_offset == 3 * kMaxChunk);
    Deliver(p.host, want);
    CHECK(p.host.send_offset() == 3 * kMaxChunk && p.host.resumes == 1);
    p.Run();
    CHECK(p.guest.phase() == Receiver::Phase::complete && p.store.bytes == save && p.guest.resumes >= 1);
    // Chunks sent before the WANT (another offset) are dropped, not appended.
    Pair q;
    CHECK(q.host.Offer(MakeOffer(1), save.data(), save.size()));
    Deliver(q.guest, Drain(q.host, 1));
    Deliver(q.host, Drain(q.guest));
    auto chunks = Drain(q.host, 2);
    Deliver(q.guest, {chunks[1]});   // offset 1000 before 0
    CHECK(q.guest.dropped_chunks == 1 && q.guest.have_bytes() == 0);
    Deliver(q.guest, {chunks[0], chunks[1]});
    CHECK(q.guest.have_bytes() == 2 * kMaxChunk);
    // A guest whose store already holds the start of the same file (incoming\<sha>.part) resumes at once.
    Pair r;
    r.store.open = true;
    r.store.sha = Sha256Of(save.data(), save.size());
    r.store.bytes.assign(save.begin(), save.begin() + 2500);
    CHECK(r.host.Offer(MakeOffer(1), save.data(), save.size()));
    Deliver(r.guest, Drain(r.host));
    const auto w2 = Drain(r.guest);
    CHECK(w2.size() == 1 && Decode(w2[0].data(), w2[0].size(), m) && m.want.next_offset == 2500);
    Deliver(r.host, w2);
    r.Run();
    CHECK(r.guest.phase() == Receiver::Phase::complete && r.store.bytes == save);
    // A WANT past the size or with another SHA: the sender aborts (protocol).
    Pair s;
    CHECK(s.host.Offer(MakeOffer(1), save.data(), save.size()));
    (void)Drain(s.host);
    Message want_bad{};
    want_bad.h.kind = Kind::want;
    want_bad.h.xfer_id = s.host.xfer_id();
    want_bad.want.next_offset = static_cast<std::uint32_t>(save.size() + 1);
    want_bad.want.sha = s.host.offer().sha;
    s.host.OnMessage(want_bad);
    CHECK(s.host.phase() == Sender::Phase::aborted && s.host.abort_code() == AbortCode::protocol);
    const auto ab = Drain(s.host);
    CHECK(ab.size() == 1 && KindOf(ab[0]) == Kind::abort);
    // Messages for another transfer are stale.
    want_bad.h.xfer_id = 999;
    s.host.OnMessage(want_bad);
    CHECK(s.host.stale == 1);
}

void TestSupersede() {
    Pair p;
    const Bytes first = MakeCheckpoint(6000, 1), second = MakeCheckpoint(2000, 2);
    CHECK(p.host.Offer(MakeOffer(1), first.data(), first.size()));
    Deliver(p.guest, Drain(p.host, 1));
    Deliver(p.host, Drain(p.guest));
    Deliver(p.guest, Drain(p.host, 2));
    CHECK(p.guest.phase() == Receiver::Phase::receiving && p.guest.have_bytes() == 2 * kMaxChunk);
    const std::uint32_t old_xfer = p.host.xfer_id();
    const unsigned removes = p.store.removes;
    // The host loads another save: ABORT superseded for the old transfer, then the new OFFER.
    CHECK(p.host.Offer(MakeOffer(2, "autosave1", Reason::in_world_load), second.data(), second.size()));
    CHECK(p.host.xfer_id() != old_xfer);
    const auto msgs = Drain(p.host, 2);
    Message m;
    CHECK(msgs.size() == 2 && Decode(msgs[0].data(), msgs[0].size(), m) && m.h.kind == Kind::abort && m.h.xfer_id == old_xfer &&
          m.abort.code == AbortCode::superseded);
    CHECK(KindOf(msgs[1]) == Kind::offer);
    Deliver(p.guest, msgs);
    CHECK(p.store.removes > removes);   // the old part is gone
    p.Run();
    CHECK(p.guest.phase() == Receiver::Phase::complete && p.store.bytes == second && p.guest.offer().load_counter == 2);
    // A new OFFER with a higher load counter supersedes on the guest even without the ABORT (it was lost).
    Pair q;
    CHECK(q.host.Offer(MakeOffer(1), first.data(), first.size()));
    Deliver(q.guest, Drain(q.host, 1));
    Deliver(q.host, Drain(q.guest));
    Deliver(q.guest, Drain(q.host, 1));
    CHECK(q.guest.have_bytes() == kMaxChunk);
    CHECK(q.host.Offer(MakeOffer(3), second.data(), second.size()));
    auto both = Drain(q.host, 2);
    Deliver(q.guest, {both[1]});   // the ABORT lost: only the OFFER
    CHECK(q.guest.offer().load_counter == 3 && q.guest.have_bytes() == 0);
    // An older offer (lower load counter) arriving late is ignored.
    Offer old = MakeOffer(2);
    old.size = static_cast<std::uint32_t>(first.size());
    old.sha = Sha256Of(first.data(), first.size());
    std::uint8_t buf[kMaxMessage];
    Message om;
    CHECK(Decode(buf, EncodeOffer(77, old, buf, sizeof(buf)), om));
    q.guest.OnMessage(om);
    CHECK(q.guest.stale == 1 && q.guest.offer().load_counter == 3);
    Deliver(q.host, Drain(q.guest));
    q.Run();
    CHECK(q.guest.phase() == Receiver::Phase::complete && q.store.bytes == second);
    // A newer offer while the game loads the previous one: both RESULTs reach the host side; the newer keeps running.
    Bytes got;
    Offer o;
    CHECK(q.guest.TakeComplete(got, o));
    CHECK(q.host.Offer(MakeOffer(4), first.data(), first.size()));
    Deliver(q.guest, Drain(q.host));
    CHECK(q.guest.phase() == Receiver::Phase::receiving);
    q.guest.LoadDone(ResultCode::ok);
    CHECK(q.guest.phase() == Receiver::Phase::receiving && q.guest.Status().loaded_load_counter == 3);
    q.Run();
    CHECK(q.guest.phase() == Receiver::Phase::complete && q.store.bytes == first);
    // The newer save COMPLETES while the game still loads the older one: it waits (complete) for that load's LoadDone;
    // the RESULT names the transfer really loaded (the host's newer transfer is not credited), then the newer is taken.
    {
        Pair t;
        CHECK(t.host.Offer(MakeOffer(1), first.data(), first.size()));
        t.Run();
        const std::uint32_t xfer1 = t.host.xfer_id();
        CHECK(t.guest.TakeComplete(got, o) && o.load_counter == 1 && t.guest.loading());
        CHECK(t.host.Offer(MakeOffer(2, "autosave1", Reason::in_world_load), second.data(), second.size()));
        t.Run();
        CHECK(t.guest.phase() == Receiver::Phase::complete && t.store.bytes == second && t.host.phase() == Sender::Phase::ended);
        CHECK(!t.guest.TakeComplete(got, o) && t.guest.loading());   // the first load still runs
        t.guest.LoadDone(ResultCode::ok);                          // load #1 reached the world
        const auto up = Drain(t.guest);
        CHECK(up.size() == 1 && Decode(up[0].data(), up[0].size(), m) && m.h.kind == Kind::result && m.h.xfer_id == xfer1 && m.result.ok);
        const std::uint64_t stale = t.host.stale;
        Deliver(t.host, up);
        CHECK(t.host.phase() == Sender::Phase::ended && t.host.stale == stale + 1);   // never "done" for #2
        CHECK(t.guest.Status().loaded_load_counter == 1 && t.guest.phase() == Receiver::Phase::complete);
        CHECK(t.guest.TakeComplete(got, o) && o.load_counter == 2 && got == second);
        t.guest.LoadDone(ResultCode::load_failed);   // #2's own result reaches the host
        t.Run();
        CHECK(t.host.phase() == Sender::Phase::failed && t.host.result() == ResultCode::load_failed && t.guest.Status().loaded_load_counter == 1);
    }
    // The host cancels: ABORT, the guest drops its part and waits.
    Pair r;
    CHECK(r.host.Offer(MakeOffer(1), first.data(), first.size()));
    Deliver(r.guest, Drain(r.host, 1));
    Deliver(r.host, Drain(r.guest));
    Deliver(r.guest, Drain(r.host, 1));
    r.host.Cancel(AbortCode::cancelled);
    CHECK(r.host.phase() == Sender::Phase::aborted);
    Deliver(r.guest, Drain(r.host));
    CHECK(r.guest.phase() == Receiver::Phase::waiting && !r.store.open);
}

// A new link generation (Receiver::NewSession): a restarted host counts its loads and transfers from 1 again.
void TestNewSession() {
    const Bytes a = MakeCheckpoint(6000, 1), b = MakeCheckpoint(3000, 2);
    Message m;
    {
        Pair p;
        p.host.set_next_xfer_id(40);
        CHECK(p.host.Offer(MakeOffer(3), a.data(), a.size()));
        Deliver(p.guest, Drain(p.host, 1));
        Deliver(p.host, Drain(p.guest));
        Deliver(p.guest, Drain(p.host, 2));
        CHECK(p.guest.phase() == Receiver::Phase::receiving && p.guest.offer().load_counter == 3);
        // The host's game crashed mid-transfer and started again: load #1, xfer 1.
        Sender fresh;
        CHECK(fresh.Offer(MakeOffer(1), b.data(), b.size()));
        Deliver(p.guest, Drain(fresh, 1));
        CHECK(p.guest.stale == 1 && Drain(p.guest).empty());   // without a new session: dropped as an older offer
        p.guest.NewSession();
        CHECK(p.guest.phase() == Receiver::Phase::waiting && p.guest.Status().phase == GuestPhase::waiting && !p.guest.loading());
        fresh.Reannounce();
        Deliver(p.guest, Drain(fresh, 1));
        CHECK(p.guest.phase() == Receiver::Phase::receiving && p.guest.offer().load_counter == 1 && p.guest.have_bytes() == 0);
        for (int i = 0; i < 100; ++i) {
            const auto down = Drain(fresh);
            Deliver(p.guest, down);
            const auto up = Drain(p.guest);
            Deliver(fresh, up);
            if (down.empty() && up.empty()) break;
        }
        CHECK(p.guest.phase() == Receiver::Phase::complete && p.store.bytes == b);
    }
    {
        // The same host on a new link session: the same file offered again resumes from the part's bytes.
        Pair q;
        CHECK(q.host.Offer(MakeOffer(2), a.data(), a.size()));
        Deliver(q.guest, Drain(q.host, 1));
        Deliver(q.host, Drain(q.guest));
        Deliver(q.guest, Drain(q.host, 3));
        q.guest.NewSession();
        q.host.Reannounce();
        Deliver(q.guest, Drain(q.host, 1));
        const auto w = Drain(q.guest);
        CHECK(w.size() == 1 && Decode(w[0].data(), w[0].size(), m) && m.h.kind == Kind::want && m.want.next_offset == 3 * kMaxChunk);
        Deliver(q.host, w);
        q.Run();
        CHECK(q.guest.phase() == Receiver::Phase::complete && q.store.bytes == a);
    }
    {
        // A load the game is running keeps its RESULT across the new session; the loaded world stays.
        Pair r;
        CHECK(r.host.Offer(MakeOffer(1), a.data(), a.size()));
        r.Run();
        Bytes got;
        Offer o;
        CHECK(r.guest.TakeComplete(got, o));
        r.guest.NewSession();
        CHECK(r.guest.loading() && r.guest.Status().phase == GuestPhase::loading);
        r.guest.LoadDone(ResultCode::ok);
        r.Run();
        CHECK(r.host.phase() == Sender::Phase::done && r.guest.phase() == Receiver::Phase::loaded);
        r.guest.NewSession();
        CHECK(r.guest.phase() == Receiver::Phase::loaded && r.guest.Status().loaded_load_counter == 1);
    }
}

// The SHA-256 check at END: the part is deleted and asked for again at most twice, then RESULT 1.
void TestShaMismatch() {
    const Bytes save = MakeCheckpoint(2500);
    // One corruption: the retry succeeds.
    {
        Pair p;
        CHECK(p.host.Offer(MakeOffer(1), save.data(), save.size()));
        Deliver(p.guest, Drain(p.host, 1));
        Deliver(p.host, Drain(p.guest));
        auto stream = Drain(p.host);   // 3 chunks + END
        CHECK(stream.size() == 4 && KindOf(stream.back()) == Kind::end);
        Deliver(p.guest, {stream[0], stream[1], stream[2]});
        p.store.bytes[100] ^= 0x55;   // the disk changed a byte
        Deliver(p.guest, {stream[3]});
        CHECK(p.guest.sha_retries == 1 && p.guest.phase() == Receiver::Phase::receiving && p.guest.have_bytes() == 0);
        const auto want = Drain(p.guest);
        Message m;
        CHECK(want.size() == 1 && Decode(want[0].data(), want[0].size(), m) && m.h.kind == Kind::want && m.want.next_offset == 0);
        Deliver(p.host, want);
        CHECK(p.host.restarts == 1);
        p.Run();
        CHECK(p.guest.phase() == Receiver::Phase::complete && p.store.bytes == save);
    }
    // Always corrupt: two retries, then RESULT sha_mismatch and the guest waits.
    {
        Pair p;
        CHECK(p.host.Offer(MakeOffer(1), save.data(), save.size()));
        Deliver(p.guest, Drain(p.host, 1));
        Deliver(p.host, Drain(p.guest));
        unsigned wants = 0;
        for (int round = 0; round < 5; ++round) {
            auto stream = Drain(p.host);
            if (stream.empty()) break;
            for (const Bytes& b : stream) {
                if (KindOf(b) == Kind::end && p.store.bytes.size() > 10) p.store.bytes[5] ^= 1;
                Deliver(p.guest, {b});
            }
            const auto up = Drain(p.guest);
            for (const Bytes& b : up) wants += KindOf(b) == Kind::want;
            Deliver(p.host, up);
        }
        CHECK(wants == kMaxShaRetries);
        CHECK(p.guest.sha_retries == kMaxShaRetries + 1 && p.guest.phase() == Receiver::Phase::failed &&
              p.guest.Status().phase == GuestPhase::waiting && p.guest.last_error() == ResultCode::sha_mismatch);
        CHECK(p.host.phase() == Sender::Phase::failed && p.host.result() == ResultCode::sha_mismatch);
        CHECK(!p.store.open);   // nothing left behind
    }
    // An END whose size / SHA disagrees with the OFFER: protocol abort.
    {
        Pair p;
        CHECK(p.host.Offer(MakeOffer(1), save.data(), save.size()));
        Deliver(p.guest, Drain(p.host, 1));
        Deliver(p.host, Drain(p.guest));
        End e;
        e.size = static_cast<std::uint32_t>(save.size() + 1);
        e.sha = p.host.offer().sha;
        std::uint8_t buf[kMaxMessage];
        Message m;
        CHECK(Decode(buf, EncodeEnd(p.host.xfer_id(), e, buf, sizeof(buf)), m));
        p.guest.OnMessage(m);
        const auto up = Drain(p.guest);
        CHECK(p.guest.phase() == Receiver::Phase::failed && up.size() == 1 && KindOf(up[0]) == Kind::abort);
    }
    // A save that is not a checkpoint.dat (SHA fine): RESULT parse.
    {
        Pair p;
        Bytes junk(3000, 0x42);
        CHECK(p.host.Offer(MakeOffer(1), junk.data(), junk.size()));
        p.Run();
        CHECK(p.guest.phase() == Receiver::Phase::failed && p.guest.last_error() == ResultCode::parse && p.host.result() == ResultCode::parse);
    }
    // A disk error while appending: RESULT disk.
    {
        Pair p;
        p.store.fail_append = true;
        CHECK(p.host.Offer(MakeOffer(1), save.data(), save.size()));
        p.Run();
        CHECK(p.guest.phase() == Receiver::Phase::failed && p.host.result() == ResultCode::disk);
    }
}

// Another game build or save version: refused, nothing stored, both sides know.
void TestVersionRefusal() {
    Pair p;
    p.guest.SetLocalVersion(Version("dsq 180/4100000"));
    const Bytes save = MakeCheckpoint(1000);
    State s;
    s.version = Version();
    std::uint8_t buf[kMaxMessage];
    Message m;
    CHECK(Decode(buf, EncodeState(s, buf, sizeof(buf)), m));
    p.guest.OnMessage(m);
    CHECK(p.guest.version_mismatch() && p.guest.phase() == Receiver::Phase::refused && p.guest.Status().phase == GuestPhase::refused &&
          p.guest.Status().refuse_reason == static_cast<std::uint16_t>(ResultCode::version));
    CHECK(p.host.Offer(MakeOffer(1), save.data(), save.size()));
    p.Run();
    CHECK(!p.store.open && p.store.bytes.empty());   // no file written
    CHECK(p.host.phase() == Sender::Phase::failed && p.host.result() == ResultCode::version);
    // Save version and flags count too.
    Pair q;
    q.guest.SetLocalVersion(Version("dsq 179/4027081", 68));
    CHECK(q.host.Offer(MakeOffer(1), save.data(), save.size()));
    q.Run();
    CHECK(q.host.result() == ResultCode::version && !q.store.open);
    Pair r;
    r.guest.SetLocalVersion(Version("dsq 179/4027081", 67, 1));
    CHECK(r.host.Offer(MakeOffer(1), save.data(), save.size()));
    r.Run();
    CHECK(r.host.result() == ResultCode::version);
    // A guest that never set its own version refuses too (it cannot know).
    MemoryPartStore st;
    Receiver unset(st);
    Sender h;
    CHECK(h.Offer(MakeOffer(1), save.data(), save.size()));
    Deliver(unset, Drain(h));
    Deliver(h, Drain(unset));
    CHECK(h.result() == ResultCode::version && !st.open);
}

// The link's per-tick cap for reliable packets (link_protocol.hpp).
void TestBurstCap() {
    namespace lk = stcoop::link;
    static_assert(lk::kSaveChannel == kChannel && lk::kSaveChannel < lk::kReliableChannels, "channel 4 is the save channel");
    CHECK(lk::ReliablePacketsPerTick(false, false) == 4);
    CHECK(lk::ReliablePacketsPerTick(true, false) == 4);    // in the world: the poses come first
    CHECK(lk::ReliablePacketsPerTick(false, true) == 4);    // nothing queued
    CHECK(lk::ReliablePacketsPerTick(true, true) == 16);    // title / loading with save data queued
    // The largest message fits the reliable channel and the link body.
    static_assert(kMaxMessage == lk::kMaxReliableMessage && kHeaderSize + kChunkHead + kMaxChunk <= lk::kMaxReliableMessage, "a CHUNK fits");
}

// ---- Windows wrappers on a temporary folder ----------------------------------------------------------------------
std::wstring TempDir() {
    wchar_t base[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, base);
    std::wstring dir = std::wstring(base) + L"st-save-xfer-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

bool WriteRaw(const std::wstring& path, const Bytes& b) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    const bool ok = WriteFile(h, b.data(), static_cast<DWORD>(b.size()), &w, nullptr) && w == b.size();
    CloseHandle(h);
    return ok;
}

void RemoveTreeW(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring n = fd.cFileName;
            if (n == L"." || n == L"..") continue;
            const std::wstring p = dir + L"\\" + n;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveTreeW(p);
            else DeleteFileW(p.c_str());
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    RemoveDirectoryW(dir.c_str());
}

void TestReadOnlyReader() {
    // The assertion: GENERIC_READ with all three share flags, nothing else.
    CHECK(OpenAccessAllowed(GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE));
    for (unsigned long access : {static_cast<unsigned long>(GENERIC_WRITE), static_cast<unsigned long>(GENERIC_READ | GENERIC_WRITE),
                                 static_cast<unsigned long>(GENERIC_ALL), static_cast<unsigned long>(FILE_WRITE_DATA),
                                 static_cast<unsigned long>(FILE_APPEND_DATA), static_cast<unsigned long>(DELETE),
                                 static_cast<unsigned long>(GENERIC_READ | DELETE), static_cast<unsigned long>(FILE_GENERIC_READ),
                                 static_cast<unsigned long>(MAXIMUM_ALLOWED), static_cast<unsigned long>(WRITE_DAC), 0ul})
        CHECK(!OpenAccessAllowed(access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE));
    for (unsigned long share : {0ul, static_cast<unsigned long>(FILE_SHARE_READ), static_cast<unsigned long>(FILE_SHARE_READ | FILE_SHARE_WRITE),
                                static_cast<unsigned long>(FILE_SHARE_READ | FILE_SHARE_DELETE)})
        CHECK(!OpenAccessAllowed(GENERIC_READ, share));

    const std::wstring dir = TempDir();
    const std::wstring file = dir + L"\\checkpoint.dat";
    const Bytes save = MakeCheckpoint(5000);
    CHECK(WriteRaw(file, save));
    Bytes got;
    CHECK(ReadSaveFileReadOnly(file, got) == ReadStatus::ok && got == save);
    CHECK(ReadSaveSnapshot(file, got, 10, 2) == ReadStatus::ok && got == save);
    CHECK(ReadSaveFileReadOnly(dir + L"\\missing.dat", got) == ReadStatus::open_failed && got.empty());
    CHECK(ReadSaveFileReadOnly(file, got, 100) == ReadStatus::too_large);
    {
        // While a read handle with our share flags is open, another writer (the game) still opens the file for writing
        // and for delete: we never block it. (A rename OVER an open file fails on Windows whatever the share flags, so
        // the reader holds its handle only for the one read: ReadSaveFileReadOnly opens, reads and closes.)
        HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        HANDLE w = CreateFileW(file.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                               nullptr);
        CHECK(w != INVALID_HANDLE_VALUE);
        if (w != INVALID_HANDLE_VALUE) CloseHandle(w);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        // After a read nothing is held: the game's temp + rename goes through.
        CHECK(ReadSaveFileReadOnly(file, got) == ReadStatus::ok);
        const std::wstring temp = dir + L"\\checkpoint.dattemp";
        CHECK(WriteRaw(temp, MakeCheckpoint(10)));
        CHECK(MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0);
        // While the game's checkpoint.dattemp sits next to the slot (the game is writing it), the reader opens nothing.
        CHECK(WriteRaw(temp, MakeCheckpoint(20)));
        CHECK(ReadSaveFileReadOnly(file, got) == ReadStatus::busy && got.empty());
        CHECK(ReadSaveSnapshot(file, got, 5, 2) == ReadStatus::busy && got.empty());
        CHECK(DeleteFileW(temp.c_str()) != 0);
    }
    // The reader never changed the file: what it reads is what was written.
    CHECK(ReadSaveFileReadOnly(file, got) == ReadStatus::ok && got == MakeCheckpoint(10));
    RemoveTreeW(dir);
}

void TestSandboxWriter() {
    const std::wstring dir = TempDir();
    const std::wstring scratch = dir + L"\\sandbox\\coop-guest\\saves";
    const std::wstring real = dir + L"\\real\\KojimaProductions";
    CreateDirectoryW((dir + L"\\sandbox").c_str(), nullptr);
    CreateDirectoryW((dir + L"\\sandbox\\coop-guest").c_str(), nullptr);
    CreateDirectoryW(scratch.c_str(), nullptr);
    CreateDirectoryW((dir + L"\\real").c_str(), nullptr);
    CreateDirectoryW(real.c_str(), nullptr);
    SandboxTarget t;
    t.scratch_root = scratch;
    t.redirected = true;
    t.real_roots = {real};
    CHECK(SandboxTargetProblem(t).empty());
    const Bytes save = MakeCheckpoint(3000);
    const std::wstring rel = ManualSlotRel(104729, 5);
    std::string why;
    CHECK(WriteGuestSaveFile(t, rel, save.data(), save.size(), &why));
    Bytes got;
    CHECK(ReadSaveFileReadOnly(scratch + L"\\" + rel, got) == ReadStatus::ok && got == save);
    CHECK(GetFileAttributesW((scratch + L"\\" + rel + L".st-tmp").c_str()) == INVALID_FILE_ATTRIBUTES);   // no temp left
    // Replacing works (slot 5 again with another save).
    const Bytes save2 = MakeCheckpoint(100, 3);
    CHECK(WriteGuestSaveFile(t, rel, save2.data(), save2.size(), &why) && ReadSaveFileReadOnly(scratch + L"\\" + rel, got) == ReadStatus::ok &&
          got == save2);
    // Refusals: not redirected, no root, a root overlapping a real root, paths outside the two allowed kinds.
    SandboxTarget off = t;
    off.redirected = false;
    CHECK(!WriteGuestSaveFile(off, rel, save.data(), save.size(), &why) && why.find("redirect") != std::string::npos);
    SandboxTarget none = t;
    none.scratch_root.clear();
    CHECK(!WriteGuestSaveFile(none, rel, save.data(), save.size(), &why));
    SandboxTarget inside_real = t;
    inside_real.scratch_root = real + L"\\DeathStrandingDC";
    CreateDirectoryW(inside_real.scratch_root.c_str(), nullptr);
    CHECK(!SandboxTargetProblem(inside_real).empty() && !WriteGuestSaveFile(inside_real, rel, save.data(), save.size(), &why));
    SandboxTarget real_is_scratch = t;
    real_is_scratch.real_roots = {scratch};
    CHECK(!WriteGuestSaveFile(real_is_scratch, rel, save.data(), save.size(), &why));
    SandboxTarget relative = t;
    relative.scratch_root = L"sandbox\\coop-guest\\saves";
    CHECK(!WriteGuestSaveFile(relative, rel, save.data(), save.size(), &why));
    for (const wchar_t* bad : {L"DeathStrandingDC\\104729\\autosave0\\checkpoint.dat", L"..\\..\\real\\KojimaProductions\\x.dat",
                               L"DeathStrandingDC\\104729\\profile\\profile.dat"})
        CHECK(!WriteGuestSaveFile(t, bad, save.data(), save.size(), &why));
    CHECK(!WriteGuestSaveFile(t, rel, save.data(), 0, &why) && !WriteGuestSaveFile(t, rel, nullptr, 10, &why));
    // The real root stayed empty.
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((real + L"\\*").c_str(), &fd);
    int entries = 0;
    if (f != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring n = fd.cFileName;
            if (n != L"." && n != L"..") ++entries;
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    CHECK(entries == 1);   // only the DeathStrandingDC folder this test made itself

    // The part store on disk, driven by a real transfer.
    {
        SandboxPartStore store(t);
        Receiver guest(store);
        guest.SetLocalVersion(Version());
        Sender host;
        const Bytes big = MakeCheckpoint(7777);
        CHECK(host.Offer(MakeOffer(1), big.data(), big.size()));
        Deliver(guest, Drain(host, 1));
        Deliver(host, Drain(guest));
        Deliver(guest, Drain(host, 4));
        const std::wstring part = scratch + L"\\" + IncomingPartRel(host.offer().sha);
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        CHECK(GetFileAttributesExW(part.c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow == 4 * kMaxChunk);
        // A new receiver (the guest's mod after a reconnect keeps the part): resume from the file.
        SandboxPartStore store2(t);
        Receiver guest2(store2);
        guest2.SetLocalVersion(Version());
        host.Reannounce();
        Deliver(guest2, Drain(host));
        const auto want = Drain(guest2);
        Message m;
        CHECK(want.size() == 1 && Decode(want[0].data(), want[0].size(), m) && m.want.next_offset == 4 * kMaxChunk);
        Deliver(host, want);
        for (int i = 0; i < 50; ++i) {
            const auto down = Drain(host);
            Deliver(guest2, down);
            const auto up = Drain(guest2);
            Deliver(host, up);
            if (down.empty() && up.empty()) break;
        }
        Bytes data;
        Offer o;
        CHECK(guest2.phase() == Receiver::Phase::complete && guest2.TakeComplete(data, o) && data == big);
        CHECK(GetFileAttributesW(part.c_str()) == INVALID_FILE_ATTRIBUTES);   // removed once handed over
        // Then written as the slot the game loads.
        CHECK(WriteGuestSaveFile(t, ManualSlotRel(104729, 6), data.data(), data.size(), &why));
        // Not redirected: the store refuses to open (RESULT disk), nothing written.
        SandboxPartStore off_store(off);
        Receiver guest3(off_store);
        guest3.SetLocalVersion(Version());
        Sender h3;
        CHECK(h3.Offer(MakeOffer(1), big.data(), big.size()));
        Deliver(guest3, Drain(h3));
        Deliver(h3, Drain(guest3));
        CHECK(h3.result() == ResultCode::disk && !off_store.last_error().empty());
    }
    RemoveTreeW(dir);
}

// The game side's decision rules (coop_rules.hpp; docs/coop-session.md section 5).
void TestTitleLabel() {
    namespace r = st::coop::rules;
    CHECK(r::SafeHostName("player") == "player");
    CHECK(r::SafeHostName("  player  ") == "player");
    CHECK(r::SafeHostName("") == "the host" && r::SafeHostName(nullptr) == "the host" && r::SafeHostName("   ") == "the host");
    CHECK(r::SafeHostName("pl\xC3\xA4yer") == "the host");   // non-ASCII: the game font may have no glyph
    CHECK(r::SafeHostName("a-very-long-player-name-here") == "a-very-long-p...");
    r::TitleLabelIn in;
    in.host = "player";
    CHECK(r::TitleLabel(in) == "Connecting to player...");
    in.ever_connected = true;
    CHECK(r::TitleLabel(in) == "Reconnecting to player...");
    in.connected = true;
    CHECK(r::TitleLabel(in) == "Waiting for player...");
    in.no_reply = true;
    CHECK(r::TitleLabel(in) == "No reply from player's save session");
    in.no_reply = false;
    in.have_host_state = true;
    CHECK(r::TitleLabel(in) == "Waiting for player to start the game");
    in.host_phase = st::stx::HostPhase::loading;
    CHECK(r::TitleLabel(in) == "Waiting while player loads the game");
    in.host_phase = st::stx::HostPhase::world;
    CHECK(r::TitleLabel(in) == "Joining player's game...");
    in.new_game_pending = true;
    CHECK(r::TitleLabel(in) == "Waiting for player's first save");
    in.receiving = true;
    in.have = 450;
    in.size = 1000;
    CHECK(r::TitleLabel(in) == "Receiving player's save: 45%");
    in.have = 5000;   // never above 100%
    CHECK(r::TitleLabel(in) == "Receiving player's save: 100%");
    in.connected = false;   // the link first
    CHECK(r::TitleLabel(in) == "Reconnecting to player...");
    in.loading = true;      // our own load beats the link
    CHECK(r::TitleLabel(in) == "Loading player's save...");
    in.version_mismatch = true;
    CHECK(r::TitleLabel(in) == "Game versions differ: update both games");
    // Every label fits the menu item (at most 46 characters with a 16-character name).
    r::TitleLabelIn lg;
    lg.host = r::SafeHostName("a-very-long-player-name-here");
    lg.connected = lg.ever_connected = lg.have_host_state = true;
    CHECK(r::TitleLabel(lg).size() <= 46);
    lg.connected = false;
    CHECK(r::TitleLabel(lg).size() <= 46);
    lg.connected = lg.receiving = true;
    lg.size = lg.have = 1;
    CHECK(r::TitleLabel(lg).size() <= 46);
    // GitHub issue #3: the New Game together invite (after the link and the host's state; before "first save").
    {
        r::TitleLabelIn iv;
        iv.host = "player";
        iv.connected = iv.ever_connected = iv.have_host_state = true;
        iv.new_game_pending = true;
        iv.ngt_invited = true;
        CHECK(r::TitleLabel(iv) == "player started a New Game: select to join");
        iv.host = r::SafeHostName("a-very-long-player-name-here");
        CHECK(r::TitleLabel(iv) == "New Game with a-very-long-p...: select to join" && r::TitleLabel(iv).size() <= 46);
        iv.host = "sixteen-chars-xx";
        CHECK(r::TitleLabel(iv).size() <= 46);
        iv.receiving = true;
        iv.size = 2, iv.have = 1;
        CHECK(r::TitleLabel(iv) == "Receiving sixteen-chars-xx's save: 50%");
        iv.receiving = false;
        iv.connected = false;
        CHECK(r::TitleLabel(iv) == "Reconnecting to sixteen-chars-xx...");
        for (int len = 1; len <= 16; ++len) CHECK(r::InviteLabel(std::string(static_cast<std::size_t>(len), 'x')).size() <= 46);
    }
    // GitHub issue #5: the host's New Game pages on her label, and her start with his difficulty.
    {
        r::TitleLabelIn hs;
        hs.host = "player";
        hs.connected = hs.ever_connected = hs.have_host_state = true;
        CHECK(r::TitleLabel(hs) == "Waiting for player to start the game");
        hs.ngt_host_step = 1;
        CHECK(r::TitleLabel(hs) == "player is starting a New Game");
        hs.ngt_host_step = 2;
        CHECK(r::TitleLabel(hs) == "player is choosing the difficulty");
        hs.ngt_host_step = 3;
        hs.ngt_host_diff = 3;
        CHECK(r::TitleLabel(hs) == "player chose Hard: confirming");
        hs.ngt_host_step = 4;
        CHECK(r::TitleLabel(hs) == "player chose Hard; text size...");
        hs.ngt_host_step = 5;
        CHECK(r::TitleLabel(hs) == "Starting the New Game with player");
        hs.ngt_host_diff = -1;
        hs.ngt_host_step = 3;
        CHECK(r::TitleLabel(hs) == "player is confirming a difficulty");
        hs.ngt_host_step = 2;
        hs.host_phase = HostPhase::loading;   // only while he is at his title
        CHECK(r::TitleLabel(hs) == "Waiting while player loads the game");
        hs.host_phase = HostPhase::title;
        hs.new_game_pending = true;                // his first save pending wins
        CHECK(r::TitleLabel(hs) == "Waiting for player's first save");
        hs.ngt_invited = true;                     // the invite wins over the steps
        CHECK(r::TitleLabel(hs) == "player started a New Game: select to join");
        hs.ngt_autostarting = true;                // her start wins over the invite (the invite stays open during her fade)
        CHECK(r::TitleLabel(hs) == "Starting the New Game with player");
        hs.connected = false;                      // the link still wins
        CHECK(r::TitleLabel(hs) == "Reconnecting to player...");
        hs.connected = true;
        hs.have_host_state = false;
        CHECK(r::TitleLabel(hs) == "Waiting for player...");
        hs.have_host_state = true;
        hs.ngt_autostarting = hs.ngt_invited = hs.new_game_pending = false;
        hs.ngt_host_step = 9;                      // not a step: the phase's label
        CHECK(r::TitleLabel(hs) == "Waiting for player to start the game");
        // every label fits the item (46) for every step, difficulty and a 16-character name
        for (const char* name : {"x", "sixteen-chars-xx", "a-very-long-player-name-here"})
            for (int step = 1; step <= 5; ++step)
                for (int d = -1; d <= 4; ++d) {
                    const std::string l = r::HostStepLabel(r::SafeHostName(name), static_cast<std::uint8_t>(step), d);
                    CHECK(!l.empty() && l.size() <= 46);
                }
        CHECK(r::HostStepLabel("sixteen-chars-xx", 4, 4) == "sixteen-chars-xx chose Very Hard; text size...");
        CHECK(r::HostStepLabel("x", 0, 2).empty());
    }
    CHECK(r::TitleItemHidden("itm_config_menu") && r::TitleItemHidden("itm_update_info") && r::TitleItemHidden("itm_credit_menu"));
    CHECK(r::TitleItemHidden("itm_something_new"));
    CHECK(!r::TitleItemHidden("itm_new_game") && !r::TitleItemHidden("itm_exit_game_menu") && !r::TitleItemHidden("itm_continue") &&
          !r::TitleItemHidden("itm_load_game") && !r::TitleItemHidden("itm_load_game_PS4_to_PS5") && !r::TitleItemHidden(""));
}

// GitHub issue #3 (coop_rules.hpp ngt): the birthday hold, its release, the adoption of the first save.
void TestNewGameTogetherRules() {
    namespace g = st::coop::rules::ngt;
    // ShouldHold: only stages 1..3, fresh, link up, the page's own update seen
    for (int st = 0; st <= 7; ++st) CHECK(g::ShouldHold(static_cast<std::uint8_t>(st), 500, true, true) == (st >= 1 && st <= 3));
    CHECK(!g::ShouldHold(2, g::kFreshMs, true, true) && g::ShouldHold(2, g::kFreshMs - 1, true, true));
    CHECK(!g::ShouldHold(2, 0, false, true));
    CHECK(!g::ShouldHold(2, 0, true, false));
    // ReleaseNow
    using R = g::Release;
    CHECK(g::ReleaseNow(0, 180, 4, 0, 0, false) == R::together && g::ReleaseNow(0, 180, 5, 0, 0, false) == R::together);
    CHECK(g::ReleaseNow(0, 180, 5, 1e9, 1e9, true) == R::together);   // her stage 5 wins over everything
    CHECK(g::ReleaseNow(0, 180, 7, 0, 0, false) == R::partner_passed);
    CHECK(g::ReleaseNow(0, 180, 6, 0, 0, false) == R::declined && g::ReleaseNow(0, 180, 0, 0, 0, false) == R::declined);
    CHECK(g::ReleaseNow(0, 180, 2, 0, 0, true) == R::aborted);
    CHECK(g::ReleaseNow(0, 180, 3, g::kLinkDownMs, 0, false) == R::link && g::ReleaseNow(0, 180, 3, g::kLinkDownMs - 1, 0, false) == R::hold);
    CHECK(g::ReleaseNow(0, 180, 3, 0, g::kStaleMs, false) == R::stale && g::ReleaseNow(0, 180, 3, 0, g::kStaleMs - 1, false) == R::hold);
    CHECK(g::ReleaseNow(180000, 180, 1, 0, 0, false) == R::timeout && g::ReleaseNow(179999, 180, 1, 0, 0, false) == R::hold);
    CHECK(g::ReleaseNow(30000, 30, 2, 0, 0, false) == R::timeout);
    CHECK(std::strcmp(g::ReleaseName(R::together), "together") == 0 && std::strncmp(g::ReleaseName(R::timeout), "alone", 5) == 0);
    // Adopt: every condition counts
    g::AdoptIn a;
    a.key = a.host_allows = a.same_id = a.released_together = a.world_unchanged = a.in_world_playable = true;
    a.host_story_crc = a.my_story_crc = 0x1234u;
    CHECK(g::Adopt(a));
    {
        g::AdoptIn b = a;
        b.key = false;
        CHECK(!g::Adopt(b));
        b = a, b.host_allows = false;
        CHECK(!g::Adopt(b));
        b = a, b.same_id = false;
        CHECK(!g::Adopt(b));
        b = a, b.released_together = false;
        CHECK(!g::Adopt(b));
        b = a, b.world_unchanged = false;
        CHECK(!g::Adopt(b));
        b = a, b.in_world_playable = false;
        CHECK(!g::Adopt(b));
        b = a, b.my_story_crc = 0x1235u;
        CHECK(!g::Adopt(b));
        b = a, b.host_story_crc = b.my_story_crc = 0;   // unknown story: never adopted
        CHECK(!g::Adopt(b));
    }
    // GitHub issue #5: TitleStep from the host's title menu panels, dialog kind and start type
    using S = NgtTitleStep;
    CHECK(g::TitleStep(true, false, false, false, 0, 0xFF) == S::none);       // the plain title
    CHECK(g::TitleStep(true, false, false, true, 1, 0xFF) == S::dialog);      // "start a new game?" (no save)
    CHECK(g::TitleStep(true, false, false, true, 3, 0xFF) == S::dialog);      // ... (with a save)
    CHECK(g::TitleStep(false, true, false, false, 1, 0xFF) == S::difficulty); // the list (the old kind stays in +0x83)
    CHECK(g::TitleStep(false, true, false, true, 2, 0xFF) == S::confirm);
    CHECK(g::TitleStep(false, true, false, true, 1, 0xFF) == S::difficulty);  // a dialog over the list that is not the confirm
    CHECK(g::TitleStep(false, false, true, false, 2, 0xFF) == S::text_size);
    CHECK(g::TitleStep(false, true, true, true, 2, 0xFF) == S::text_size);    // the confirm's OK: text size wins
    CHECK(g::TitleStep(false, false, true, false, 2, 1) == S::starting);
    CHECK(g::TitleStep(true, false, false, false, 0, 1) == S::starting);
    CHECK(g::TitleStep(true, false, false, false, 0, 0) == S::none);          // Continue's start type
    for (int kind : {0, 2, 4, 5, 7, 9, 10, 11})                      // other dialogs on the plain title
        CHECK(g::TitleStep(true, false, false, true, static_cast<std::uint8_t>(kind), 0xFF) == S::none);
    for (int bits = 0; bits < 16; ++bits)
        for (int kind = 0; kind <= 11; ++kind)
            for (int st : {0, 1, 0xFF}) {
                const bool mv = bits & 1, dv = bits & 2, tv = bits & 4, gv = bits & 8;
                const S s = g::TitleStep(mv, dv, tv, gv, static_cast<std::uint8_t>(kind), static_cast<std::uint8_t>(st));
                const S want = st == 1                       ? S::starting
                               : tv                          ? S::text_size
                               : dv && gv && kind == 2       ? S::confirm
                               : dv                          ? S::difficulty
                               : gv && (kind == 1 || kind == 3) ? S::dialog
                                                             : S::none;
                CHECK(s == want);
            }
    // AutoStart: every condition counts
    g::AutoStartIn as;
    as.invite_has_diff = as.key = as.sites_ok = as.label_on = true;
    as.diff = 3;
    as.plain_title = 1;
    CHECK(g::AutoStart(as));
    for (int d = 0; d <= 4; ++d) {
        g::AutoStartIn x = as;
        x.diff = d;
        CHECK(g::AutoStart(x));
    }
    {
        g::AutoStartIn x = as;
        x.invite_has_diff = false;
        CHECK(!g::AutoStart(x));
        x = as, x.diff = 5;
        CHECK(!g::AutoStart(x));
        x = as, x.diff = -1;
        CHECK(!g::AutoStart(x));
        x = as, x.key = false;
        CHECK(!g::AutoStart(x));
        x = as, x.sites_ok = false;
        CHECK(!g::AutoStart(x));
        x = as, x.plain_title = 0;
        CHECK(!g::AutoStart(x));
        x = as, x.plain_title = -1;
        CHECK(!g::AutoStart(x));
        x = as, x.label_on = false;
        CHECK(!g::AutoStart(x));
        x = as, x.done_for_id = true;
        CHECK(!g::AutoStart(x));
    }
}

void TestCoopRules() {
    namespace r = st::coop::rules;
    // The -2 follow-up (run 20261119-065746: 0.7 s after the title Continue, before a stable player) is not a Retry.
    CHECK(r::IsFollowUp(false, 1700, 1000, false, 0xF, -2, 0xF, -1));
    CHECK(r::IsFollowUp(true, 999999, 0, true, 4, -2, 0xF, -1));                 // no session: always part of a load
    CHECK(!r::IsFollowUp(false, 1000 + r::kFollowUpMs + 1, 1000, false, 0xF, -2, 0xF, -1));   // too late: a Retry
    CHECK(!r::IsFollowUp(false, 2000, 1000, true, 4, -2, 0xF, -1));             // a stable player since: a Retry
    CHECK(r::IsFollowUp(false, 2000, 1000, false, 4, 18, 4, 18));               // the same in-world Load again
    CHECK(!r::IsFollowUp(false, 2000, 1000, false, 4, 17, 4, 18));              // another slot: a new Load
    // Phases.
    CHECK(r::HostPhaseOf(false, false, false) == HostPhase::title);
    CHECK(r::HostPhaseOf(false, false, true) == HostPhase::loading);
    CHECK(r::HostPhaseOf(true, false, false) == HostPhase::loading);   // a session without a stable player
    CHECK(r::HostPhaseOf(true, true, true) == HostPhase::loading);     // the load is still pending
    CHECK(r::HostPhaseOf(true, true, false) == HostPhase::world);
    CHECK(r::GuestPhaseOf(GuestPhase::world, true, false) == GuestPhase::waiting);
    CHECK(r::GuestPhaseOf(GuestPhase::world, false, true) == GuestPhase::world);
    CHECK(r::GuestPhaseOf(GuestPhase::receiving, true, false) == GuestPhase::receiving);
    CHECK(r::NextGuestSlot(5) == 6 && r::NextGuestSlot(6) == 5 && r::NextGuestSlot(-1) == 5);
    // Late join.
    r::LateJoinIn in;
    in.connected = in.have_gstate = true;
    in.gstate_age_ms = 500;
    in.host_phase = HostPhase::world;
    in.gstate.phase = GuestPhase::waiting;
    CHECK(r::WantLateJoin(in) == r::LateJoin::waiting_partner);
    in.since_last_offer_ms = r::kReofferMs - 1;
    CHECK(r::WantLateJoin(in) == r::LateJoin::none);                     // at most once per kReofferMs
    in.since_last_offer_ms = 1e18;
    in.sender_busy = true;
    CHECK(r::WantLateJoin(in) == r::LateJoin::none);                     // an offer is running
    in.sender_busy = false;
    in.host_phase = HostPhase::loading;
    CHECK(r::WantLateJoin(in) == r::LateJoin::none);                     // only from the world
    in.host_phase = HostPhase::world;
    in.version_mismatch = true;
    CHECK(r::WantLateJoin(in) == r::LateJoin::none);
    in.version_mismatch = false;
    in.gstate_age_ms = 5000;
    CHECK(r::WantLateJoin(in) == r::LateJoin::none);                     // a stale GSTATE
    in.gstate_age_ms = 500;
    in.new_game_pending = true;
    CHECK(r::WantLateJoin(in) == r::LateJoin::none);                     // New Game: the first save comes instead
    in.new_game_pending = false;
    in.gstate.phase = GuestPhase::refused;
    CHECK(r::WantLateJoin(in) == r::LateJoin::none);
    in.gstate.phase = GuestPhase::loading;
    CHECK(r::WantLateJoin(in) == r::LateJoin::none);
    // In the world: the current one, or an older world.
    in.gstate.phase = GuestPhase::world;
    in.sender_done = true;
    in.current_counter = 3;
    in.current_sha = Sha256Of("x", 1);
    in.gstate.loaded_load_counter = 3;
    in.gstate.loaded_sha = in.current_sha;
    CHECK(r::WantLateJoin(in) == r::LateJoin::none);
    in.gstate.loaded_load_counter = 2;
    CHECK(r::WantLateJoin(in) == r::LateJoin::older_world);
    in.gstate.loaded_load_counter = 3;
    in.sender_done = false;   // the current offer failed or was aborted
    CHECK(r::WantLateJoin(in) == r::LateJoin::older_world);
    // A stale unanswered offer on reconnect.
    CHECK(r::StaleOnReconnect(HostPhase::world, true, Reason::title_continue));
    CHECK(r::StaleOnReconnect(HostPhase::world, true, Reason::late_join));
    CHECK(!r::StaleOnReconnect(HostPhase::world, true, Reason::in_world_load));   // the guest follows that load: resume
    CHECK(!r::StaleOnReconnect(HostPhase::world, false, Reason::title_continue)); // already answered: resume
    CHECK(!r::StaleOnReconnect(HostPhase::loading, true, Reason::title_continue)); // the host still loads it
    // The guest's title load waits for its title menu (boot, and after QuitGame).
    CHECK(!r::TitleReady(5000 + r::kTitleBootMs - 1, 5000, true, 5000));          // boot logos / notices: too early
    CHECK(r::TitleReady(5000 + r::kTitleBootMs, 5000, true, 5000));
    CHECK(!r::TitleReady(100000, 5000, false, 5000));                              // in the world: never the title load
    CHECK(!r::TitleReady(100000, 5000, true, 100000 - r::kTitleSettleMs + 1));     // just back at the title (QuitGame)
    CHECK(r::TitleReady(100000, 5000, true, 100000 - r::kTitleSettleMs));
    // The game's own title page seen (the native waiting title): kNativeTitleSettleMs on screen, long before the time rule.
    CHECK(!r::NativeTitleReady(20000, true, 0));                                     // no title page seen
    CHECK(!r::NativeTitleReady(20000 + r::kNativeTitleSettleMs - 1, true, 20000));   // the page just came up
    CHECK(r::NativeTitleReady(20000 + r::kNativeTitleSettleMs, true, 20000));
    CHECK(!r::NativeTitleReady(100000, false, 20000));                               // in the world: never
    CHECK(r::GuestTitleLoadReady(9000 + r::kNativeTitleSettleMs, 5000, true, 5000, 9000));    // the page: 4 s after the first tick
    CHECK(!r::GuestTitleLoadReady(9000 + r::kNativeTitleSettleMs - 1, 5000, true, 5000, 9000));
    CHECK(r::GuestTitleLoadReady(5000 + r::kTitleBootMs, 5000, true, 5000, 0));              // no page ever seen: the time backstop
    CHECK(!r::GuestTitleLoadReady(100000, 5000, false, 5000, 20000));
    // The newest save for the host's current world.
    const std::vector<r::SlotTime> slots = {{"autosave17", 900}, {"manualsave3", 100}, {"autosave2", 50}, {"quicksave0", 950}, {"autosave5", 1200}};
    bool own = true;
    CHECK(r::NewestCandidates(slots, false, 0, "", &own) == std::vector<std::string>({"autosave5", "quicksave0", "autosave17"}) && !own);
    CHECK(r::NewestCandidates(slots, true, 0, "") == std::vector<std::string>({"autosave5", "autosave17", "autosave2"}));
    // The host loaded manualsave3 at t=1000: only saves written since then belong to its world.
    CHECK(r::NewestCandidates(slots, false, 1000, "manualsave3", &own) == std::vector<std::string>({"autosave5"}) && !own);
    // Nothing written since the load (late join right after, or a Retry before the first autosave): the world's own slot,
    // never yesterday's autosave17.
    CHECK(r::NewestCandidates(slots, false, 1300, "manualsave3", &own) == std::vector<std::string>({"manualsave3"}) && own);
    CHECK(r::NewestCandidates(slots, true, 1300, "manualsave3", &own) == std::vector<std::string>({"manualsave3"}) && own);
    CHECK(r::NewestCandidates(slots, true, 1300, "manualsave9", &own).empty() && !own);   // that slot is gone: nothing
    CHECK(r::NewestCandidates(slots, true, 1300, "", &own).empty());
}

}  // namespace

// Round 32 D: story follow's pure rules (coop_rules.hpp).
void TestStoryFollowRules() {
    namespace r = st::coop::rules;
    r::StoryTrigger t;
    const std::uint32_t a = r::StoryKey(0x1111u, 1), b = r::StoryKey(0x2222u, 1), c = r::StoryKey(0x3333u, 1);
    CHECK(r::StoryKey(0x1111u, 1) != r::StoryKey(0x1111u, 2));   // the episode counts
    CHECK(r::StoryObserve(t, 0, a) == r::StoryEvent::none && t.have_base && !t.armed);   // the baseline
    CHECK(r::StoryObserve(t, 1000, a) == r::StoryEvent::none && !t.armed);
    // A save before any change is not offered.
    CHECK(r::StorySaveStarted(t, 1500, a) == r::StoryEvent::none && !t.snap);
    CHECK(!r::StorySaveFinished(t, true, 4, 3) && !t.queued);
    CHECK(r::StoryObserve(t, 2000, b) == r::StoryEvent::armed && t.armed && t.target == b && t.changes == 1);
    CHECK(r::StoryObserve(t, 3000, c) == r::StoryEvent::coalesced && t.target == c && t.changes == 2);
    // A save whose story at its start is not the target (the story moved again while it was written) is not offered.
    r::StorySaveStarted(t, 4000, c);
    CHECK(t.snap && t.snap_story == c);
    CHECK(r::StoryObserve(t, 4500, b) == r::StoryEvent::coalesced && t.target == b);
    CHECK(!r::StorySaveFinished(t, true, 4, 3) && t.armed && !t.queued);
    // A failed save, a quicksave, an unknown slot: not offered.
    r::StorySaveStarted(t, 5000, c);
    CHECK(!r::StorySaveFinished(t, false, 4, 3));
    r::StorySaveStarted(t, 5000, c);
    CHECK(!r::StorySaveFinished(t, true, 2, 0));
    r::StorySaveStarted(t, 5000, c);
    CHECK(!r::StorySaveFinished(t, true, 4, -1));
    // The target's save: queued, the partner's story is the target.
    r::StorySaveStarted(t, 6000, c);
    CHECK(r::StorySaveFinished(t, true, 1, 7) && t.queued && t.q_type == 1 && t.q_index == 7 && !t.armed && t.base == c);
    CHECK(!r::StoryDue(t, 6000, false) && t.queued);   // the partner cannot take it yet
    CHECK(r::StoryDue(t, 6000, true) && !t.queued && t.last_offer_ms == 6000);
    // The gap: a second matched save within 20 s waits, then goes.
    CHECK(r::StoryObserve(t, 7000, a) == r::StoryEvent::armed);
    // A change and its save in the same second: the save's start arms.
    r::StoryTrigger u;
    r::StoryObserve(u, 0, a);
    CHECK(r::StorySaveStarted(u, 500, b) == r::StoryEvent::armed && u.snap && r::StorySaveFinished(u, true, 4, 0) && u.queued);
    r::StorySaveStarted(t, 8000, a);
    CHECK(r::StorySaveFinished(t, true, 4, 9) && t.queued);
    CHECK(!r::StoryDue(t, 6000 + r::kStoryMinGapMs - 1, true) && r::StoryDue(t, 6000 + r::kStoryMinGapMs, true));
    // Back to the partner's story while armed: nothing to follow.
    CHECK(r::StoryObserve(t, 30000, b) == r::StoryEvent::armed && r::StoryObserve(t, 31000, a) == r::StoryEvent::back && !t.armed);
    // No save for kStoryNoSaveMs: told once.
    CHECK(r::StoryObserve(t, 40000, c) == r::StoryEvent::armed);
    CHECK(!r::StoryNoSave(t, 40000 + r::kStoryNoSaveMs - 1) && r::StoryNoSave(t, 40000 + r::kStoryNoSaveMs) && !r::StoryNoSave(t, 1e9));
    // The partner's story differs after a load: armed again on the current story.
    r::StoryTrigger m;
    r::StoryObserve(m, 0, a);
    r::StoryRearm(m, 100, a);
    CHECK(m.armed && m.target == a);
    r::StorySaveStarted(m, 200, a);
    CHECK(r::StorySaveFinished(m, true, 4, 1) && m.queued);
    // r25: the game's own quick save is kept, and offered when no other save of that story came in time.
    {
        const auto armed = [&](r::StoryTrigger& s) {
            r::StoryObserve(s, 0, a);
            r::StoryObserve(s, 1000, b);
            r::StorySaveStarted(s, 2000, b);
            CHECK(!r::StorySaveFinished(s, true, 2, 17) && s.quick && s.armed && !s.queued);
        };
        r::StoryTrigger s;
        armed(s);
        CHECK(!r::StoryQuickDue(s, 150000, 0, false) && !r::StoryQuickDue(s, 150000, 60000, false));  // a late quick save waits too
        CHECK(!r::StoryQuickDue(s, 209999, 60000, false) && !r::StoryQuickDue(s, 210000, 60000, true));  // a save or a cutscene: from the start
        CHECK(!r::StoryQuickDue(s, 211000, 60000, false) && !r::StoryQuickDue(s, 270999, 60000, false));
        CHECK(r::StoryQuickDue(s, 271000, 60000, false) && s.queued && s.q_type == 2 && s.q_index == 17 && !s.armed && !s.quick && s.base == b);
        CHECK(!r::StoryQuickDue(s, 272000, 60000, false) && r::StoryDue(s, 272000, true));
        r::StoryTrigger v;   // the autosave right after it: that one, once
        armed(v);
        r::StorySaveStarted(v, 5000, b);
        CHECK(r::StorySaveFinished(v, true, 4, 3) && v.q_type == 4 && !r::StoryQuickDue(v, 99000, 60000, false));
        r::StoryTrigger x;   // the story moved on: not that save
        armed(x);
        r::StoryObserve(x, 6000, c);
        CHECK(!r::StoryQuickDue(x, 99000, 60000, false) && !x.quick && x.armed);
        r::StoryTrigger y;   // a failed one, an unknown slot, one from before the change
        r::StoryObserve(y, 0, a);
        r::StoryObserve(y, 1000, b);
        r::StorySaveStarted(y, 2000, b);
        CHECK(!r::StorySaveFinished(y, false, 2, 1) && !y.quick);
        r::StorySaveStarted(y, 2000, b);
        CHECK(!r::StorySaveFinished(y, true, 2, -1) && !y.quick);
        CHECK(!r::StorySaveFinished(y, true, 2, 1) && !y.quick);
        r::StoryTrigger z;   // a section names its own save; a scene's resync takes one from after the scene
        armed(z);
        r::StorySectionArm(z, 3000, b, r::SectionArm::start);
        CHECK(!z.quick);
        r::StorySaveStarted(z, 4000, b);
        r::StorySaveFinished(z, true, 2, 5);
        CHECK(!r::StoryQuickDue(z, 99000, 60000, false));
        r::StorySectionArm(z, 5000, b, r::SectionArm::cut_resync);
        CHECK(!r::StoryQuickDue(z, 99000, 60000, false));
        r::StorySaveStarted(z, 6000, b);
        r::StorySaveFinished(z, true, 2, 6);
        CHECK(!r::StoryQuickDue(z, 99000, 60000, false) && r::StoryQuickDue(z, 159000, 60000, false) && z.q_index == 6);
    }
    // r25: a load that brings the same address and GUID.
    CHECK(r::LoadReachedWorld(true, true, false) && r::LoadReachedWorld(true, false, true));
    CHECK(!r::LoadReachedWorld(true, false, false) && !r::LoadReachedWorld(false, true, true));
    // Round 32 E: a section edge arms whatever the story; its save goes at once (no 20 s gap); the story back at the base does
    // not disarm it.
    {
        r::StoryTrigger s;
        r::StorySectionArm(s, 100, a, r::SectionArm::start);   // no base yet: the current story is it
        CHECK(s.have_base && s.base == a && s.armed && s.target == a && s.section == r::SectionArm::start && s.changes == 1);
        CHECK(r::StoryObserve(s, 200, a) == r::StoryEvent::none && s.armed);
        CHECK(r::StoryObserve(s, 300, b) == r::StoryEvent::coalesced && s.target == b);
        CHECK(r::StoryObserve(s, 400, a) == r::StoryEvent::coalesced && s.armed && s.target == a);   // not back: the section
        r::StorySaveStarted(s, 500, a);
        CHECK(r::StorySaveFinished(s, true, 1, 2) && s.queued && s.q_section == r::SectionArm::start && s.section == r::SectionArm::none);
        CHECK(r::StoryDue(s, 600, true) && s.last_offer_ms == 600);
        // the end, 1 s later: at once again
        r::StorySectionArm(s, 1000, a, r::SectionArm::end);
        CHECK(s.armed && s.section == r::SectionArm::end && !s.snap);
        r::StorySaveStarted(s, 1100, a);
        CHECK(r::StorySaveFinished(s, true, 1, 3) && s.q_section == r::SectionArm::end);
        CHECK(!r::StoryDue(s, 1200, false) && r::StoryDue(s, 1200, true));
        // a plain story change after it: the gap again
        CHECK(r::StoryObserve(s, 1300, c) == r::StoryEvent::armed && s.section == r::SectionArm::none);
        r::StorySaveStarted(s, 1400, c);
        CHECK(r::StorySaveFinished(s, true, 4, 0) && s.q_section == r::SectionArm::none);
        CHECK(!r::StoryDue(s, 1200 + r::kStoryMinGapMs - 1, true) && r::StoryDue(s, 1200 + r::kStoryMinGapMs, true));
        // a save that started before the edge is not the section's
        r::StoryTrigger e;
        r::StoryObserve(e, 0, a);
        r::StoryObserve(e, 10, b);
        r::StorySaveStarted(e, 20, b);
        r::StorySectionArm(e, 30, b, r::SectionArm::moved);
        CHECK(!r::StorySaveFinished(e, true, 1, 0) && e.armed && e.section == r::SectionArm::moved);
        CHECK(std::strcmp(r::SectionArmName(r::SectionArm::end), "section end") == 0 && r::SectionArmName(r::SectionArm::none)[0] == 0);
        // review fix: a cancelled entry drops its start arm (no section save later in the open world)
        r::StoryTrigger x;
        r::StoryObserve(x, 0, a);
        r::StorySectionArm(x, 100, a, r::SectionArm::start);
        CHECK(r::StorySectionCancel(x, a) && !x.armed && x.section == r::SectionArm::none);
        r::StorySaveStarted(x, 200, a);
        CHECK(!r::StorySaveFinished(x, true, 1, 0) && !x.queued);
        CHECK(!r::StorySectionCancel(x, a));   // nothing armed
        // the story itself moved meanwhile: still armed, as a plain story change (the gap again)
        r::StorySectionArm(x, 300, b, r::SectionArm::start);
        CHECK(r::StorySectionCancel(x, b) && x.armed && x.section == r::SectionArm::none && x.target == b);
        CHECK(r::StoryObserve(x, 400, a) == r::StoryEvent::back && !x.armed);   // and a "back" disarms it again
        // a section-start save already queued (written during the change): dropped
        r::StoryTrigger q;
        r::StoryObserve(q, 0, a);
        r::StorySectionArm(q, 100, a, r::SectionArm::start);
        r::StorySaveStarted(q, 200, a);
        CHECK(r::StorySaveFinished(q, true, 1, 0) && q.queued && q.q_section == r::SectionArm::start);
        CHECK(r::StorySectionCancel(q, a) && !q.queued && !r::StoryDue(q, 300, true));
        // an end or a moved arm is not an entry's
        r::StorySectionArm(q, 400, a, r::SectionArm::end);
        CHECK(!r::StorySectionCancel(q, a) && q.armed && q.section == r::SectionArm::end);
    }
    // Round 38 (G34): the host back in the world after his Retry arms a repatriation: the game's next save goes at once (no
    // gap), whatever the story; a cancelled section entry does not drop it.
    {
        r::StoryTrigger p;
        r::StoryObserve(p, 0, a);
        r::StorySaveStarted(p, 10, b);
        CHECK(r::StorySaveFinished(p, true, 4, 0) && r::StoryDue(p, 20, true));   // a story offer just went
        r::StorySectionArm(p, 1000, b, r::SectionArm::repatriation);   // the same story: armed all the same
        CHECK(p.armed && p.target == b && p.section == r::SectionArm::repatriation);
        CHECK(!r::StorySectionCancel(p, b) && p.armed && p.section == r::SectionArm::repatriation);
        r::StorySaveStarted(p, 2000, b);
        CHECK(r::StorySaveFinished(p, true, 4, 1) && p.queued && p.q_section == r::SectionArm::repatriation);
        CHECK(!r::StoryDue(p, 2100, false) && r::StoryDue(p, 2100, true) && p.last_offer_ms == 2100);   // 2 s after the last
        CHECK(std::strcmp(r::SectionArmName(r::SectionArm::repatriation), "repatriation") == 0);
        // a save written before the arm (during the Retry load) is not the repatriation's
        r::StoryTrigger w;
        r::StoryObserve(w, 0, a);
        r::StorySaveStarted(w, 10, a);
        r::StorySectionArm(w, 20, a, r::SectionArm::repatriation);
        CHECK(!r::StorySaveFinished(w, true, 4, 2) && w.armed);
    }
    // Round 38 (G34): the guest's teleport after the host's Retry: not before tp_at; at once when his STATE says world and his
    // pose is known; at the deadline his last known position, or none.
    {
        using T = r::RepatTp;
        const double at = 1000, until = at + r::kRepatTpMaxMs;
        CHECK(r::RepatriationTpStep(999, at, until, true, true) == T::wait);
        CHECK(r::RepatriationTpStep(1000, at, until, true, true) == T::go);
        CHECK(r::RepatriationTpStep(5000, at, until, false, true) == T::wait);    // his retry load not over yet
        CHECK(r::RepatriationTpStep(5000, at, until, true, false) == T::wait);    // no pose of his yet
        CHECK(r::RepatriationTpStep(until - 1, at, until, false, false) == T::wait);
        CHECK(r::RepatriationTpStep(until, at, until, false, true) == T::late);
        CHECK(r::RepatriationTpStep(until, at, until, true, false) == T::give_up);
        CHECK(r::RepatriationTpStep(until + 1e6, at, until, true, true) == T::go);
        static_assert(r::kRepatTpDelayMs > 0 && r::kRepatTpDelayMs < r::kRepatTpMaxMs);
        CHECK(std::strcmp(r::RepatTpName(T::go), "go") == 0 && std::strcmp(r::RepatTpName(T::late), "late") == 0);
        CHECK(std::strcmp(r::RepatTpName(T::give_up), "give up") == 0 && std::strcmp(r::RepatTpName(T::wait), "wait") == 0);
    }

    // The guest's gate.
    CHECK(r::StoryFollowBlock(0, true, false, false) == nullptr);
    CHECK(std::strcmp(r::StoryFollowBlock(0x48, true, false, false), "Cutscene") == 0);          // the bed scene
    CHECK(std::strcmp(r::StoryFollowBlock(0x8000000048ull, true, false, false), "PrivateRoom") == 0);   // the playable room
    CHECK(std::strcmp(r::StoryFollowBlock(1ull << 18, true, false, false), "Movie") == 0);
    CHECK(std::strcmp(r::StoryFollowBlock(1ull << 19, true, false, false), "InGameCutscene") == 0);
    CHECK(std::strcmp(r::StoryFollowBlock((1ull << 13) | 0x40, true, false, false), "Cutscene") == 0);   // a cutscene first
    CHECK(std::strcmp(r::StoryFollowBlock(1ull << 13, true, false, false), "GameOver") == 0);
    CHECK(std::strcmp(r::StoryFollowBlock(1ull << 2, true, false, false), "PauseMenu") == 0);
    CHECK(std::strcmp(r::StoryFollowBlock(1ull << 5, true, false, false), "HandcuffDevice") == 0);   // the cuff menu
    CHECK(std::strcmp(r::StoryFollowBlock(1ull << 22, true, false, false), "Loading") == 0);
    CHECK(std::strcmp(r::StoryFollowBlock(0, true, true, false), "Loading") == 0);
    CHECK(std::strcmp(r::StoryFollowBlock(0, true, false, true), "riding") == 0);
    CHECK(std::strcmp(r::StoryFollowBlock(0, false, false, false), "no game state") == 0);
    // round 39 (G43): one check per added bit, the drive and the game's in-danger flags
    {
        const struct {
            int bit;
            const char* name;
        } added[] = {{4, "BaggageSelect"}, {21, "RelocateBaggage"}, {23, "HeartmanRoom"}, {24, "Renovation"}, {25, "Onsen"},
                     {27, "CallingRadio"}, {30, "DirectIntoPrivateRoom"}, {34, "HiggsFight"}};
        for (const auto& ad : added) {
            const char* why = r::StoryFollowBlock(1ull << ad.bit, true, false, false);
            CHECK(why && std::strcmp(why, ad.name) == 0);
            CHECK(r::StoryCapHardBlock(1ull << ad.bit, true, false) == nullptr);   // never in the hard set (her down load)
        }
        // the cap: a radio call, the baggage menus, the onsen, the heartman room and renovation hold the clean gate only
        for (int bit : {4, 21, 23, 24, 25, 27}) CHECK(r::StoryCapBlock(1ull << bit, true, false) == nullptr);
        CHECK(std::strcmp(r::StoryFollowBlock(0, true, false, false, true), "driving") == 0);
        CHECK(std::strcmp(r::StoryFollowBlock(0, true, false, true, true), "riding") == 0);   // riding first
        CHECK(std::strcmp(r::StoryFollowBlock(0, true, false, false, false, r::kStoryCombat), "combat") == 0);
        CHECK(std::strcmp(r::StoryFollowBlock(0, true, false, false, false, r::kStoryCatcher), "BT catcher") == 0);
        CHECK(std::strcmp(r::StoryFollowBlock(0, true, false, false, false, r::kStoryCombat | r::kStoryCatcher), "combat") == 0);
        CHECK(std::strcmp(r::StoryFollowBlock(1ull << 2, true, false, false, false, r::kStoryCombat), "PauseMenu") == 0);  // a state first
        CHECK(std::strcmp(r::StoryFollowBlock(0x48, true, false, true, true, r::kStoryCombat), "Cutscene") == 0);
        CHECK(r::StoryFollowBlock(0, true, false, false, false, 0) == nullptr);
        CHECK(r::StoryCapBlock(0, true, false, false, false) == nullptr);
        // a fight in the open world never holds the cap (her countdown warns her)
        CHECK(r::StoryCapBlock(0, true, false) == nullptr);
    }
    // round 24 (r24): her boss state after the lock refused its order. The times are a tester's log (Order 16, id 130), in ms.
    {
        constexpr std::uint64_t kFight = 1ull << 15, kBeat = kFight | (1ull << 16) | (1ull << 58);
        r::BossEndTrack tr;
        CHECK(!r::BossEndStep(tr, 12100000, 0, 24, 3, 65));
        CHECK(!r::BossEndStep(tr, 12150000, kFight, 24, 3, 65));        // the fight: an older refusal (id 65) is not its own
        CHECK(!r::BossEndStep(tr, 12219590, kBeat, 24, 3, 65) && tr.id == 0);
        CHECK(r::BossEndStep(tr, 12226078, kBeat, 24, 4, 130) && tr.id == 130);
        CHECK(!r::BossEndStep(tr, 12229000, kBeat, 24, 5, 130) && tr.refused_ms == 12226078);   // asked again: the first one counts
        r::BossEndIn in;
        in.hers_known = in.hers_has = in.save_known = true;
        in.host = in.save = r::HostOrder::completed;
        in.her_main = 9, in.her_sub = 5, in.save_main = 10, in.save_sub = 5;
        in.now_ms = 12226109;
        CHECK(r::BossEndHeld(tr, in) != nullptr);                       // 31 ms after it: her ending scene begins
        in.now_ms = 12226078 + r::kBossEndSettleMs - 1;
        CHECK(r::BossEndHeld(tr, in) != nullptr);
        in.now_ms = 12226078 + r::kBossEndSettleMs;
        CHECK(r::BossEndHeld(tr, in) == nullptr);
        in.now_ms = 12296140;                                          // his save #29 waits
        CHECK(r::BossEndHeld(tr, in) == nullptr);
        // the gate and the cap: held without the rule (v1.5.0's deadlock), free with it; her ending scene and a menu still hold them
        CHECK(std::strcmp(r::StoryFollowBlock(kBeat, true, false, false), "BossBattle") == 0 && std::strcmp(r::StoryCapBlock(kBeat, true, false), "BossBattle") == 0);
        CHECK(r::StoryFollowBlock(r::BossEndGs(kBeat), true, false, false) == nullptr && r::StoryCapBlock(r::BossEndGs(kBeat), true, false) == nullptr);
        CHECK(std::strcmp(r::StoryFollowBlock(r::BossEndGs(kBeat | 0x40), true, false, false), "Cutscene") == 0);
        CHECK(std::strcmp(r::StoryCapBlock(r::BossEndGs(kBeat | 0x40), true, false), "Cutscene") == 0);
        CHECK(std::strcmp(r::StoryCapBlock(r::BossEndGs(kBeat | (1ull << 11)), true, false), "Result") == 0);
        CHECK(std::strcmp(r::StoryCapBlock(r::BossEndGs((1ull << 34) | kFight), true, false), "HiggsFight") == 0);   // Higgs only once beaten
        CHECK(r::StoryCapBlock(r::BossEndGs((1ull << 34) | kBeat), true, false) == nullptr);
        // every other input holds
        auto held = [&](void (*f)(r::BossEndIn&)) {
            r::BossEndIn x = in;
            f(x);
            return r::BossEndHeld(tr, x) != nullptr;
        };
        CHECK(held([](r::BossEndIn& x) { x.host = r::HostOrder::unknown; }));   // an older host, a lost link, a full list
        CHECK(held([](r::BossEndIn& x) { x.host = r::HostOrder::open; }));      // he still fights (or did his Retry)
        CHECK(held([](r::BossEndIn& x) { x.hers_known = false; }));
        CHECK(held([](r::BossEndIn& x) { x.hers_has = false; }));      // a standard order (the wide lock)
        CHECK(held([](r::BossEndIn& x) { x.save_known = false; }));
        CHECK(held([](r::BossEndIn& x) { x.save = r::HostOrder::open; }));      // ahead of her story, but from before he completed it
        CHECK(held([](r::BossEndIn& x) { x.save = r::HostOrder::unknown; }));
        CHECK(held([](r::BossEndIn& x) { x.save_main = 9; }));         // a save of the same story
        CHECK(held([](r::BossEndIn& x) { x.save_main = 11, x.save_sub = 4; }));   // not simply ahead
        // the waiting save is from before her fight's end (it came while she fought): given up only when the host's newer one waits
        {
            r::BossEndIn old = in;
            old.save_main = 9;
            CHECK(!r::BossEndStale(tr, old));                          // nothing newer is told
            old.host_waits = true;
            CHECK(r::BossEndStale(tr, old));
            old.host = r::HostOrder::open;
            CHECK(!r::BossEndStale(tr, old));                          // he still fights
            old = in, old.host_waits = true;
            CHECK(!r::BossEndStale(tr, old));                          // the save is from after the fight and ahead: it loads
            old.save_main = 9, old.save_sub = 6, old.save = r::HostOrder::open;   // review: ahead by a sub order he completed before
            CHECK(r::BossEndHeld(tr, old) != nullptr && r::BossEndStale(tr, old));
            old.save = r::HostOrder::unknown;                          // his story of that save was never seen here
            CHECK(r::BossEndHeld(tr, old) != nullptr && r::BossEndStale(tr, old));
            old.host_waits = false;
            CHECK(!r::BossEndStale(tr, old));                          // nothing newer is told: kept
            old = in, old.host_waits = true;
            old.save_known = false;
            CHECK(!r::BossEndStale(tr, old));
            old = in, old.save_main = 9, old.host_waits = true;
            CHECK(!r::BossEndStale(r::BossEndTrack{}, old));           // a live fight
        }
        // a fight that runs: no refusal in it
        r::BossEndTrack live;
        r::BossEndStep(live, 1000, kFight, 24, 4, 130);
        r::BossEndStep(live, 60000, kFight, 24, 4, 130);
        CHECK(live.id == 0 && r::BossEndHeld(live, in) != nullptr);
        // review: an order refused while only BossBattle is up (her boss still fights) is no end, not even once the boss is beaten later
        CHECK(!r::BossEndStep(live, 61000, kFight, 24, 5, 65) && live.id == 0 && r::BossEndHeld(live, in) != nullptr);
        CHECK(!r::BossEndStep(live, 62000, kBeat, 24, 5, 65) && live.id == 0 && r::BossEndHeld(live, in) != nullptr);
        CHECK(r::BossEndStep(live, 63000, kBeat, 24, 6, 130) && live.id == 130);
        {
            r::BossEndTrack odd = tr;
            odd.bits = kFight;                                         // never without AfterBeatBoss
            CHECK(r::BossEndHeld(odd, in) != nullptr);
        }
        // the host's orders by his done crc (ORD1), against the crc a save was made with (STORY)
        {
            using HO = r::HostOrder;
            const std::uint32_t both[] = {130, 65}, boss[] = {130}, next[] = {140}, sub65[] = {65};
            r::HostOrderBook hb;
            HO sv = HO::open;
            CHECK(r::HostOrderAt(hb, 130, 1, &sv) == HO::unknown && sv == HO::unknown);
            hb.Note(0xA, both, 2, false, nullptr, 0);
            CHECK(r::HostOrderAt(hb, 130, 0xA, &sv) == HO::open && sv == HO::open);
            hb.Note(0xB, boss, 1, false, sub65, 1);                     // his sub order done: that save is from before the boss's end
            CHECK(r::HostOrderAt(hb, 65, 0xB, &sv) == HO::completed && sv == HO::completed);
            CHECK(r::HostOrderAt(hb, 130, 0xB, &sv) == HO::open && sv == HO::open);
            hb.Note(0xC, next, 1, false, boss, 1);                      // the boss order done, named
            hb.Note(0xC, next, 1, false, nullptr, 0);                   // ... and no longer named (30 s)
            CHECK(r::HostOrderAt(hb, 130, 0xC, &sv) == HO::completed && sv == HO::completed);
            CHECK(r::HostOrderAt(hb, 130, 0xB, &sv) == HO::completed && sv == HO::open);
            CHECK(r::HostOrderAt(hb, 130, 0xDD, &sv) == HO::completed && sv == HO::unknown);
            // a full list: known by the name only, and it stays known
            const std::uint32_t six[] = {1, 2, 3, 4, 5, 6};
            r::HostOrderBook f;
            f.Note(0xA, six, 6, true, nullptr, 0);
            CHECK(r::HostOrderAt(f, 130, 0xA, &sv) == HO::unknown && sv == HO::unknown);
            f.Note(0xB, six, 6, true, boss, 1);
            f.Note(0xB, six, 6, true, nullptr, 0);
            f.Note(0xE, six, 6, true, nullptr, 0);                     // another order done since
            CHECK(r::HostOrderAt(f, 130, 0xE, &sv) == HO::completed && sv == HO::completed);
            CHECK(r::HostOrderAt(f, 130, 0xA, &sv) == HO::completed && sv == HO::unknown);
            // gone from the list with the same crc and no name: failed, not completed; named: the crc moved first
            r::HostOrderBook g;
            g.Note(0xA, boss, 1, false, nullptr, 0);
            g.Note(0xA, nullptr, 0, false, nullptr, 0);
            CHECK(r::HostOrderAt(g, 130, 0xA, &sv) == HO::open);
            g.Note(0xB, boss, 1, false, nullptr, 0);
            g.Note(0xB, nullptr, 0, false, boss, 1);
            CHECK(r::HostOrderAt(g, 130, 0xB, &sv) == HO::completed && sv == HO::completed);
            // his Retry: the order again in progress, even while its completion is still named
            g.Note(0xA, boss, 1, false, boss, 1);
            CHECK(r::HostOrderAt(g, 130, 0xA, &sv) == HO::open && sv == HO::open);
            g.Note(0xF, nullptr, 0, false, boss, 1);
            g.Note(0xF, boss, 1, false, nullptr, 0);
            CHECK(r::HostOrderAt(g, 130, 0xF, &sv) == HO::open && sv == HO::open);
            // the book keeps the newest stories
            for (std::uint32_t i = 0; i < 20; ++i) hb.Note(0x100 + i, next, 1, false, nullptr, 0);
            CHECK(hb.n == r::HostOrderBook::kEntries && r::HostOrderAt(hb, 130, 0xB, &sv) == HO::completed && sv == HO::unknown);
            CHECK(r::HostOrderAt(hb, 130, 0x113, &sv) == HO::completed && sv == HO::completed);
            CHECK(r::HostOrderAt(hb, 0, 0x113, &sv) == HO::unknown && r::HostOrderAt(hb, 0x100000082ull, 0x113, &sv) == HO::unknown);
        }
        // a second phase (AfterBeatBoss off, BossBattle stays; or BossBattle again), another world, the state over: all start over
        r::BossEndTrack p = tr;
        r::BossEndStep(p, 12300000, kFight, 24, 5, 130);
        CHECK(p.id == 0 && r::BossEndHeld(p, in) != nullptr);
        p = tr;
        r::BossEndStep(p, 12300000, 1ull << 16, 24, 5, 130);
        CHECK(p.id == 130);                                            // BossBattle off alone: still the same end
        r::BossEndStep(p, 12301000, kBeat, 24, 5, 130);
        CHECK(p.id == 0);
        p = tr;
        r::BossEndStep(p, 12300000, kBeat, 25, 5, 130);
        CHECK(p.id == 0);
        p = tr;
        r::BossEndStep(p, 12300000, 0, 24, 5, 130);
        CHECK(p.id == 0 && r::BossEndHeld(p, in) != nullptr);
    }
    // review fix: the cap's never-cut-into set (also the re-check just before the load call after a cap)
    CHECK(std::strcmp(r::StoryCapBlock(0, false, false), "no game state") == 0);   // nothing known: never loaded
    CHECK(r::StoryCapBlock(0, true, false) == nullptr);
    // round 39 (G43): the cap no longer cuts into a menu or the playable private room (they were loaded at the cap before)
    CHECK(std::strcmp(r::StoryCapBlock(1ull << 2, true, false), "PauseMenu") == 0);
    CHECK(std::strcmp(r::StoryCapBlock(0x8000000048ull, true, false), "PrivateRoom") == 0);   // the playable private room
    {
        const struct {
            int bit;
            const char* name;
        } never[] = {{15, "BossBattle"}, {16, "AfterBeatBoss"}, {34, "HiggsFight"}, {11, "Result"}, {0, "TerminalOperation"},
                     {1, "TerminalOperationSimple"}, {2, "PauseMenu"}, {3, "PrivateRoom"}, {30, "DirectIntoPrivateRoom"},
                     {39, "StayPrivateRoom"}, {5, "HandcuffDevice"}};
        for (const auto& n : never) {
            const char* why = r::StoryCapBlock(1ull << n.bit, true, false);
            CHECK(why && std::strcmp(why, n.name) == 0);
            CHECK(r::StoryCapHardBlock(1ull << n.bit, true, false) == nullptr);   // her down load is never held by these
            const char* clean = r::StoryFollowBlock(1ull << n.bit, true, false, false);
            CHECK(clean != nullptr);                                              // the clean gate holds them too
        }
        CHECK(std::strcmp(r::StoryCapBlock(0, true, false, true, false), "riding") == 0);
        CHECK(std::strcmp(r::StoryCapBlock(0, true, false, false, true), "driving") == 0);
        CHECK(std::strcmp(r::StoryCapBlock((1ull << 9) | (1ull << 15), true, false), "KnotSpace") == 0);   // the hard set first
        CHECK(std::strcmp(r::StoryCapBlock(1ull << 15, true, false, true, true), "BossBattle") == 0);
        CHECK(std::strcmp(r::StoryCapBlock(0x48 | (1ull << 0), true, false), "Cutscene") == 0);
        // her down load: KnotSpace plus a boss fight, a ride: the hard set's rest is empty (the Seam alone holds it)
        CHECK(r::StoryCapHardBlock((1ull << 15) | (1ull << 2), true, false) == nullptr);
        CHECK(std::strcmp(r::StoryCapHardBlock((1ull << 9) | (1ull << 15), true, false), "KnotSpace") == 0);
        CHECK(std::strcmp(r::StoryCapHardBlock(0, false, false), "no game state") == 0);
        CHECK(std::strcmp(r::StoryCapHardBlock(0, true, true), "Loading") == 0);
        CHECK(std::strcmp(r::StoryCapHardBlock(1ull << 26, true, false), "Setup") == 0);
    }
    CHECK(std::strcmp(r::StoryCapBlock(0x48, true, false), "Cutscene") == 0);
    CHECK(std::strcmp(r::StoryCapBlock(1ull << 9, true, false), "KnotSpace") == 0);
    CHECK(std::strcmp(r::StoryCapBlock(1ull << 12, true, false), "FastTravel") == 0);
    CHECK(std::strcmp(r::StoryCapBlock(1ull << 13, true, false), "GameOver") == 0);
    CHECK(std::strcmp(r::StoryCapBlock(1ull << 14, true, false), "Faint") == 0);
    CHECK(std::strcmp(r::StoryCapBlock(1ull << 17, true, false), "Annihilation") == 0);
    CHECK(std::strcmp(r::StoryCapBlock(1ull << 29, true, false), "AreaChanging") == 0);
    CHECK(std::strcmp(r::StoryCapBlock(1ull << 26, true, false), "Setup") == 0);
    CHECK(std::strcmp(r::StoryCapBlock(0, true, true), "Loading") == 0);
    using G = r::StoryGate;
    CHECK(r::StoryFollowGate(1000, 1000, 1000, 120000, false, false) == G::wait);    // just arrived
    CHECK(r::StoryFollowGate(5999, 1000, 1000, 120000, false, false) == G::wait);    // the banner 5 s
    CHECK(r::StoryFollowGate(6000, 1000, 1000, 120000, false, false) == G::load);
    CHECK(r::StoryFollowGate(6000, 1000, 3500, 120000, false, false) == G::wait);    // clean 2.5 s only
    CHECK(r::StoryFollowGate(6500, 1000, 3500, 120000, false, false) == G::load);
    CHECK(r::StoryFollowGate(60000, 1000, 0, 120000, false, false) == G::wait);      // never clean, under the cap
    CHECK(r::StoryFollowGate(121000, 1000, 0, 120000, false, false) == G::load_cap);
    CHECK(r::StoryFollowGate(500000, 1000, 0, 120000, true, false) == G::wait);      // never into a cutscene
    CHECK(r::StoryFollowGate(500000, 1000, 0, 120000, false, true) == G::wait);      // never into a load
    // round 39 (G43): the cap's 10 s countdown (with count_since)
    {
        double cs = 0;
        CHECK(r::StoryFollowGate(6000, 1000, 1000, 10000, false, false, &cs) == G::load && cs == 0);   // clean before the cap: at once
        CHECK(r::StoryFollowGate(10999, 1000, 0, 10000, false, false, &cs) == G::wait && cs == 0);     // under the cap
        CHECK(r::StoryFollowGate(11000, 1000, 0, 10000, true, false, &cs) == G::wait && cs == 0);      // at the cap, blocked: no countdown
        CHECK(r::StoryFollowGate(30000, 1000, 0, 10000, true, false, &cs) == G::wait && cs == 0);      // still blocked (a ride)
        CHECK(r::StoryFollowGate(31000, 1000, 0, 10000, false, false, &cs) == G::countdown && cs == 31000);   // she left it
        CHECK(r::StoryFollowGate(35000, 1000, 32000, 10000, false, false, &cs) == G::countdown && cs == 31000);  // clean 3 s: still counts
        CHECK(r::StoryFollowGate(40999, 1000, 32000, 10000, false, false, &cs) == G::countdown);
        CHECK(r::StoryFollowGate(41000, 1000, 32000, 10000, false, false, &cs) == G::load_cap);       // 10 s after it started
        cs = 0;
        CHECK(r::StoryFollowGate(31000, 1000, 0, 10000, false, false, &cs) == G::countdown && cs == 31000);
        CHECK(r::StoryFollowGate(36000, 1000, 0, 10000, true, false, &cs) == G::wait && cs == 0);      // a block stops it
        CHECK(r::StoryFollowGate(37000, 1000, 0, 10000, false, false, &cs) == G::countdown && cs == 37000);   // again from 10 s
        CHECK(r::StoryFollowGate(46999, 1000, 0, 10000, false, false, &cs) == G::countdown);
        CHECK(r::StoryFollowGate(47000, 1000, 0, 10000, false, false, &cs) == G::load_cap);
        CHECK(r::StoryFollowGate(47000, 1000, 0, 10000, false, true, &cs) == G::wait && cs == 0);      // a load stops it too
        CHECK(r::StoryCountdownLeft(31000, 31000) == 10 && r::StoryCountdownLeft(31001, 31000) == 10);
        CHECK(r::StoryCountdownLeft(40500, 31000) == 1 && r::StoryCountdownLeft(45000, 31000) == 1 && r::StoryCountdownLeft(31000, 0) == 0);
        CHECK(r::StoryCountdownLeft(36000, 31000) == 5);
        CHECK(r::StoryCountdownBanner("Kim", 7) == "Syncing story with Kim in 7 s: their save loads then");
        static_assert(r::kStoryCapCountdownMs == 10000);
    }
}

// Round 39 (M5 G42): the orders in progress in the story key (an order start or fail arms the trigger), the order diff, the
// follow save's safe point and its steps.
// Round 39 (M5 G44): the world progress in the trigger's key. A change of it alone (the major key as the partner's) arms a
// low-priority follow, offered at most once per the larger gap; a story change joining it makes it a normal one.
void TestStoryLowRules() {
    namespace r = st::coop::rules;
    const std::uint32_t major = r::StoryKey(0x1111u, 2), major2 = r::StoryKey(0x2222u, 2);
    const std::uint32_t p0 = major ^ st::storyrules::ProgressMix(0xAAAAu), p1 = major ^ st::storyrules::ProgressMix(0xBBBBu);
    const double gap = 120000;
    {
        r::StoryTrigger t;
        CHECK(r::StoryObserve(t, 0, p0, major) == r::StoryEvent::none && !r::StoryLow(t));
        CHECK(r::StoryObserve(t, 1000, p1, major) == r::StoryEvent::armed && r::StoryLow(t));   // the world progress alone
        r::StorySaveStarted(t, 2000, p1, major);
        CHECK(r::StorySaveFinished(t, true, 4, 1) && t.queued && t.q_low && t.base == p1 && t.base_major == major);
        CHECK(r::StoryGapMs(t, gap) == gap && r::StoryGapMs(t, 0) == r::kStoryMinGapMs);
        CHECK(t.last_offer_ms < -1e17);   // no offer yet: the first one goes at once
        t.last_offer_ms = 0;              // an offer at 0: due once 120 s are over (not at 20 s)
        CHECK(!r::StoryDue(t, r::kStoryMinGapMs, true, gap) && t.queued);
        CHECK(!r::StoryDue(t, gap - 1, true, gap) && r::StoryDue(t, gap, true, gap) && !t.queued && !t.q_low && t.last_offer_ms == gap);
        // A low one less than 120 s after a normal offer waits for the 120 s.
        CHECK(r::StoryObserve(t, gap + 1000, p0, major) == r::StoryEvent::armed && r::StoryLow(t));
        r::StorySaveStarted(t, gap + 2000, p0, major);
        CHECK(r::StorySaveFinished(t, true, 1, 3) && t.q_low);
        CHECK(!r::StoryDue(t, gap + r::kStoryMinGapMs, true, gap) && r::StoryDue(t, 2 * gap, true, gap));
        // Back to the partner's world progress while armed: nothing to follow.
        CHECK(r::StoryObserve(t, 3 * gap, p1, major) == r::StoryEvent::armed && r::StoryLow(t));
        CHECK(r::StoryObserve(t, 3 * gap + 1000, p0, major) == r::StoryEvent::back && !t.armed && !r::StoryLow(t));
    }
    {   // A story change joins a low arm: a normal one (the 20 s gap), and it stays normal.
        r::StoryTrigger t;
        r::StoryObserve(t, 0, p0, major);
        CHECK(r::StoryObserve(t, 1000, p1, major) == r::StoryEvent::armed && r::StoryLow(t));
        const std::uint32_t s2 = major2 ^ st::storyrules::ProgressMix(0xBBBBu);
        CHECK(r::StoryObserve(t, 2000, s2, major2) == r::StoryEvent::coalesced && !r::StoryLow(t));
        r::StorySaveStarted(t, 3000, s2, major2);
        CHECK(r::StorySaveFinished(t, true, 4, 2) && t.queued && !t.q_low && r::StoryGapMs(t, gap) == r::kStoryMinGapMs);
        CHECK(r::StoryDue(t, r::kStoryMinGapMs, true, gap));
    }
    {   // Review (round 39): a normal save still queued (inside the 20 s gap) is replaced by a low arm's save: it stays normal.
        r::StoryTrigger t;
        r::StoryObserve(t, 0, p0, major);
        const std::uint32_t s2 = major2 ^ st::storyrules::ProgressMix(0xAAAAu), s3 = major2 ^ st::storyrules::ProgressMix(0xCCCCu);
        t.last_offer_ms = 10000;
        CHECK(r::StoryObserve(t, 15000, s2, major2) == r::StoryEvent::armed && !r::StoryLow(t));
        r::StorySaveStarted(t, 15500, s2, major2);
        CHECK(r::StorySaveFinished(t, true, 4, 1) && t.queued && !t.q_low);
        CHECK(!r::StoryDue(t, 25000, false, gap) && t.queued);   // the partner is busy: still queued
        CHECK(r::StoryObserve(t, 26000, s3, major2) == r::StoryEvent::armed && r::StoryLow(t));
        r::StorySaveStarted(t, 27000, s3, major2);
        CHECK(r::StorySaveFinished(t, true, 4, 2) && t.queued && !t.q_low && t.q_index == 2);
        CHECK(r::StoryGapMs(t, gap) == r::kStoryMinGapMs && r::StoryDue(t, 35000, true, gap));
    }
    {   // A normal arm whose story goes back while the world progress moved: low from then on.
        r::StoryTrigger t;
        r::StoryObserve(t, 0, p0, major);
        const std::uint32_t s2 = major2 ^ st::storyrules::ProgressMix(0xAAAAu);
        CHECK(r::StoryObserve(t, 1000, s2, major2) == r::StoryEvent::armed && !r::StoryLow(t));
        CHECK(r::StoryObserve(t, 2000, p1, major) == r::StoryEvent::coalesced && r::StoryLow(t));
    }
    {   // A section's arm and a re-arm are never low; the older one-key calls never are either.
        r::StoryTrigger t;
        r::StoryObserve(t, 0, p0, major);
        r::StorySectionArm(t, 1000, p0, r::SectionArm::start, major);
        CHECK(t.armed && !r::StoryLow(t));
        r::StoryTrigger u;
        r::StoryObserve(u, 0, p0, major);
        r::StoryRearm(u, 1000, p0, major);
        CHECK(u.armed && !r::StoryLow(u));
        r::StorySaveStarted(u, 2000, p0, major);
        CHECK(r::StorySaveFinished(u, true, 4, 0) && !u.q_low);
        r::StoryTrigger v;
        r::StoryObserve(v, 0, p0);
        CHECK(r::StoryObserve(v, 1000, p1) == r::StoryEvent::armed && !r::StoryLow(v));
        // story_progress_gap_s 0 (the progress not folded: full == major): never low.
        r::StoryTrigger w;
        r::StoryObserve(w, 0, major, major);
        CHECK(r::StoryObserve(w, 1000, major2, major2) == r::StoryEvent::armed && !r::StoryLow(w));
    }
}

void TestFollowSaveRules() {
    namespace r = st::coop::rules;
    const std::uint64_t a2[] = {60, 65}, b2[] = {65, 60}, c3[] = {60, 65, 320}, one[] = {60};
    // ProgressKey: order-independent, 0 for none, another set another key.
    CHECK(r::ProgressKey(nullptr, 0) == 0 && r::ProgressKey(a2, 0) == 0 && r::ProgressKey(nullptr, 3) == 0);
    CHECK(r::ProgressKey(a2, 2) != 0 && r::ProgressKey(a2, 2) == r::ProgressKey(b2, 2));
    CHECK(r::ProgressKey(a2, 2) != r::ProgressKey(c3, 3) && r::ProgressKey(a2, 2) != r::ProgressKey(one, 1));
    // The trigger (the host's key folds them): a start (done_crc unchanged) arms it, a fail right after coalesces, the set
    // back as the partner has it disarms; a completion (done_crc moves) arms as before.
    {
        const std::uint32_t done = 0x1234ABCDu;
        const std::uint32_t base = r::StoryKey(done ^ r::ProgressKey(a2, 2), 3);
        const std::uint32_t started = r::StoryKey(done ^ r::ProgressKey(c3, 3), 3);
        const std::uint32_t failed = r::StoryKey(done ^ r::ProgressKey(one, 1), 3);
        const std::uint32_t completed = r::StoryKey((done ^ 0x55u) ^ r::ProgressKey(one, 1), 3);
        CHECK(base != started && base != failed && started != failed && failed != completed);
        r::StoryTrigger t;
        CHECK(r::StoryObserve(t, 0, base) == r::StoryEvent::none && !t.armed);
        CHECK(r::StoryObserve(t, 1000, started) == r::StoryEvent::armed && t.armed && t.target == started);
        CHECK(r::StoryObserve(t, 2000, failed) == r::StoryEvent::coalesced && t.changes == 2 && t.target == failed);
        CHECK(r::StoryObserve(t, 3000, base) == r::StoryEvent::back && !t.armed);
        CHECK(r::StoryObserve(t, 4000, completed) == r::StoryEvent::armed);
        // the follow save's own save matches the target: queued, offered after the gap
        r::StorySaveStarted(t, 9000, completed);
        CHECK(r::StorySaveFinished(t, true, 4, 1) && t.queued && !t.armed && t.base == completed);
        CHECK(r::StoryDue(t, 9100, true) && !t.queued);
    }
    // DiffOrders / OrderEdgeName.
    {
        r::OrderEdge e = r::DiffOrders(a2, 2, 7, c3, 3, 7);
        CHECK(e.started == 1 && e.ended == 0 && !e.completed && e.start_id == 320 && r::AnyOrderEdge(e));
        CHECK(std::strcmp(r::OrderEdgeName(e), "started") == 0);
        e = r::DiffOrders(c3, 3, 7, a2, 2, 7);
        CHECK(e.ended == 1 && e.end_id == 320 && !e.completed && std::strcmp(r::OrderEdgeName(e), "failed or cancelled") == 0);
        e = r::DiffOrders(c3, 3, 7, a2, 2, 8);
        CHECK(e.completed && std::strcmp(r::OrderEdgeName(e), "completed") == 0);
        const std::uint64_t next[] = {60, 65, 321};
        e = r::DiffOrders(c3, 3, 7, next, 3, 8);
        CHECK(e.started == 1 && e.ended == 1 && e.completed && std::strcmp(r::OrderEdgeName(e), "completed (and another started)") == 0);
        e = r::DiffOrders(c3, 3, 7, next, 3, 7);
        CHECK(std::strcmp(r::OrderEdgeName(e), "changed (one started, one ended)") == 0);
        e = r::DiffOrders(a2, 2, 7, b2, 2, 7);   // the same set in another order: nothing
        CHECK(!r::AnyOrderEdge(e) && std::strcmp(r::OrderEdgeName(e), "none") == 0);
        e = r::DiffOrders(nullptr, 0, 7, one, 1, 7);
        CHECK(e.started == 1 && e.start_id == 60);
    }
    // The safe point.
    CHECK(r::FollowSaveBlock(0, true, false, false, false) == nullptr && r::FollowSaveBlock(0, true, false, false, false, false) == nullptr);
    CHECK(std::strcmp(r::FollowSaveBlock(0, true, false, false, false, true), "hanging on the rope") == 0);  // v1.5.0, the Fun modes
    CHECK(std::strcmp(r::FollowSaveBlock(0, false, false, false, false), "no game state") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(0x48, true, false, false, false), "Cutscene") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 18, true, false, false, false), "Movie") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 0, true, false, false, false), "TerminalOperation") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 2, true, false, false, false), "PauseMenu") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 3, true, false, false, false), "PrivateRoom") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 13, true, false, false, false), "GameOver") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 15, true, false, false, false), "BossBattle") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 34, true, false, false, false), "HiggsFight") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 27, true, false, false, false), "CallingRadio") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 29, true, false, false, false), "AreaChanging") == 0);
    // round 47 (M13 G112): the ending's memories and staff roll hold the follow save; the post-game return arm's name
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 51, true, false, false, false), "MemoriesOfCliff") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 52, true, false, false, false), "EndingStaffRoll") == 0);
    CHECK(std::strcmp(r::SectionArmName(r::SectionArm::postgame), "post-game return") == 0);
    // GitHub issue #2 r5 stage 3: the guest's RESYNC arms the trigger as a section's: its save is offered at once (no gap)
    CHECK(std::strcmp(r::SectionArmName(r::SectionArm::cut_resync), "cut resync") == 0 && static_cast<int>(r::SectionArm::cut_resync) == 6);
    {
        r::StoryTrigger t;
        r::StoryObserve(t, 0, 0x1234u, 0x1234u);
        r::StorySectionArm(t, 1000, 0x1234u, r::SectionArm::cut_resync, 0x1234u);   // whatever the story (unchanged)
        CHECK(t.armed && t.section == r::SectionArm::cut_resync && !r::StoryLow(t));
        r::StorySaveStarted(t, 5000, 0x1234u, 0x1234u);
        CHECK(r::StorySaveFinished(t, true, 4, 2) && t.q_section == r::SectionArm::cut_resync && r::StoryGapMs(t, 120000) == 0);
        t.last_offer_ms = 4000;   // an offer 1 s ago: the resync's save still goes at once
        CHECK(r::StoryDue(t, 5000, true));
    }
    static_assert(r::kCutResyncQuietMs >= 2000 && r::kCutResyncQuietMs < r::kFollowSaveMaxMs, "the resync's quiet wait after the host's cut");
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 42, true, false, false, false), "PlayerDied") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(0, true, true, false, false), "Loading") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(0, true, false, true, false), "riding") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(0, true, false, false, true), "driving") == 0);
    CHECK(std::strcmp(r::FollowSaveBlock(1ull << 2, true, true, true, true), "PauseMenu") == 0);   // the game state first
    // The steps.
    using S = r::FollowSaveStep;
    {
        r::FollowSave f;
        CHECK(r::FollowSaveTick(f, 0, true, true, false, nullptr) == S::idle);
        r::FollowSaveEdge(f, 1000);
        CHECK(f.pending && f.edges == 1);
        CHECK(r::FollowSaveTick(f, 1000, true, true, false, nullptr) == S::wait);    // the settle (the game's own save may come)
        CHECK(r::FollowSaveTick(f, 3999, true, true, false, nullptr) == S::wait);
        CHECK(r::FollowSaveTick(f, 4000, true, true, false, nullptr) == S::post);    // settled, clean 3 s already
        r::FollowSaveEdge(f, 4100);                                                    // a second edge coalesces
        CHECK(f.edges == 2 && f.edge_ms == 1000);
        r::FollowSavePosted(f, 4000, true);
        CHECK(f.posts == 1 && f.posted_ms == 4000);
        CHECK(r::FollowSaveTick(f, 4500, true, true, false, nullptr) == S::wait);    // not taken up yet
        CHECK(r::FollowSaveTick(f, 5000, true, true, true, nullptr) == S::wait && f.posted_busy);   // the game saves it
        CHECK(r::FollowSaveTick(f, 8000, false, true, false, nullptr) == S::done && !f.pending);    // its save matched
        CHECK(f.posted_ms == 0 && !f.posted_busy && f.last_post_ms == 4000);   // ours is over; the gap since it stays
        CHECK(r::FollowSaveTick(f, 8100, false, true, false, nullptr) == S::idle);
    }
    {
        // blocked: the clean time starts only once the safe point holds; a save of the game's own resets it too
        r::FollowSave f;
        r::FollowSaveEdge(f, 0);
        CHECK(r::FollowSaveTick(f, 5000, true, true, false, "PauseMenu") == S::wait && f.clean_since == 0);
        CHECK(r::FollowSaveTick(f, 6000, true, true, false, nullptr) == S::wait && f.clean_since == 6000);
        CHECK(r::FollowSaveTick(f, 7999, true, true, false, nullptr) == S::wait);
        CHECK(r::FollowSaveTick(f, 7999, true, true, true, nullptr) == S::wait && f.clean_since == 0);   // the game's own save
        CHECK(r::FollowSaveTick(f, 8500, true, true, false, nullptr) == S::wait);
        CHECK(r::FollowSaveTick(f, 10500, true, true, false, nullptr) == S::post);
        // refused by the game: again after the retry time
        r::FollowSavePosted(f, 10500, false);
        CHECK(f.refusals == 1 && f.posts == 0 && f.posted_ms == 0);
        CHECK(r::FollowSaveTick(f, 20499, true, true, false, nullptr) == S::wait);
        CHECK(r::FollowSaveTick(f, 20500, true, true, false, nullptr) == S::post);
        // accepted, but it wrote nothing that matched (the save system went busy and idle, the trigger still armed): retry
        // after the retry time and the gap between two requests of ours
        r::FollowSavePosted(f, 20500, true);
        CHECK(r::FollowSaveTick(f, 21000, true, true, true, nullptr) == S::wait);
        CHECK(r::FollowSaveTick(f, 24000, true, true, false, nullptr) == S::wait && f.posted_ms == 0 && f.next_try_ms == 34000);
        CHECK(r::FollowSaveTick(f, 34000, true, true, false, nullptr) == S::wait);    // the 20 s gap since 20500
        CHECK(r::FollowSaveTick(f, 20500 + r::kFollowSaveGapMs, true, true, false, nullptr) == S::post);
        // a request the game never took up (not busy within 2 s): dropped, later again
        r::FollowSavePosted(f, 41000, true);
        CHECK(r::FollowSaveTick(f, 42999, true, true, false, nullptr) == S::wait && f.posted_ms > 0);
        CHECK(r::FollowSaveTick(f, 43000, true, true, false, nullptr) == S::wait && f.posted_ms == 0);
        CHECK(f.posts == 2 && f.refusals == 1);
    }
    {
        // the link goes: given up; after 5 min: given up; the story back (not armed): done at once
        r::FollowSave f;
        r::FollowSaveEdge(f, 0);
        CHECK(r::FollowSaveTick(f, 100, true, false, false, nullptr) == S::give_up && !f.pending);
        r::FollowSaveEdge(f, 1000);
        CHECK(r::FollowSaveTick(f, 1000 + r::kFollowSaveMaxMs, true, true, false, "PauseMenu") == S::wait);
        CHECK(r::FollowSaveTick(f, 1001 + r::kFollowSaveMaxMs, true, true, false, "PauseMenu") == S::give_up);
        r::FollowSaveEdge(f, 0);
        CHECK(r::FollowSaveTick(f, 50, false, true, false, nullptr) == S::done);
        // a new edge after one ended starts a fresh wait (the gap since our last request stays)
        r::FollowSave g;
        r::FollowSaveEdge(g, 0);
        r::FollowSavePosted(g, 5000, true);
        CHECK(r::FollowSaveTick(g, 9000, false, true, false, nullptr) == S::done);
        r::FollowSaveEdge(g, 10000);
        CHECK(g.pending && g.edges == 1 && g.posted_ms == 0 && g.edge_ms == 10000);
        CHECK(r::FollowSaveTick(g, 15000, true, true, false, nullptr) == S::wait);   // clean since 15000 only
        CHECK(r::FollowSaveTick(g, 17000, true, true, false, nullptr) == S::wait);   // the gap since 5000 (20 s)
        CHECK(r::FollowSaveTick(g, 25000, true, true, false, nullptr) == S::post);
    }
    CHECK(std::strcmp(r::FollowSaveStepName(S::give_up), "give up") == 0 && std::strcmp(r::FollowSaveStepName(S::post), "post") == 0);
    CHECK(r::FollowWaitBanner("Ann") == "Waiting for Ann to save: you follow their story then");
    static_assert(r::kFollowSaveSettleMs < r::kFollowSaveRetryMs && r::kFollowSaveRetryMs < r::kFollowSaveMaxMs);
}

// Round 38 (G32): the guest's in-world load request: which ones are redirected to the host's save, and to which.
void TestGuestReqRules() {
    namespace r = st::coop::rules;
    using C = r::GuestReqCaller;
    using A = r::GuestReqAct;
    r::GuestReqIn in;
    in.in_world = true;
    in.caller = C::cont;
    in.current_slot = 5;
    CHECK(r::DecideGuestReq(in) == A::current);                     // her Continue: the host save she is in
    in.pending = true;
    CHECK(r::DecideGuestReq(in) == A::pending);                     // the host's save that waits for her comes first
    in.load_busy = true;
    CHECK(r::DecideGuestReq(in) == A::swallow);                     // a load of his save is on its way: dropped
    in.load_busy = false;
    in.own = true;
    CHECK(r::DecideGuestReq(in) == A::pass);                        // the mod's own load call
    in.own = false;
    in.in_world = false;
    CHECK(r::DecideGuestReq(in) == A::pass);                        // the title: the gate's business
    in.in_world = true;
    in.caller = C::follow_up;
    CHECK(r::DecideGuestReq(in) == A::pass);                        // the game's own follow-up inside a load
    in.caller = C::other;
    CHECK(r::DecideGuestReq(in) == A::pass);                        // a caller not known: unchanged
    for (C c : {C::retry, C::load, C::mission_retry, C::test_retry}) {
        in.caller = c;
        in.pending = false;
        CHECK(r::DecideGuestReq(in) == A::current);
        in.current_slot = -1;
        CHECK(r::DecideGuestReq(in) == A::none);                    // no host save at all: the game's request goes on
        in.current_slot = 6;
    }
    CHECK(std::strcmp(r::GuestReqCallerName(C::cont), "Continue") == 0);
    CHECK(std::strcmp(r::GuestReqActName(A::pending), "pending") == 0);
    CHECK(r::IsQuickSaveDirName(L"quicksave0"));
    CHECK(r::IsQuickSaveDirName(L"quicksave12"));
    CHECK(r::IsQuickSaveDirName(L"quicksave999"));
    CHECK(!r::IsQuickSaveDirName(L"quicksave"));
    CHECK(!r::IsQuickSaveDirName(L"quicksave01"));
    CHECK(!r::IsQuickSaveDirName(L"quicksave1000"));
    CHECK(!r::IsQuickSaveDirName(L"quicksave1a"));
    CHECK(!r::IsQuickSaveDirName(L"manualsave5"));
    CHECK(!r::IsQuickSaveDirName(L"Quicksave1"));
    CHECK(!r::IsQuickSaveDirName(L"autosave3"));
    CHECK(!r::IsQuickSaveDirName(nullptr));
}

// GitHub issue #37 (follow_skip_order_start): an order start alone never makes the guest load.
void TestSkipOrderStart() {
    namespace r = st::coop::rules;
    const std::uint32_t a = r::StoryKey(0x1111u, 1), b = r::StoryKey(0x2222u, 1), c = r::StoryKey(0x3333u, 1);
    const std::uint64_t before[1] = {20}, after[2] = {20, 30};
    const r::OrderEdge start = r::DiffOrders(before, 1, 7, after, 2, 7);
    CHECK(r::OrderStartOnly(start));
    const r::OrderEdge done = r::DiffOrders(after, 2, 7, before, 1, 8);
    CHECK(!r::OrderStartOnly(done));
    const r::OrderEdge failed = r::DiffOrders(after, 2, 7, before, 1, 7);
    CHECK(!r::OrderStartOnly(failed));
    r::StoryTrigger t;
    r::StoryObserve(t, 0, a);
    const r::StoryEvent e = r::StoryObserve(t, 1000, b);
    CHECK(e == r::StoryEvent::armed);
    CHECK(r::StorySkipOrderStart(t, e, start) && !t.armed && t.base == b && t.base_major == b);
    CHECK(r::StoryObserve(t, 2000, b) == r::StoryEvent::none);  // the new base: nothing to follow
    // review fix (round 12): he cancels the skipped order: his story is back at hers: nothing to follow, the base moves back
    CHECK(t.have_skip && t.skip_base == a);
    CHECK(r::StoryObserve(t, 3000, a) == r::StoryEvent::none && !t.armed && t.base == a && !t.have_skip);
    CHECK(r::StoryObserve(t, 4000, c) == r::StoryEvent::armed);  // a real change after it still arms
    // two starts skipped: the first start's base is kept (her real story)
    r::StoryTrigger w;
    r::StoryObserve(w, 0, a);
    r::StoryEvent ew = r::StoryObserve(w, 1000, b);
    CHECK(r::StorySkipOrderStart(w, ew, start));
    ew = r::StoryObserve(w, 2000, c);
    CHECK(ew == r::StoryEvent::armed && r::StorySkipOrderStart(w, ew, start) && w.base == c && w.skip_base == a);
    // a completion still arms; a start coalesced into an armed follow is left as it is
    r::StoryTrigger u;
    r::StoryObserve(u, 0, a);
    const r::StoryEvent e1 = r::StoryObserve(u, 1000, b);
    CHECK(!r::StorySkipOrderStart(u, e1, done) && u.armed);
    const r::StoryEvent e2 = r::StoryObserve(u, 2000, c);
    CHECK(e2 == r::StoryEvent::coalesced && !r::StorySkipOrderStart(u, e2, start) && u.armed && u.target == c);
    // a section's arm is never taken back
    r::StoryTrigger v;
    r::StoryObserve(v, 0, a);
    const r::StoryEvent e3 = r::StoryObserve(v, 1000, b);
    v.section = r::SectionArm::start;
    CHECK(!r::StorySkipOrderStart(v, e3, start) && v.armed);
}

// ---- More than two players: the world a guest counts herself into, the turns of the save data, who gets a story save.
void TestGuestWorld() {
    namespace r = st::coop::rules;
    Story s;
    s.load_counter = 7;
    s.world_counter = 2;
    // a late join: the host's STORY for that offer names his world; without one (two players), or with another offer's, the offer's number
    CHECK(r::GuestWorldCounter(Reason::late_join, 7, &s) == 2);
    CHECK(r::GuestWorldCounter(Reason::late_join, 7, nullptr) == 7);
    CHECK(r::GuestWorldCounter(Reason::late_join, 8, &s) == 8);
    s.world_counter = 0;
    CHECK(r::GuestWorldCounter(Reason::late_join, 7, &s) == 7);
    s.world_counter = 2;
    // the host's own loads are new worlds under the offer's number, whatever STORY is known
    for (const Reason x : {Reason::title_continue, Reason::title_load, Reason::new_game_first_save, Reason::in_world_load, Reason::retry})
        CHECK(r::GuestWorldCounter(x, 7, &s) == 7 && r::GuestWorldCounter(x, 7, nullptr) == 7);
    // the book: a STORY of a newer offer does not hide the one of the save that still loads
    r::StoryBook b;
    CHECK(!b.Find(0) && !b.Find(7));
    b.Put(s);
    s.load_counter = 8, s.world_counter = 3;
    b.Put(s);
    CHECK(b.Find(7) && b.Find(7)->world_counter == 2 && b.Find(8)->world_counter == 3 && !b.Find(9));
    s.load_counter = 7, s.world_counter = 5;  // a restarted host counts from the start again: his newest counts
    b.Put(s);
    CHECK(b.Find(7)->world_counter == 5);
    for (std::uint32_t i = 100; i < 108; ++i) s.load_counter = i, b.Put(s);
    CHECK(!b.Find(7) && !b.Find(8) && b.Find(100) && b.Find(107));
    // Two players: a story save #2 in world 1; the host's game starts over (a new link session) and his late join is #2 again, without
    // a STORY: that is world 2. A save of the session before that still loads keeps its own.
    r::StoryBook two;
    s.load_counter = 2, s.world_counter = 1;
    two.Put(s, 1);
    CHECK(r::GuestWorldCounter(Reason::late_join, 2, two.Find(2, 2)) == 2 && r::GuestWorldCounter(Reason::late_join, 2, two.Find(2, 1)) == 1);
    s.world_counter = 3;  // more than two: the new session's own STORY
    two.Put(s, 2);
    CHECK(r::GuestWorldCounter(Reason::late_join, 2, two.Find(2, 2)) == 3 && r::GuestWorldCounter(Reason::late_join, 2, two.Find(2, 1)) == 1);
    // a late join's STORY (nothing but the world) passes the wire
    Story w;
    w.load_counter = 9, w.world_counter = 4;
    std::uint8_t buf[kMaxMessage];
    const std::size_t n = EncodeStory(3, w, buf, sizeof(buf));
    Message m;
    CHECK(n && Decode(buf, n, m) && m.h.kind == Kind::story && m.story.episode == 0xFF && r::GuestWorldCounter(Reason::late_join, 9, &m.story) == 4);
}

void TestXferTurn() {
    namespace r = st::coop::rules;
    using T = r::XferTurn;
    T t;
    T::In in[r::kGuestSlots];
    CHECK(t.Step(in, 0) == T::kNone);
    in[1].streaming = in[3].streaming = true;
    CHECK(t.Step(in, 10) == 1);
    for (double now = 20; now < 40000; now += 500) {  // it keeps the turn as long as data flows
        ++in[1].sent;
        CHECK(t.Step(in, now) == 1);
    }
    CHECK(t.Step(in, 49000) == 1);   // under 10 s without a chunk
    CHECK(t.Step(in, 50000) == 3);   // over: the next one
    in[0].streaming = true;
    ++in[3].sent;
    CHECK(t.Step(in, 55000) == 3);
    in[3].streaming = false;         // done: on to the next after it, round robin
    CHECK(t.Step(in, 55010) == 0);
    in[0].streaming = false;
    CHECK(t.Step(in, 55020) == 1);
    CHECK(t.Step(in, 70000) == 1);   // stalled, but nobody else has anything: hers again
    in[1].streaming = false;
    CHECK(t.Step(in, 70010) == T::kNone);
    // What it gates: the data. An OFFER and an ABORT are control messages and go at once.
    Pair p;
    const Bytes save = MakeCheckpoint(4321);
    CHECK(!p.host.control_pending());
    CHECK(p.host.Offer(MakeOffer(1), save.data(), save.size()) && p.host.control_pending());
    std::uint8_t buf[kMaxMessage];
    CHECK(p.host.Build(buf, sizeof(buf)) != 0);
    p.host.Advance();
    CHECK(!p.host.control_pending() && p.host.phase() == Sender::Phase::offered);
    Message want;
    want.h.kind = Kind::want;
    want.h.xfer_id = p.host.xfer_id();
    want.want.sha = p.host.offer().sha;
    p.host.OnMessage(want);
    CHECK(p.host.phase() == Sender::Phase::streaming && !p.host.control_pending() && p.host.has_output());
    p.host.Cancel(AbortCode::cancelled);
    CHECK(p.host.control_pending());
}

void TestStoryTargets() {
    namespace r = st::coop::rules;
    r::StoryGuestIn g[r::kGuestSlots];
    r::StoryTargets t = r::StoryTargetsOf(g, 1000, 0);
    CHECK(!t.to && !t.wait && !t.has && !t.connected && !t.NobodyNeedsIt());  // nobody there: the save waits
    const auto world = [&](unsigned k) {
        g[k].connected = g[k].have_gstate = true;
        g[k].phase = GuestPhase::world;
    };
    // guest 1 is gone, guest 2 follows (critique 1)
    world(1);
    t = r::StoryTargetsOf(g, 1000, 0);
    CHECK(t.to == 2 && !t.wait && t.connected == 2);
    world(0), world(2), world(3), world(4);
    g[2].busy = true;
    g[3].phase = GuestPhase::waiting;   // at her title: her late join brings the newest save
    g[4].phase = GuestPhase::loading;
    t = r::StoryTargetsOf(g, 1000, 0);
    CHECK(t.to == 3 && t.wait == 0x14 && !t.has && t.connected == 0x1F);
    g[2].busy = false;
    g[4].phase = GuestPhase::refused;   // her story differs for a moment: waited for, not left out
    t = r::StoryTargetsOf(g, 1000, 0);
    CHECK(t.to == 7 && t.wait == 0x10);
    g[4].mismatch = true;               // another game version: nothing is ever offered to her
    g[0].late_ms = 1500;                // joined after that save was written: she has it, or a newer one
    t = r::StoryTargetsOf(g, 1000, 0);
    CHECK(t.to == 6 && t.has == 0x11 && !t.NobodyNeedsIt());
    t = r::StoryTargetsOf(g, 1000, 2);  // again for guest 2 alone
    CHECK(t.to == 2 && !t.wait && t.has == 0x1D);
    for (auto& x : g) x.late_ms = 2000;
    CHECK(r::StoryTargetsOf(g, 1000, 0).NobodyNeedsIt());
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);   // a crash still shows the FAIL lines before it
    TestSha256();
    TestRoundTrips();
    TestDecoderRejections();
    TestSlotNamesAndPaths();
    TestCheckpoint();
    TestTransfer();
    TestResume();
    TestSupersede();
    TestNewSession();
    TestShaMismatch();
    TestVersionRefusal();
    TestBurstCap();
    TestReadOnlyReader();
    TestSandboxWriter();
    TestCoopRules();
    TestTitleLabel();
    TestNewGameTogetherRules();
    TestStoryFollowRules();
    TestStoryLowRules();
    TestFollowSaveRules();
    TestGuestReqRules();
    TestSkipOrderStart();
    TestGuestWorld();
    TestXferTurn();
    TestStoryTargets();
    if (g_fail) {
        std::printf("st_save_xfer_tests: %d of %d checks FAILED\n", g_fail, g_checks);
        return 1;
    }
    std::printf("st_save_xfer_tests: all %d checks passed\n", g_checks);
    return 0;
}
