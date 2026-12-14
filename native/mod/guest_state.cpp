// Round 50 (r14): the guest's saved state on the host's machine, the game side. See guest_state.hpp; the pure part is
// guest_state_rules.hpp (tests/guest_state_rules_tests.cpp); docs/coop-session.md "The guest's saved state".
#include "guest_state.hpp"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "automation.hpp"
#include "bb_state.hpp"
#include "cargo_strip.hpp"
#include "coop_session.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "guest_cosmetics.hpp"
#include "guest_kit.hpp"
#include "guest_state_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "move_fade.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "player_sync.hpp"
#include "save_xfer.hpp"
#include "scene_rules.hpp"
#include "scene_sync.hpp"
#include "story_state.hpp"
#include "world_cargo.hpp"

namespace st::gstate {
namespace {
namespace G = gstaterules;
namespace K = kitrules;
namespace C = cosmetics;
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the byte checks (the guest's put-back)
// Sam +0x54E0 the status (health +0xC0 / max +0xC4, stamina +0x108 / max +0x104, boots +0x320.. ), +0x54C8 the equipment
// (the suit battery +0x4810 / max +0x4814), +0x54C0 the params (BB: bb_state.cpp).
constexpr std::uintptr_t kSamStatus = 0x54E0, kSamEquip = 0x54C8;
constexpr std::uintptr_t kHealth = 0xC0, kHealthMax = 0xC4, kStamina = 0x108, kStaminaMax = 0x104;
constexpr std::uintptr_t kBattery = 0x4810, kBatteryMax = 0x4814;
constexpr std::uintptr_t kShoesLife = 0x33C, kShoesMax = 0x334, kShoesSpare = 0x330, kShoesOver = 0x32C, kShoesItem = 0x368, kShoesWornType = 0x328;
constexpr std::uintptr_t kEntParent = 0x70;  // an entity's parent (a vehicle she rides)
constexpr std::uintptr_t kSetHealth = 0x1427400F0, kSetHealthCall = 0x14273898E, kShoesByRate = 0x142741860;
constexpr std::uintptr_t kPackHolder = 0x4CB8, kPackBlock = 0x3E0;  // the pack's customization block: [equipment +0x4CB8] +0x3E0

enum : unsigned { kFBattery = 1, kFStamina = 2, kFHealth = 4, kFBoots = 8 };
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* what;
    unsigned feat;
};
const Site kSites[] = {
    // the battery refill body: +0x4810 = +0x4814 (dev_tools.cpp / partner_look.cpp)
    {0x1427E1010, "8B 81 14 48 00 00 89 81 10 48 00 00", "the battery refill (+0x4810 = +0x4814)", kFBattery},
    // RecoverFull's body (0x142738940): stamina +0x108 = its maximum +0x104 (a plain store: the game's own full refill)
    {0x1427389AB, "C5 FA 10 8B 04 01 00 00 C5 FA 10 93 10 01 00 00 C5 F2 5C C2 C5 FA 5F FE C5 F8 2F F7 C5 FA 11 8B 08 01 00 00",
     "RecoverFull: stamina +0x108 = max +0x104", kFStamina},
    // the health setter (status, value, 0, 1): ride_together.cpp may detour its first bytes; its write +0xC0
    {kSetHealth, "?? ?? ?? ?? ?? 30 48 8B 81 98 00 00 00 48 8B D9 8B 88 C8 05 00 00 0F BA E1 19", "the health setter (+0xC0)", kFHealth},
    {0x14274019B, "C5 FA 11 83 C0 00 00 00", "the health setter's write (+0xC0)", kFHealth},
    // SetShoesLifeByRate body (status, rate, false): +0x368 worn, (max +0x334 + spare +0x330) x rate
    {kShoesByRate, "48 89 6C 24 18 56 48 83 EC 40 48 83 B9 68 03 00 00 00 48 8B F1 C5 F8 29 74 24 30 C5 F8 28 F1 75 6A 45 84 C0 0F 84 84 00 00 00",
     "SetShoesLifeByRate body", kFBoots},
    {0x1427418EB, "48 8D A9 20 03 00 00 C5 FA 10 86 34 03 00 00 C5 FA 58 8E 30 03 00 00 C5 F2 59 CE 48 8B CD E8 12 FE FF FF",
     "SetShoesLifeByRate: (max + spare) x rate", kFBoots},
};

// ---------------------------------------------------------------- shared state
std::mutex g_mu;  // everything the worker and the game thread share below
bool g_on = false, g_pos_on = false;
int g_role = 0;  // 1 host, 2 guest
double g_pos_max = 2000;
int g_backpack = 0;
std::wstring g_dir;  // the mod's folder (hidden runs: automation\out)
unsigned g_feat = 0;
bool g_checked = false;

// the guest's outbox (game thread -> worker) and inbox (worker -> game thread)
struct Out {
    bool ask = false;
    std::string key;
    bool put = false;
    std::string put_text;
    std::uint32_t put_rev = 0;
} g_out;
struct In {
    bool ready = false;
    G::Kind kind = G::Kind::none;
    std::string text;
    std::uint32_t acked = 0;
} g_in;

// ---------------------------------------------------------------- the worker's side (no lock needed: worker only)
struct Slot {
    G::Assembler rx;
    std::deque<std::vector<std::uint8_t>> tx;
    std::uint16_t xfer = 0;
    // the host: her newest PUT not written yet
    bool dirty = false;
    std::string key, text;
    std::uint32_t rev = 0;
    double last_write = -1e18;
    bool was_connected = false;
    std::string retry_key;  // r14 fixer: a key answered RETRY (not known yet / not readable): no write for it until answered properly
    unsigned writes = 0, asks = 0, puts = 0, refused = 0;
};
Slot g_slot[2];

const char* RoleName() { return g_role == 1 ? "host" : "guest"; }

void Hex(const std::uint8_t* b, std::size_t n, char* out) {
    static const char* d = "0123456789abcdef";
    for (std::size_t i = 0; i < n; ++i) out[2 * i] = d[b[i] >> 4], out[2 * i + 1] = d[b[i] & 15];
    out[2 * n] = 0;
}
// 16 lower-case hex digits of SHA-256(prefix + account digits); "" while the account is unknown.
std::string KeyOf(const char* prefix, std::uint32_t account) {
    if (!account) return {};
    char s[64];
    const int n = std::snprintf(s, sizeof(s), "%s%u", prefix, account);
    const stx::Sha256 h = stx::Sha256Of(s, static_cast<std::size_t>(n));
    char hex[17];
    Hex(h.data(), 8, hex);
    return hex;
}

void Queue(unsigned slot, G::Kind kind, const std::string& payload) {
    Slot& s = g_slot[slot & 1];
    const std::size_t parts = payload.empty() ? 1 : (payload.size() + G::kChunk - 1) / G::kChunk;
    if (parts > G::kMaxParts) {
        Log("[gstate] %s: a GST1 %s of %zu bytes is too large: not sent", RoleName(), G::KindName(kind), payload.size());
        return;
    }
    ++s.xfer;
    for (std::size_t i = 0; i < parts; ++i) {
        const std::size_t off = i * G::kChunk, len = payload.empty() ? 0 : (std::min)(G::kChunk, payload.size() - off);
        std::vector<std::uint8_t> m(G::kHead + len);
        if (!G::EncodeMsg(kind, s.xfer, static_cast<std::uint16_t>(i), static_cast<std::uint16_t>(parts), payload.data() + off, len, m.data(), m.size())) return;
        s.tx.push_back(std::move(m));
    }
}

void Flush(unsigned slot) {
    Slot& s = g_slot[slot & 1];
    while (!s.tx.empty()) {
        const bool guest2 = g_role == 1 && slot == 1;
        if ((guest2 ? link::SaveQueuedTo(1) : link::SaveQueued()) >= 24) return;
        const std::vector<std::uint8_t>& m = s.tx.front();
        const bool ok = guest2 ? link::SendSaveTo(1, m.data(), m.size()) : link::SendSave(m.data(), m.size());
        if (!ok) return;
        s.tx.pop_front();
    }
}

// ---- the host's files
bool PathSafe(const std::wstring& p) {
    std::wstring l = p;
    for (wchar_t& c : l) c = static_cast<wchar_t>(towlower(c));
    return l.find(L"kojimaproductions") == std::wstring::npos && l.find(L"\\saves\\") == std::wstring::npos && !l.empty();
}
std::wstring HostDir() {
    const std::string h = KeyOf("st-host:", coop::AccountId());
    if (h.empty() || g_dir.empty()) return {};
    return g_dir + L"\\guest-state\\" + std::wstring(h.begin(), h.end());
}
std::wstring FileOf(const std::string& key) {
    const std::wstring d = HostDir();
    if (d.empty() || !G::IsKey(key.data(), key.size())) return {};
    return d + L"\\" + std::wstring(key.begin(), key.end()) + L".txt";
}
// r14 fixer: *exists says whether the file is there (a lock or an I/O error is "there, not read": a RETRY, never "nothing
// stored"); true when it was read (an empty or oversized file reads as its text: Decode refuses it).
bool ReadFileText(const std::wstring& path, std::string* out, bool* exists) {
    *exists = true;
    out->clear();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) *exists = false;
        return false;
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) *exists = false;
        return false;
    }
    std::vector<char> b(G::kMaxText + 2);
    DWORD got = 0;
    const BOOL ok = ReadFile(h, b.data(), static_cast<DWORD>(b.size()), &got, nullptr);
    CloseHandle(h);
    if (!ok) return false;
    out->assign(b.data(), got);
    return true;
}
// A temp file beside it, flushed, then renamed over the old one (MOVEFILE_REPLACE_EXISTING | WRITE_THROUGH): a crash leaves the
// old file or the new one, never half of one.
bool WriteFileAtomic(const std::wstring& path, const std::string& text, const char** why) {
    if (!PathSafe(path)) return *why = "the path is not the mod's own folder", false;
    const std::wstring dir = path.substr(0, path.find_last_of(L'\\'));
    const std::wstring root = dir.substr(0, dir.find_last_of(L'\\'));
    CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return *why = "the temp file did not open", false;
    DWORD w = 0;
    const BOOL ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &w, nullptr) && w == text.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return *why = "the temp file was not written", false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return *why = "the rename failed", false;
    }
    return true;
}

void HostWrite(unsigned slot, double now) {
    Slot& s = g_slot[slot & 1];
    s.last_write = now;
    if (!s.retry_key.empty() && s.key == s.retry_key) {  // r14 fixer: she never had a real answer for this key here
        s.dirty = false;
        Log("[gstate] host: guest %u's state rev %u NOT stored: her ASK was answered RETRY and not answered since (her stored file is kept)", slot + 1, s.rev);
        return;
    }
    const std::wstring path = FileOf(s.key);
    const char* why = "the host's account is not known yet";
    if (!path.empty()) {  // r14 fixer: never over a newer build's file; a damaged one kept aside; an unreadable one waits
        std::string old;
        bool exists = false;
        const bool rd = ReadFileText(path, &old, &exists);
        G::State ost;
        const G::DecodeError oe = rd ? G::Decode(old.data(), old.size(), &ost) : G::DecodeError::empty;
        switch (G::HostOverwrite(exists, rd, oe)) {
            case G::Overwrite::wait:
                Log("[gstate] host: guest %u's state rev %u not stored yet: her file is there but does not read now (kept; tried again in 10 s)", slot + 1, s.rev);
                return;  // still dirty
            case G::Overwrite::refuse:
                s.dirty = false;
                Log("[gstate] host: guest %u's state rev %u NOT stored: her file is another version (a newer build's): left untouched", slot + 1, s.rev);
                return;
            case G::Overwrite::keep_bad_then_write: {
                const std::wstring bad = path + L".bad";
                const bool kept = PathSafe(bad) && MoveFileExW(path.c_str(), bad.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
                Log("[gstate] host: guest %u's stored file does not decode (%s): %s", slot + 1, G::DecodeErrorName(oe), kept ? "kept aside as .bad" : "could NOT be kept aside");
                if (!kept) {
                    s.dirty = false;
                    return;
                }
                break;
            }
            case G::Overwrite::write:
                break;
        }
    }
    s.dirty = false;
    if (!path.empty() && WriteFileAtomic(path, s.text, &why)) {
        ++s.writes;
        Log("[gstate] host: stored guest %u's state rev %u (%zu bytes) in guest-state\\%s.txt (her key %.6s..; write %u)", slot + 1, s.rev, s.text.size(),
            "<host>\\<guest>", s.key.c_str(), s.writes);
        char r[16];
        std::snprintf(r, sizeof(r), "%u", s.rev);
        Queue(slot, G::Kind::ack, r);
    } else {
        Log("[gstate] host: guest %u's state rev %u NOT stored: %s", slot + 1, s.rev, why);
    }
}

void HostOnComplete(unsigned slot, G::Kind kind, const std::string& all, double now) {
    Slot& s = g_slot[slot & 1];
    if (kind == G::Kind::ask) {
        ++s.asks;
        if (!G::IsKey(all.data(), all.size())) {
            ++s.refused;
            Log("[gstate] host: guest %u's ASK carries no valid key: NONE", slot + 1);
            Queue(slot, G::Kind::none, "");
            return;
        }
        if (s.dirty && s.key == all && s.retry_key != all) HostWrite(slot, now);  // her own newest first
        const std::wstring path = FileOf(all);
        std::string text;
        G::State st;
        bool exists = false;
        const bool have = !path.empty() && ReadFileText(path, &text, &exists);
        const G::DecodeError e = have ? G::Decode(text.data(), text.size(), &st) : G::DecodeError::empty;
        const G::Answer a = G::HostAnswer(!path.empty(), exists, have, e);
        if (a == G::Answer::retry) {  // r14 fixer: not "nothing stored": she asks again and sends no PUT meanwhile
            s.retry_key = all;
            Log("[gstate] host: guest %u asked for her state (key %.6s..): %s: RETRY (she asks again)", slot + 1, all.c_str(),
                path.empty() ? "the host's account is not known yet" : "her file is there but does not read now");
            Queue(slot, G::Kind::none, G::kRetryPayload);
            return;
        }
        if (s.retry_key == all) s.retry_key.clear();
        if (a == G::Answer::stored && e == G::DecodeError::ok) {
            Log("[gstate] host: guest %u asked for her state (key %.6s..): stored rev %u, %zu bytes, sent (STORED)", slot + 1, all.c_str(), st.rev, text.size());
            Queue(slot, G::Kind::stored, text);
        } else if (a == G::Answer::stored) {
            Log("[gstate] host: guest %u asked (key %.6s..): her stored state is another version: sent as it is (her game decides)", slot + 1, all.c_str());
            Queue(slot, G::Kind::stored, text);
        } else {
            Log("[gstate] host: guest %u asked for her state (key %.6s..): %s: NONE", slot + 1, all.c_str(),
                exists ? G::DecodeErrorName(e) : "nothing stored for her");
            Queue(slot, G::Kind::none, "");
        }
        return;
    }
    if (kind == G::Kind::put) {
        ++s.puts;
        std::string key, text;
        G::State st;
        if (!G::SplitPut(all, &key, &text) || G::Decode(text.data(), text.size(), &st) != G::DecodeError::ok) {
            ++s.refused;
            Log("[gstate] host: guest %u's PUT (%zu bytes) does not decode: dropped (the stored file is kept)", slot + 1, all.size());
            return;
        }
        const bool first = s.key != key || s.puts == 1;
        s.key = key, s.text = text, s.rev = st.rev, s.dirty = true;
        if (first)
            Log("[gstate] host: guest %u's state rev %u arrived (key %.6s..; kit %d piece(s), pack %d, world part %s): written within 10 s", slot + 1, st.rev,
                key.c_str(), st.kit.pieces, st.pack.pieces, st.world ? "yes" : "no");
        return;
    }
    ++s.refused;
}

// ---- the guest's side of the worker
void GuestOnComplete(G::Kind kind, const std::string& all) {
    std::lock_guard<std::mutex> l(g_mu);
    if (kind == G::Kind::stored || kind == G::Kind::none) {
        g_in.ready = true;
        g_in.kind = kind;
        g_in.text = all;
    } else if (kind == G::Kind::ack) {
        g_in.acked = static_cast<std::uint32_t>(std::strtoul(all.c_str(), nullptr, 10));
    }
}

// ---------------------------------------------------------------- the guest's game thread
struct Vit {
    G::Vitals v;
    unsigned have = 0;  // kF* read
};
std::uintptr_t LocalSam() {
    game::Entity* e = nullptr;
    return game::TryGetLocalPlayer(&e) && e ? reinterpret_cast<std::uintptr_t>(e) : 0;
}
float Fl(std::uintptr_t a) {
    float f = std::nanf("");
    if (!mem::Rd(a, f) || !std::isfinite(f)) return std::nanf("");
    return f;
}
bool WriteF(std::uintptr_t a, float v) {
    SIZE_T done = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(a), &v, sizeof(v), &done) && done == sizeof(v);
}
void Check() {
    if (g_checked) return;
    g_checked = true;
    unsigned miss = 0;
    for (const Site& s : kSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) {
            miss |= s.feat;
            Log("[gstate] guest: byte check FAILED: %s at 0x%llX: that part is not put back", s.what, static_cast<unsigned long long>(s.va));
        }
    if (mem::RipTarget(A(kSetHealthCall), 1, 5) != A(kSetHealth)) {
        miss |= kFHealth;
        Log("[gstate] guest: byte check FAILED: RecoverFull's call of the health setter (0x%llX): health is not put back", static_cast<unsigned long long>(kSetHealthCall));
    }
    g_feat = (kFBattery | kFStamina | kFHealth | kFBoots) & ~miss;
    Log("[gstate] guest: byte checks: battery %s, stamina %s, health %s, boots %s", (g_feat & kFBattery) ? "ok" : "OFF", (g_feat & kFStamina) ? "ok" : "OFF",
        (g_feat & kFHealth) ? "ok" : "OFF", (g_feat & kFBoots) ? "ok" : "OFF");
}
bool CallSetHealth(std::uintptr_t status, float value) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, float, int, int)>(A(kSetHealth))(status, value, 0, 1);  // flag 1: no damage stat
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallShoesRate(std::uintptr_t status, float rate) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, float, bool)>(A(kShoesByRate))(status, rate, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
struct Boots {
    std::uintptr_t status = 0;
    float life = 0, max = 0, spare = 0, over = 0;
    std::uint8_t type = 0xFF;
    std::uintptr_t item = 0;
};
bool ReadBoots(std::uintptr_t sam, Boots* b) {
    b->status = mem::Q(sam + kSamStatus);
    const std::uintptr_t st = b->status;
    return st && mem::Rd(st + kShoesLife, b->life) && mem::Rd(st + kShoesMax, b->max) && mem::Rd(st + kShoesSpare, b->spare) && mem::Rd(st + kShoesOver, b->over) &&
           mem::Rd(st + kShoesWornType, b->type) && mem::Rd(st + kShoesItem, b->item);
}
float BootsFrac(const Boots& b) {
    const float now = b.life + (b.over > 0 ? b.over : 0), max = b.max + (b.spare > 0 ? b.spare : 0);
    return max > 0 && std::isfinite(now) ? G::Clamp01(now / max) : -1.0f;
}
Vit ReadVitals(std::uintptr_t sam) {
    Vit r;
    if (!sam) return r;
    const std::uintptr_t st = mem::Q(sam + kSamStatus), eq = mem::Q(sam + kSamEquip);
    if (eq) {
        const float b = Fl(eq + kBattery), m = Fl(eq + kBatteryMax);
        if (std::isfinite(b) && std::isfinite(m) && m > 0 && m < 100000) r.v.battery = G::Clamp01(b / m), r.have |= kFBattery;
    }
    if (st) {
        const float h = Fl(st + kHealth), hm = Fl(st + kHealthMax), s = Fl(st + kStamina), sm = Fl(st + kStaminaMax);
        if (std::isfinite(h) && std::isfinite(hm) && hm > 0) r.v.health = G::Clamp01(h / hm), r.have |= kFHealth;
        if (std::isfinite(s) && std::isfinite(sm) && sm > 0) r.v.stamina = G::Clamp01(s / sm), r.have |= kFStamina;
    }
    Boots b;
    if (ReadBoots(sam, &b) && b.item) r.v.boots_type = b.type, r.v.boots = BootsFrac(b), r.have |= kFBoots;
    int pct = -1;
    bool working = false;
    if (bbstate::OwnStress(&pct, &working) && working && pct >= 0 && pct <= 100) r.v.bb = pct;
    return r;
}

struct GuestState {
    std::string key;
    unsigned asks = 0;
    double ask_at = 0;
    bool answered = false, have_stored = false, readonly = false;
    G::State stored;
    std::uint32_t acked = 0;
    // the world
    enum class W { none, wait_answer, wait_kit, vitals, pos, live, held } w = W::none;
    std::uint32_t serial = 0;
    bool seen = false, first_done = false, held = false;
    double phase_at = 0;
    G::World verdict = G::World::none;
    std::uint32_t loaded_pt = 0;
    G::Story loaded_story;
    int area = -1;
    // what was put back (the status)
    char result[300] = "nothing yet";
    // compose
    std::uint32_t rev = 0;
    std::string last_body;
    double next_compose = 0;
    G::PutPace pace;       // r14 fixer: the PUT pace on the game clock (a forced send once stamped 1e18 and stopped every later PUT)
    double last_tick = 0;  // the game clock at the last GuestTick (a forced send outside the tick uses it)
    unsigned retries = 0;  // RETRY answers (the host could not answer yet)
    bool after_forced = false;  // the last PUT was forced (before a load, the debug action)
    bool force = false;
    G::Pos last_pos;
    unsigned puts = 0;
    bool told_no_caps = false;
    double linked_since = -1;
} g_g;

const char* WName(GuestState::W w) {
    switch (w) {
        case GuestState::W::none: return "none";
        case GuestState::W::wait_answer: return "waiting for the host's answer";
        case GuestState::W::wait_kit: return "waiting for her kit pass";
        case GuestState::W::vitals: return "vitals due";
        case GuestState::W::pos: return "position due";
        case GuestState::W::live: return "live";
        case GuestState::W::held: return "held (an earlier save)";
    }
    return "?";
}

G::Story StoryNow() {
    storyrules::Summary s;
    G::Story r;
    if (story::ReadNow(&s) && s.valid) r.episode = s.episode, r.main_done = s.main_done, r.sub_done = s.sub_done;
    return r;
}

// Her kit's put-back verdict and seeds (her first world in this game, or the first not-earlier one after an earlier).
void Decide(double now) {
    std::string title;
    const char* reason = "?";
    std::uint32_t serial = 0;
    coop::LoadedHostSave(&serial, &title, &reason);
    g_g.loaded_pt = 0;
    G::PlaytimeFromTitle(title.c_str(), &g_g.loaded_pt);
    g_g.loaded_story = StoryNow();
    std::uint16_t area = 0xFFFF;
    g_g.area = game::ReadArea(&area) && area != 0xFFFF ? area : -1;
    const bool first = !g_g.first_done;
    g_g.first_done = true;
    if (!g_g.have_stored) {
        g_g.verdict = G::World::none;
        g_g.held = false;
        g_g.w = GuestState::W::live;
        std::snprintf(g_g.result, sizeof(g_g.result), "nothing stored for her: her state starts in this world");
        Log("[gstate] guest: world #%u ('%s', %u s of play, story %d/%d/%d): nothing stored for her on the host: her state starts here", g_g.serial, title.c_str(),
            g_g.loaded_pt, g_g.loaded_story.episode, g_g.loaded_story.main_done, g_g.loaded_story.sub_done);
        return;
    }
    const G::State& s = g_g.stored;
    g_g.verdict = G::WorldVerdict(s, g_g.loaded_pt, g_g.loaded_story);
    const bool apply = g_g.verdict == G::World::apply;
    Log("[gstate] guest: world #%u (%s, '%s': %u s of play, story %d/%d/%d) against her stored rev %u (%u s, story %d/%d/%d): her world part %s", g_g.serial, reason,
        title.c_str(), g_g.loaded_pt, g_g.loaded_story.episode, g_g.loaded_story.main_done, g_g.loaded_story.sub_done, s.rev, s.host_pt, s.story.episode,
        s.story.main_done, s.story.sub_done, G::WorldName(g_g.verdict));
    // her look: the host's file against her own PC's (the newer change wins) at her first world
    char d[240];
    C::Look local;
    std::uint64_t local_ft = 0;
    const bool lv = guestcos::Current(&local, &local_ft);
    if (first && G::TakeStoredLook(s.look, s.look_time, lv, local_ft)) guestcos::Seed(s.look, s.look_time, "the host's file (newer than her own)");
    else if (first && s.look.valid) Log("[gstate] guest: her look: her own PC's is as new or newer: kept (%s)", C::Describe(lv ? local : s.look, d, sizeof(d)));
    C::Look world_look, want = lv ? local : s.look;
    if (first && G::TakeStoredLook(s.look, s.look_time, lv, local_ft)) want = s.look;
    std::uint32_t skipped = 0;
    if (!apply && guestcos::ReadNow(&world_look)) G::FilterLook(want, world_look, false, &skipped);
    guestcos::SkipThisWorld(skipped & C::kSuitMask, "this save has not unlocked her suit colour");
    // her kit and pack
    K::Kit world_kit, world_pack;
    const bool wk = guestkit::Current(&world_kit, &world_pack, nullptr);
    char ks[400];
    if (apply) {
        const bool pack = guestkit::KeepsPack();
        guestkit::Seed(s.kit, pack ? &s.pack : nullptr, "her saved state on the host");
        K::Summary(s.kit, ks, sizeof(ks));
        std::snprintf(g_g.result, sizeof(g_g.result), "applied rev %u: kit %d piece(s), pack %d%s; vitals next", s.rev, s.kit.pieces, s.pack.pieces,
                      pack ? "" : " (follow_keep_pack=0: not put back)");
        g_g.held = false;
        g_g.w = GuestState::W::vitals;
        g_g.phase_at = now;
    } else {
        const G::KitFilter f = G::FilterKit(s.kit, wk ? world_kit : K::Kit{});
        char sk[400] = "";
        int at = 0;
        for (int i = 0; i < f.n_skipped && at < static_cast<int>(sizeof(sk)) - 2; ++i)
            at += std::snprintf(sk + at, sizeof(sk) - at, "%s%s x%d", i ? ", " : "", K::NameOf(f.skipped[i].code), f.skipped[i].n);
        guestkit::Seed(f.keep, nullptr, "her saved state on the host (an earlier save: unlocked pieces only)");
        K::Summary(f.keep, ks, sizeof(ks));
        Log("[gstate] guest: world #%u: an earlier save: her kit put back as far as this world has it: %d piece(s): %s; not unlocked in this world (earlier "
            "save), kept in her file: %d piece(s)%s%s; her pack, vitals, boots and spot are not applied (they stay in her file for a later save)",
            g_g.serial, f.keep.pieces, ks, f.skipped_pieces, f.n_skipped ? ": " : "", sk);
        std::snprintf(g_g.result, sizeof(g_g.result), "earlier save: kit %d piece(s) put back, %d not unlocked here (kept in the file); world part held",
                      f.keep.pieces, f.skipped_pieces);
        g_g.held = true;
        g_g.w = GuestState::W::held;
        nativeui::PostFrom("gstate", "This save is earlier than your last session: only the gear it has unlocked was put back");
    }
}

void ApplyVitals() {
    const G::Vitals& v = g_g.stored.vit;
    const std::uintptr_t sam = LocalSam();
    if (!sam) {
        Log("[gstate] guest: world #%u: no local player: her vitals are not put back", g_g.serial);
        return;
    }
    Check();
    const Vit before = ReadVitals(sam);
    const std::uintptr_t st = mem::Q(sam + kSamStatus), eq = mem::Q(sam + kSamEquip);
    char line[400];
    int at = 0;
    auto add = [&](const char* fmt, auto... a) {
        if (at < static_cast<int>(sizeof(line))) at += std::snprintf(line + at, sizeof(line) - at, fmt, a...);
    };
    // the suit battery
    if (!(g_feat & kFBattery) || !eq) add("battery not put back (check); ");
    else if (v.battery < 0) add("battery not stored; ");
    else {
        const float t = G::BatteryTarget(v.battery, Fl(eq + kBatteryMax));
        const bool ok = t >= 0 && WriteF(eq + kBattery, t);
        add("battery %.2f -> %.2f%s; ", before.v.battery, ok ? G::Clamp01(Fl(eq + kBattery) / Fl(eq + kBatteryMax)) : before.v.battery, ok ? "" : " (FAILED)");
    }
    // health (the game's setter, flag 1: no damage stat), never under a quarter
    if (!(g_feat & kFHealth) || !st) add("health not put back (check); ");
    else if (v.health < 0) add("health not stored; ");
    else {
        const float t = G::HealthTarget(v.health, Fl(st + kHealthMax));
        const bool ok = t > 0 && CallSetHealth(st, t);
        if (t > 0 && !ok) g_feat &= ~kFHealth;
        add("health %.2f -> %.2f%s; ", before.v.health, ok ? G::Clamp01(Fl(st + kHealth) / Fl(st + kHealthMax)) : before.v.health, ok ? "" : " (FAILED)");
    }
    // stamina: the field RecoverFull itself stores (+0x108), clamped to its maximum
    if (!(g_feat & kFStamina) || !st) add("stamina not put back (check); ");
    else if (v.stamina < 0) add("stamina not stored; ");
    else {
        const float t = G::StaminaTarget(v.stamina, Fl(st + kStaminaMax));
        const bool ok = t >= 0 && WriteF(st + kStamina, t);
        add("stamina %.2f -> %.2f%s; ", before.v.stamina, ok ? G::Clamp01(Fl(st + kStamina) / Fl(st + kStaminaMax)) : before.v.stamina, ok ? "" : " (FAILED)");
    }
    // boots: the game's SetShoesLifeByRate, the same type of boots only
    Boots b;
    const bool rb = ReadBoots(sam, &b) && b.item;
    const float rate = G::BootsRate(v.boots_type, v.boots, rb ? b.type : -1);
    if (!(g_feat & kFBoots)) add("boots not put back (check); ");
    else if (rate < 0) add("boots not put back (stored type %d, worn %d); ", v.boots_type, rb ? static_cast<int>(b.type) : -1);
    else {
        const bool ok = CallShoesRate(b.status, rate);
        if (!ok) g_feat &= ~kFBoots;
        Boots a;
        ReadBoots(sam, &a);
        add("boots %.2f -> %.2f%s; ", BootsFrac(b), BootsFrac(a), ok ? "" : " (FAILED)");
    }
    // BB stress: the game's SetBBStressByRate, only with her BB working now and when stored
    int pct = -1;
    bool working = false;
    bbstate::OwnStress(&pct, &working);
    const float bbr = G::BbRate(v.bb, working);
    if (bbr < 0) add("BB not put back (stored %d, working now %d)", v.bb, working ? 1 : 0);
    else add("BB stress %d -> %.0f %%%s (SetBBStressByRate, applied on its next update)", pct, bbr * 100.0f, bbstate::RestoreStress(bbr) ? "" : " (refused)");
    Log("[gstate] guest: world #%u: her vitals put back (rev %u): %s", g_g.serial, g_g.stored.rev, line);
}

const char* PosBlock() {
    if (const char* g = scene::MoveGuard()) return g;
    const scene::CutSync c = scene::GetCutSync();
    if (c.kind != 0) return "a cutscene plays here";
    if (c.partner_cut) return "a cutscene plays on the host's game";
    if (const char* b = coop::StoryCleanBlock()) return b;
    if (coop::HostSaveIncoming()) return "a load of the host's save is on its way";
    return nullptr;
}

void ApplyPosition() {
    G::PosIn in;
    in.on = g_pos_on;
    in.saved = g_g.stored.pos;
    in.saved_story = g_g.stored.story;
    in.now_story = g_g.loaded_story;
    in.area_now = g_g.area;
    in.host_known = sync::DebugPartnerPosition(in.host);
    in.max_m = g_pos_max;
    in.block = PosBlock();
    const char* why = G::PosWhy(in);
    if (why) {
        Log("[gstate] guest: world #%u: her stored spot is not put back: %s (she stays where the load put her; the Teleport-to-host offer stands)", g_g.serial, why);
        return;
    }
    movefade::Cover("guest state");
    char msg[200] = "";
    const bool ok = game::TeleportLocalPlayer(in.saved.x, in.saved.y, in.saved.z, game::TeleportMode::place, msg, sizeof(msg));
    Log("[gstate] guest: world #%u: her stored spot put back: (%.1f, %.1f, %.1f), %.0f m from the host: %s%s", g_g.serial, in.saved.x, in.saved.y, in.saved.z,
        G::Dist(in.host, in.saved.x, in.saved.y, in.saved.z), ok ? "moved" : "the move was refused: ", ok ? "" : msg);
}

// Her state now (world part from this world when it is live, else the stored one).
bool Compose(G::State* out) {
    G::State s;
    s.valid = true;
    const bool live = !g_g.held;
    const G::State& st = g_g.stored;
    C::Look look;
    std::uint64_t ft = 0;
    if (guestcos::Current(&look, &ft)) s.look = look, s.look_time = ft;
    else if (g_g.have_stored) s.look = st.look, s.look_time = st.look_time;
    s.world = true;
    if (!live) {
        s.host_pt = st.host_pt, s.story = st.story, s.kit = st.kit, s.pack = st.pack, s.vit = st.vit, s.pos = st.pos;
        s.world = st.world;
        *out = s;
        return true;
    }
    s.host_pt = g_g.loaded_pt;
    s.story = StoryNow();
    if (!s.story.Valid()) s.story = g_g.loaded_story;
    K::Kit kit, pack;
    if (guestkit::Current(&kit, &pack, nullptr)) {
        s.kit = kit;
        // r14 fixer: only a held piece that is itself a pack piece is taken off (her copy gains an order key at the pick-up)
        std::uint32_t held[16], idxs[16];
        const int nh = wcargo::HeldForHer(held, idxs, 16);
        K::Kit hk;
        if (nh > 0) {
            G::HeldSlot hs[16];
            for (int i = 0; i < nh; ++i) hs[i].idx = idxs[i], hs[i].code = held[i];
            static cargostrip::HeldPiece pcs[256];
            static G::SamPiece sp[256];
            int np = 0, total = 0;
            if (cargostrip::ReadSamPieces(pcs, 256, &np, &total))
                for (int k = 0; k < np; ++k)
                    sp[k].idx = pcs[k].idx, sp[k].code = pcs[k].code,
                    sp[k].in_pack = K::InPack(pcs[k].item_ok, pcs[k].code, pcs[k].attr, pcs[k].kase, pcs[k].mission, pcs[k].contents);
            hk = G::HeldInPack(hs, nh, sp, np);
        }
        s.pack = guestkit::KeepsPack() ? G::StorablePack(pack, hk, giverules::kSpecial, static_cast<int>(sizeof(giverules::kSpecial) / sizeof(giverules::kSpecial[0])))
                                       : (g_g.have_stored ? st.pack : K::Kit{});
    } else if (g_g.have_stored) {
        s.kit = st.kit, s.pack = st.pack;
    } else {
        return false;  // nothing of her kit known yet
    }
    const std::uintptr_t sam = LocalSam();
    const Vit v = ReadVitals(sam);
    s.vit = v.v;
    // a safe spot: the game's own recorded safe ground nearest her, only while she walks free (no vehicle, room, cutscene)
    double safe[3], me[3];
    const bool free = sam && !mem::Q(sam + kEntParent) && !PosBlock();
    std::uint16_t area = 0xFFFF;
    if (free && game::SafePosition(safe, me) && game::ReadArea(&area) && area != 0xFFFF) {
        // the game's safe ground when it is hers (within 30 m), else where she stands now (on foot, free: no vehicle, room, cutscene)
        const double dx = safe[0] - me[0], dy = safe[1] - me[1], dz = safe[2] - me[2];
        const double* p = dx * dx + dy * dy + dz * dz <= 30.0 * 30.0 ? safe : me;
        g_g.last_pos.valid = true, g_g.last_pos.x = p[0], g_g.last_pos.y = p[1], g_g.last_pos.z = p[2], g_g.last_pos.area = area;
    }
    s.pos = g_g.last_pos;
    *out = s;
    return true;
}

void SendNow(double now, const char* why) {
    if (g_g.readonly || !g_g.answered || g_g.key.empty()) return;
    G::State s;
    if (!Compose(&s)) return;
    s.rev = 0;
    std::string body = G::Encode(s);
    // vitals drift every second: a PUT for a change at most every 10 s (right away when forced: before a load, the debug action)
    if (!g_g.pace.Due(now, body != g_g.last_body, why != nullptr)) return;
    s.rev = ++g_g.rev;
    const std::string text = G::Encode(s);
    {
        std::lock_guard<std::mutex> l(g_mu);
        g_out.put = true;
        g_out.put_text = g_g.key + "\n" + text;
        g_out.put_rev = s.rev;
    }
    g_g.last_body = body;
    g_g.pace.Sent(now);
    ++g_g.puts;
    const bool first_after_forced = !why && g_g.after_forced;  // r14 fixer: logged (the periodic PUTs go on after a forced one)
    g_g.after_forced = why != nullptr;
    if (why || first_after_forced || g_g.puts == 1 || g_g.puts % 30 == 0)
        Log("[gstate] guest: her state rev %u sent (%s; %zu bytes: kit %d piece(s), pack %d, battery %.2f, health %.2f, stamina %.2f, BB %d, boots %d/%.2f, spot %s%s)",
            s.rev, why ? why : first_after_forced ? "changed, the first since a forced send" : "changed", text.size(), s.kit.pieces, s.pack.pieces, s.vit.battery, s.vit.health, s.vit.stamina, s.vit.bb, s.vit.boots_type,
            s.vit.boots, s.pos.valid ? "yes" : "none", g_g.held ? "; held world: her stored world part kept" : "");
}

void GuestTick(double now) {
    // her key, the host's caps
    g_g.last_tick = now;
    if (g_g.key.empty()) g_g.key = KeyOf("st-guest:", coop::AccountId());
    const bool caps = scene::PeerCaps3(scenerules::kCap3GuestState);
    // the answer
    {
        std::lock_guard<std::mutex> l(g_mu);
        if (g_in.ready && g_in.kind == G::Kind::none && G::NoneIsRetry(g_in.text)) {
            // r14 fixer: the host could not answer yet (its account not known, her file not readable now): ask again, no PUT meanwhile
            g_in.ready = false;
            ++g_g.retries;
            g_g.ask_at = now + 5000;
            if (g_g.retries == 1 || g_g.retries % 10 == 0)
                Log("[gstate] guest: the host could not answer yet (RETRY %u): she asks again in 5 s; nothing sent meanwhile", g_g.retries);
        } else if (g_in.ready) {
            g_in.ready = false;
            g_g.answered = true;
            g_g.have_stored = false;
            if (g_in.kind == G::Kind::stored) {
                G::State st;
                const G::DecodeError e = G::Decode(g_in.text.data(), g_in.text.size(), &st);
                if (e == G::DecodeError::ok) {
                    g_g.have_stored = true;
                    g_g.stored = st;
                    g_g.rev = st.rev;
                    Log("[gstate] guest: the host sent her stored state: rev %u (kit %d piece(s), pack %d, look %s, world part %s, %u s of play)", st.rev,
                        st.kit.pieces, st.pack.pieces, st.look.valid ? "yes" : "no", st.world ? "yes" : "no", st.host_pt);
                } else {
                    g_g.readonly = e == G::DecodeError::version;
                    Log("[gstate] guest: the host's stored state does not decode (%s): nothing put back%s", G::DecodeErrorName(e),
                        g_g.readonly ? "; this game never writes over it (a newer build's)" : "");
                }
            } else {
                Log("[gstate] guest: the host has no state stored for her");
            }
        }
        if (g_in.acked && g_in.acked != g_g.acked) {
            g_g.acked = g_in.acked;
            if (g_g.acked == 1 || g_g.acked % 30 == 0) Log("[gstate] guest: the host stored her state rev %u", g_g.acked);
        }
    }
    // ask once per game process (again after 15 s without an answer)
    if (!g_g.answered && caps && !g_g.key.empty() && coop::Active() && now >= g_g.ask_at && g_g.asks < 8 + g_g.retries && g_g.asks < 120) {
        g_g.ask_at = now + 15000;
        ++g_g.asks;
        {
            std::lock_guard<std::mutex> l(g_mu);
            g_out.ask = true;
            g_out.key = g_g.key;
        }
        Log("[gstate] guest: asked the host for her stored state (her key %.6s..; ask %u)", g_g.key.c_str(), g_g.asks);
    }
    const bool linked = coop::Active() && link::GetInfo().connected;
    if (!linked) g_g.linked_since = -1;
    else if (g_g.linked_since < 0) g_g.linked_since = now;
    if (!caps && !g_g.told_no_caps && linked && now - g_g.linked_since > 30000) {
        g_g.told_no_caps = true;
        Log("[gstate] guest: the host's game does not say guest_state (CAPS3): her state is neither asked for nor sent");
    }
    std::uint32_t lc = 0;
    const bool ready = coop::Active() && coop::WorldReady(&lc);
    if (!ready) return;
    const std::uint32_t serial = coop::LocalWorldSerial();
    if (!g_g.seen || serial != g_g.serial) {
        g_g.seen = true;
        g_g.serial = serial;
        g_g.phase_at = now;
        if (!g_g.first_done || g_g.held) g_g.w = GuestState::W::wait_answer;
        else g_g.w = GuestState::W::live;
        // a live world's own play time and story (a story follow loads a later save: her state is from it now)
        if (g_g.w == GuestState::W::live) {
            std::string title;
            coop::LoadedHostSave(nullptr, &title, nullptr);
            std::uint32_t pt = 0;
            const bool tok = G::PlaytimeFromTitle(title.c_str(), &pt);
            const std::uint32_t was = g_g.loaded_pt;
            g_g.loaded_pt = G::LivePlaytime(g_g.loaded_pt, tok, pt);  // r14 fixer: lower too (the host loaded an earlier save)
            if (g_g.loaded_pt < was)
                Log("[gstate] guest: world #%u: the host loaded an earlier save (%u s of play, was %u s): her state is from this world now", serial, g_g.loaded_pt, was);
            g_g.loaded_story = StoryNow();
        }
    }
    switch (g_g.w) {
        case GuestState::W::wait_answer:
            if (g_g.answered) {
                g_g.w = GuestState::W::wait_kit;
            } else if (now - g_g.phase_at > 60000 && g_g.phase_at > 0) {
                Log("[gstate] guest: world #%u: no answer from the host after 60 s: nothing put back, her state not sent", serial);
                g_g.phase_at = 0;
            }
            break;
        case GuestState::W::wait_kit:
            if (guestkit::AfterLoadDone(serial) || now - g_g.phase_at > 30000) Decide(now);
            break;
        case GuestState::W::vitals:
            if (guestkit::AfterLoadDone(serial) || now - g_g.phase_at > 30000) {
                ApplyVitals();
                g_g.w = GuestState::W::pos;
                g_g.phase_at = now;
            }
            break;
        case GuestState::W::pos:
            if (now - g_g.phase_at > 1500) {
                ApplyPosition();
                g_g.w = GuestState::W::live;
                std::snprintf(g_g.result + std::strlen(g_g.result), sizeof(g_g.result) - std::strlen(g_g.result), "; vitals and spot done");
                nativeui::PostFrom("gstate", "Your gear and status from your last session were put back");
            }
            break;
        case GuestState::W::live:
        case GuestState::W::held:
            if (now >= g_g.next_compose && guestkit::AfterLoadDone(serial)) {
                g_g.next_compose = now + 2000;
                SendNow(now, nullptr);
            }
            break;
        case GuestState::W::none:
            break;
    }
}

// ---- the pack customization block (read only; docs/open-work.md)
std::vector<std::uint8_t> g_pack_prev;
void PackProbe(char* msg, std::size_t cap) {
    const std::uintptr_t sam = LocalSam();
    const std::uintptr_t eq = sam ? mem::Q(sam + kSamEquip) : 0;
    const std::uintptr_t holder = eq ? mem::Q(eq + kPackHolder) : 0;
    if (!holder) {
        std::snprintf(msg, cap, "guest_state 2: no pack block (no player or equipment)");
        return;
    }
    const std::uintptr_t blk = holder + kPackBlock;
    std::vector<std::uint8_t> b(0x21D8);
    if (!mem::Read(blk, b.data(), b.size())) {
        std::snprintf(msg, cap, "guest_state 2: the pack block did not read");
        return;
    }
    int used = 0;
    for (int i = 0; i < 30; ++i) {
        const std::uint8_t* e = b.data() + 0x120 * i;
        std::int32_t i4 = 0;
        std::int16_t s1a = 0, s1c = 0;
        std::memcpy(&i4, e + 4, 4);
        std::memcpy(&s1a, e + 0x1A, 2);
        std::memcpy(&s1c, e + 0x1C, 2);
        if (e[0] || i4 || e[0x18] || s1a || s1c) {
            ++used;
            Log("[gstate] pack block entry %2d: +0 %u, +4 %d, +0x18 %u, +0x1A %d, +0x1C %d", i, e[0], i4, e[0x18], s1a, s1c);
        }
    }
    float f21c4 = 0, dur = 0;
    std::int32_t lvl = 0;
    std::memcpy(&f21c4, b.data() + 0x21C4, 4);
    std::memcpy(&lvl, b.data() + 0x21CC, 4);
    std::memcpy(&dur, b.data() + 0x21D0, 4);
    int diff = 0;
    if (g_pack_prev.size() == b.size())
        for (std::size_t i = 0; i < b.size(); ++i) diff += g_pack_prev[i] != b[i];
    const stx::Sha256 h = stx::Sha256Of(b.data(), b.size());
    char hex[17];
    Hex(h.data(), 8, hex);
    Log("[gstate] pack block (read only): %d entr%s used, +0x21C0 %u, +0x21C4 %.3f, cover worn %u level %d durability %.3f; hash %s; %s", used, used == 1 ? "y" : "ies",
        b[0x21C0], f21c4, b[0x21C8], lvl, dur, hex, g_pack_prev.empty() ? "the first probe" : diff ? "bytes differ from the last probe" : "same as the last probe");
    if (diff) Log("[gstate] pack block: %d byte(s) differ from the last probe", diff);
    g_pack_prev = b;
    std::snprintf(msg, cap, "guest_state 2: pack block hash %s, %d entries used, cover %u/%d/%.2f", hex, used, b[0x21C8], lvl, dur);
}

}  // namespace

void Install(const Config& cfg, const std::wstring& mod_dir) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_on = cfg.guest_state && cfg.host_save && g_role != 0;
    g_pos_on = cfg.guest_state_pos;
    g_pos_max = cfg.guest_state_pos_max_m;
    g_backpack = cfg.guest_state_backpack;
    g_dir = automation::Enabled() ? automation::OutDir() : mod_dir;
    if (!g_role) return;
    if (!g_on) {
        Log("[gstate] %s: guest_state off (%s)", RoleName(), !cfg.guest_state ? "guest_state=0" : "host_save=0");
        return;
    }
    if (g_role == 1)
        Log("[gstate] host: guest_state on: the guest's state is kept in this game's folder (guest-state\\<host>\\<guest>.txt; never a save)");
    else
        Log("[gstate] guest: guest_state on: her state is kept on the host's machine and put back when she joins again (position %s, max %.0f m)",
            g_pos_on ? "on" : "off (guest_state_pos=0)", g_pos_max);
}

bool On() noexcept { return g_on; }

void Tick(double now_ms) noexcept {
    if (!g_on || g_role != 2) return;
    if (!automation::SavesRedirected()) return;  // never against a real save
    GuestTick(now_ms);
}

void BeforeLoad(const char* why) noexcept {
    if (!g_on || g_role != 2 || !g_g.first_done) return;
    if (g_g.w != GuestState::W::live && g_g.w != GuestState::W::held) return;
    char w[96];
    std::snprintf(w, sizeof(w), "before the load (%s)", why && why[0] ? why : "a host save");
    g_g.last_body.clear();
    SendNow(g_g.last_tick, w);  // r14 fixer: the game clock (the non-null reason forces the send)
}

bool IsWire(const std::uint8_t* b, std::size_t n) noexcept { return G::IsGst(b, n); }

void OnWire(unsigned slot, const std::uint8_t* b, std::size_t n, double now_ms) noexcept {
    G::Msg m;
    if (!g_on || slot > 1) return;
    if (!G::DecodeMsg(b, n, &m)) {
        ++g_slot[slot].refused;
        return;
    }
    std::string all;
    if (!g_slot[slot].rx.Feed(m, &all)) return;
    if (g_role == 1) HostOnComplete(slot, m.kind, all, now_ms);
    else GuestOnComplete(m.kind, all);
}

void WorkerTick(double now_ms, bool connected) noexcept {
    if (!g_on) return;
    if (g_role == 1) {
        for (unsigned i = 0; i < 2; ++i) {
            Slot& s = g_slot[i];
            const bool up = i == 0 ? connected : link::GuestSlotConnected(1);
            if (s.dirty && ((!up && s.was_connected) || now_ms - s.last_write >= 10000)) HostWrite(i, now_ms);  // at the drop, else every 10 s
            if (!up && s.was_connected) s.tx.clear();
            s.was_connected = up;
            if (up) Flush(i);
        }
        return;
    }
    Out o;
    {
        std::lock_guard<std::mutex> l(g_mu);
        o = g_out;
        g_out.ask = g_out.put = false;
    }
    if (o.ask) Queue(0, G::Kind::ask, o.key);
    if (o.put) {
        // r14 fixer: only her newest PUT waits (the link down for a while queued one per 10 s, all sent stale on reconnect); a PUT
        // whose first parts already went is dropped too: the host's assembler starts over at the new transfer
        std::deque<std::vector<std::uint8_t>>& tx = g_slot[0].tx;
        for (auto it = tx.begin(); it != tx.end();)
            it = it->size() > 4 && (*it)[4] == static_cast<std::uint8_t>(G::Kind::put) ? tx.erase(it) : it + 1;
        Queue(0, G::Kind::put, o.put_text);
    }
    if (connected) Flush(0);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 2) {
        if (!g_on) return std::snprintf(msg, cap, "guest_state 2: guest_state is off"), false;
        PackProbe(msg, cap);
        return true;
    }
    if (op == 1) {
        if (!g_on || g_role != 2) return std::snprintf(msg, cap, "guest_state 1: the guest with guest_state=1 only"), false;
        if (!g_g.answered) return std::snprintf(msg, cap, "guest_state 1: no answer from the host yet: nothing sent"), false;
        g_g.last_body.clear();
        SendNow(g_g.last_tick, "debug action");
        return std::snprintf(msg, cap, "guest_state 1: her state rev %u queued", g_g.rev), true;
    }
    if (g_role == 1) {
        Log("[gstate] host: status: guest_state=%d; guest 1: %u ask(s), %u put(s), %u write(s), %u refused%s; guest 2: %u ask(s), %u put(s), %u write(s)", g_on ? 1 : 0,
            g_slot[0].asks, g_slot[0].puts, g_slot[0].writes, g_slot[0].refused, g_slot[0].dirty ? " (a write pending)" : "", g_slot[1].asks, g_slot[1].puts,
            g_slot[1].writes);
        return std::snprintf(msg, cap, "guest_state: host, %u write(s)", g_slot[0].writes + g_slot[1].writes), true;
    }
    Log("[gstate] guest: status: guest_state=%d pos=%d; key %s; %s; stored %s rev %u; world #%u %s, verdict: %s; %s; %u put(s), acked rev %u; %u retr%s", g_on ? 1 : 0,
        g_pos_on ? 1 : 0, g_g.key.empty() ? "unknown" : "known", g_g.answered ? "answered" : "not answered", g_g.have_stored ? "yes" : "no", g_g.stored.rev, g_g.serial,
        WName(g_g.w), G::WorldName(g_g.verdict), g_g.result, g_g.puts, g_g.acked, g_g.retries, g_g.retries == 1 ? "y" : "ies");
    return std::snprintf(msg, cap, "guest_state: %s; %s", WName(g_g.w), g_g.result), true;
}

}  // namespace st::gstate
