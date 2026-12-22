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

// ---------------------------------------------------------------- r15 (B4): the pack's customization, its byte checks
// T = [equipment +0x4CB8] +0x3E0 (guest_state_rules.hpp bp). The commit 0x142937010(T, src) memcpys src into T's pending copy
// (T+0x21D8) and sets T+0x51F8 bits 1 / 8; the backpack entity's own update applies it next frame (options, figure, paint,
// cover). The game's load does the same with the save's block and sets bit 4 (the pouch capacities recomputed). The mod mimics
// that load; it never drives the menu's editor [0x147BEB0E0] (a stale cache, and its close sends telemetry).
constexpr std::uintptr_t kCommit = 0x142937010, kIdCounter = 0x144BACDA8, kItemMgr = 0x147C0DD98, kFactDb = 0x145794720, kFactRead = 0x141AFCC10;
constexpr std::uintptr_t kColourCtx = 0x1448887B0, kUiRes = 0x147C00128, kMenuEditor = 0x147BEB0E0;
constexpr std::uintptr_t kOptTable = 0x144BB40B0, kFigTable = 0x144BB42E0, kCoverTable = 0x144BB4328;
constexpr std::uintptr_t kPackBits = 0x51F8;  // T + 0x51F8: the state byte
enum : unsigned { kPApply = 1, kPUnlock = 2 };
const Site kPackSites[] = {
    {kCommit, "40 53 48 83 EC 20 48 8B D9 41 B8 D8 21 00 00 48 81 C1 D8 21 00 00 E8", "the pack commit 0x142937010 (memcpy 0x21D8 into T+0x21D8)", kPApply},
    {0x1427E7318, "48 8B 83 B8 4C 00 00 49 8D 95 D8 33 00 00 48 85 C0 48 8D 48 E0 49 0F 44", "the load's commit of the save's pack (+0x4CB8, -0x20)", kPApply},
    {0x1427E7340, "BA F8 55 00 00 48 85 C0 48 8D 88 D8 55 00 00", "the load's bit 4 (holder +0x55D8 = T+0x51F8)", kPApply},
    {0x142937080, "80 8B F8 51 00 00 01", "the commit's bit 1 (T+0x51F8)", kPApply},
    {0x1429370E9, "80 8B F8 51 00 00 08", "the commit's bit 8 (T+0x51F8)", kPApply},
    {0x14293C8E1, "80 88 F8 51 00 00 02", "the menu-open bit 2 (T+0x51F8)", kPApply},
    {0x1426E7BA5, "8B 15 ?? ?? ?? ?? 48 8B 74 24 38 8D 42 01 89 05", "the option id counter (id = counter++)", kPApply},
    {0x14343B14D, "48 8B 14 C8 80 7A 6C 05 0F 85", "the menu's unlock test (resource +0x6C == 5)", kPUnlock},
    {0x14343B16E, "4C 8B 42 48 4D 85 C0 74 ?? 49 8D 91 88 01 00 00", "the unlock test's fact (+0x48, catalogue +0x188)", kPUnlock},
    {0x14343A6A0, "48 63 41 08 45 33 C9 85 C0 7E 24 4C 8B 59 10", "the item lookup (catalogue +0x08 / +0x10)", kPUnlock},
    {kFactRead, "48 89 5C 24 20 55 56 57 48 83 EC 20 48 8D 59 18", "the fact read 0x141AFCC10", kPUnlock},
    {0x141B0A700, "48 8D 05 ?? ?? ?? ?? C3", "the colour facts' context", kPUnlock},
    {0x143006416, "48 8B 81 88 03 00 00", "the colour list (+0x388)", kPUnlock},
};
struct RipSite {
    std::uintptr_t insn;
    unsigned rel, len;
    std::uintptr_t target;
    const char* what;
    unsigned feat;
};
const RipSite kPackRips[] = {
    {0x1426E7BA5, 2, 6, kIdCounter, "the option id counter 0x144BACDA8", kPApply},
    {0x14343B134, 3, 7, kItemMgr, "the item catalogue 0x147C0DD98", kPUnlock},
    {0x14343B197, 3, 7, kFactDb, "the fact database 0x145794720", kPUnlock},
    {0x141B0A700, 3, 7, kColourCtx, "the colour facts' context 0x1448887B0", kPUnlock},
    {0x1430125B9, 3, 7, kUiRes, "the UI resources 0x147C00128", kPUnlock},
};

// ---------------------------------------------------------------- shared state
std::mutex g_mu;  // everything the worker and the game thread share below
bool g_on = false, g_pos_on = false;
int g_role = 0;  // 1 host, 2 guest
double g_pos_max = 2000;
int g_backpack = 0;
bool g_dev = false;  // r15 (B4): dev tools or a hidden run (the debug action's pack edits)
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
Slot g_slot[link::kMaxGuests];  // a host: one per guest's link slot; a guest: [0], the host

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
    if (slot >= link::kMaxGuests) return;
    Slot& s = g_slot[slot];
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
    if (slot >= link::kMaxGuests) return;
    Slot& s = g_slot[slot];
    while (!s.tx.empty()) {
        const bool later = g_role == 1 && slot > 0;  // a further guest has a save channel of her own
        if ((later ? link::SaveQueuedTo(slot) : link::SaveQueued()) >= 24) return;
        const std::vector<std::uint8_t>& m = s.tx.front();
        const bool ok = later ? link::SendSaveTo(slot, m.data(), m.size()) : link::SendSave(m.data(), m.size());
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
    if (slot >= link::kMaxGuests) return;
    Slot& s = g_slot[slot];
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
    if (slot >= link::kMaxGuests) return;
    Slot& s = g_slot[slot];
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

// r15 (B4): the pack's customization (defined below GuestTick)
namespace B = G::bp;
void PackTick(double now, bool ready, std::uint32_t serial);
void PackOnStored(const G::State& st);
void PackSnap(const char* why);
bool PackForStore(const G::State* stored, B::Layout* out);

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
        PackForStore(g_g.have_stored ? &st : nullptr, &s.bpack);  // r15 (B4): her stored layout (kept unchanged in an earlier world)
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
        std::uint32_t held[32], idxs[32];  // r15: up to 32 holds (lost_take_rules.hpp kHoldMax)
        const int nh = wcargo::HeldForHer(held, idxs, 32);
        K::Kit hk;
        if (nh > 0) {
            G::HeldSlot hs[32];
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
    PackForStore(g_g.have_stored ? &st : nullptr, &s.bpack);  // r15 (B4): her pack's customization (a host with kCap3GuestPack only)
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

char g_bp_desc[96];  // r15 (B4): SendNow's log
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
        Log("[gstate] guest: her state rev %u sent (%s; %zu bytes: kit %d piece(s), pack %d, battery %.2f, health %.2f, stamina %.2f, BB %d, boots %d/%.2f, spot %s%s; "
            "backpack layout %s)",
            s.rev, why ? why : first_after_forced ? "changed, the first since a forced send" : "changed", text.size(), s.kit.pieces, s.pack.pieces, s.vit.battery, s.vit.health, s.vit.stamina, s.vit.bb, s.vit.boots_type,
            s.vit.boots, s.pos.valid ? "yes" : "none", g_g.held ? "; held world: her stored world part kept" : "",
            s.bpack.valid ? (std::snprintf(g_bp_desc, sizeof(g_bp_desc), "%d option(s), colour %.0f, figure %u", s.bpack.n, s.bpack.colour, s.bpack.figure), g_bp_desc) : "none");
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
                    Log("[gstate] guest: the host sent her stored state: rev %u (kit %d piece(s), pack %d, look %s, world part %s, %u s of play; backpack "
                        "layout %s)", st.rev, st.kit.pieces, st.pack.pieces, st.look.valid ? "yes" : "no", st.world ? "yes" : "no", st.host_pt,
                        st.bpack.valid ? "yes" : "none");
                    PackOnStored(st);  // r15 (B4)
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
    PackTick(now, ready, coop::LocalWorldSerial());  // r15 (B4): her pack's customization, every load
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

// ---------------------------------------------------------------- r15 (B4): the pack's customization (guest_state_backpack)
// The guest keeps one layout of her own (her stored one from the host's file, or her newest change in this game process) and
// puts it on her Sam's pack after every load of the host's save (each load gives his layout), filtered to what that world has
// unlocked. It mimics the game's own load: a copy of the live block with her cells and globals, the commit 0x142937010, bit 4.
// Her change (the private room's menu) is taken from the block when the menu closes and every 2 s while settled.
unsigned g_pfeat = 0;
bool g_pchecked = false;
bool PackCheck() {
    if (g_pchecked) return (g_pfeat & (kPApply | kPUnlock)) == (kPApply | kPUnlock);
    g_pchecked = true;
    unsigned miss = 0;
    for (const Site& s : kPackSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) {
            miss |= s.feat;
            Log("[gstate] pack: byte check FAILED: %s at 0x%llX: her pack's customization is not kept", s.what, static_cast<unsigned long long>(s.va));
        }
    for (const RipSite& r : kPackRips)
        if (mem::RipTarget(A(r.insn), r.rel, r.len) != A(r.target)) {
            miss |= r.feat;
            Log("[gstate] pack: byte check FAILED: %s (0x%llX): her pack's customization is not kept", r.what, static_cast<unsigned long long>(r.insn));
        }
    // the NameCode tables: each row starts with its own index; type 13 (Patch00) is 1345665298
    std::uint8_t t0 = 0xFF, t1 = 0xFF, t13 = 0, f1 = 0;
    std::uint32_t c13 = 0;
    if (!mem::Rd(A(kOptTable), t0) || !mem::Rd(A(kOptTable) + 8, t1) || !mem::Rd(A(kOptTable) + 13 * 8, t13) || !mem::Rd(A(kOptTable) + 13 * 8 + 4, c13) ||
        !mem::Rd(A(kFigTable) + 8, f1) || t0 != 0 || t1 != 1 || t13 != 13 || c13 != 1345665298u || f1 != 1) {
        miss |= kPUnlock;
        Log("[gstate] pack: byte check FAILED: the option / figure NameCode tables (type 13's code %u): her pack's customization is not kept", c13);
    }
    g_pfeat = (kPApply | kPUnlock) & ~miss;
    Log("[gstate] pack: byte checks: apply %s, unlocks %s", (g_pfeat & kPApply) ? "ok" : "OFF", (g_pfeat & kPUnlock) ? "ok" : "OFF");
    return (g_pfeat & (kPApply | kPUnlock)) == (kPApply | kPUnlock);
}

std::uintptr_t PackT() {
    const std::uintptr_t sam = LocalSam();
    const std::uintptr_t eq = sam ? mem::Q(sam + kSamEquip) : 0;
    const std::uintptr_t holder = eq ? mem::Q(eq + kPackHolder) : 0;
    return holder ? holder + kPackBlock : 0;
}
bool PackBits(std::uintptr_t t, std::uint8_t* bits) { return t && mem::Rd(t + kPackBits, *bits); }
bool PackRead(std::uintptr_t t, std::vector<std::uint8_t>* b) {
    b->assign(B::kSize, 0);
    return t && mem::Read(t, b->data(), b->size());
}
bool CallCommit(std::uintptr_t t, const std::uint8_t* want) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, const void*)>(A(kCommit))(t, want);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool WriteBytes(std::uintptr_t a, const void* v, std::size_t n) {
    SIZE_T done = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(a), v, n, &done) && done == n;
}
// T+0x51F8 |= 4: the pouch capacities recomputed by the entity's next update (as the game's load does)
bool SetRecompute(std::uintptr_t t) {
    std::uint8_t b = 0;
    if (!mem::Rd(t + kPackBits, b)) return false;
    b = static_cast<std::uint8_t>(b | B::kBitRecompute);
    return WriteBytes(t + kPackBits, &b, 1);
}
bool CallFactRaw(std::uintptr_t db, std::uintptr_t ctx, std::uintptr_t fact, bool* out) noexcept {
    __try {
        *out = reinterpret_cast<std::uint8_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(A(kFactRead))(db, ctx, fact) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// The fact database's read (takes its shared lock, reads only), as the menu calls it; game thread.
// The fact is checked readable first (its key +8 and its default +0x30, what 0x141AFCC10 reads): a fault inside the read would
// leave the database's shared lock taken (solo-pack-probe 20261214-123944: a wrong colour list hung the game thread).
bool CallFact(std::uintptr_t ctx, std::uintptr_t fact, bool* out) {
    const std::uintptr_t db = mem::Q(A(kFactDb));
    std::uint64_t key = 0;
    std::uint8_t def = 0;
    if (!db || !fact || !(g_pfeat & kPUnlock) || !mem::Rd(fact + 8, key) || !mem::Rd(fact + 0x30, def)) return false;
    return CallFactRaw(db, ctx, fact, out);
}

const char* TypeName(std::uint8_t t, char* buf, std::size_t cap) {
    static const char* kNames[] = {"none", "BatteryCharger", "UtilityPouch", "AmmoLoader", "FourGrenadePouch", "GrenadePouch", "Balancer",
                                   "BatteryChargerLv2", "BatteryChargerLv3", "AmmoLoaderMini", "BatteryChargerMini", "BalancerLv2", "BalancerLv3"};
    if (t < sizeof(kNames) / sizeof(kNames[0])) return kNames[t];
    if (t >= B::kFirstPatch && t <= B::kLastPatch) std::snprintf(buf, cap, "Patch%02d", t - B::kFirstPatch);
    else std::snprintf(buf, cap, "type %u", t);
    return buf;
}

// The catalogue's listed items, as the menu walks them (catalogue +0x38 count, +0x40 handles; the resource at +0x10 [handle >> 14
// & 0xFFF], its NameCode at +0x24); read once per apply or dump.
struct Items {
    bool ok = false;
    std::uintptr_t mgr = 0;
    std::vector<std::pair<std::uint32_t, std::uintptr_t>> res;  // NameCode, resource
};
Items IndexItems() {
    Items it;
    it.mgr = mem::Q(A(kItemMgr));
    std::int32_t n = 0;
    const std::uintptr_t list = it.mgr ? mem::Q(it.mgr + 0x40) : 0, arr = it.mgr ? mem::Q(it.mgr + 0x10) : 0;
    if (!it.mgr || !mem::Rd(it.mgr + 0x38, n) || n <= 0 || n > 20000 || !list || !arr) return it;
    std::vector<std::uint32_t> h(static_cast<std::size_t>(n));
    if (!mem::Read(list, h.data(), h.size() * 4)) return it;
    it.res.reserve(h.size());
    for (std::uint32_t v : h) {
        const std::uintptr_t r = mem::Q(arr + 8ull * ((v >> 14) & 0xFFF));
        std::uint32_t code = 0;
        if (r && mem::Rd(r + 0x24, code) && code) it.res.emplace_back(code, r);
    }
    it.ok = true;
    return it;
}
// The menu's own test (0x14343B0E0): listed, resource +0x6C == 5, +0x8D bit 0 needs bit 1, the fact at +0x48 (if any) true.
// 1 unlocked, 0 not; *why for the log.
int ItemUnlocked(const Items& it, std::uint32_t code, const char** why) {
    if (!it.ok) return *why = "the catalogue did not read", 0;
    if (!code) return *why = "no NameCode", 0;
    std::uintptr_t r = 0;
    for (const auto& p : it.res)
        if (p.first == code) r = p.second;
    if (!r) return *why = "not listed", 0;
    std::uint8_t cat = 0, fl = 0;
    if (!mem::Rd(r + 0x6C, cat) || !mem::Rd(r + 0x8D, fl)) return *why = "its resource did not read", 0;
    if (cat != 5) return *why = "not a customize item", 0;
    if ((fl & 1) && !(fl & 2)) return *why = "hidden", 0;
    const std::uintptr_t fact = mem::Q(r + 0x48);
    if (!fact) return *why = "unlocked (no fact)", 1;
    bool v = false;
    if (!CallFact(it.mgr + 0x188, fact, &v)) return *why = "its fact did not read", 0;
    *why = v ? "unlocked (its fact is true)" : "its fact is false";
    return v ? 1 : 0;
}
std::uint32_t TypeCode(std::uint8_t t) {
    std::uint8_t row = 0xFF;
    std::uint32_t code = 0;
    if (t == 0 || t > B::kLastPatch || !mem::Rd(A(kOptTable) + 8ull * t, row) || row != t || !mem::Rd(A(kOptTable) + 8ull * t + 4, code)) return 0;
    return code;
}
std::uint32_t FigureCode(std::uint8_t f) {
    std::uint8_t row = 0xFF;
    std::uint32_t code = 0;
    if (f == 0 || f > B::kFigures || !mem::Rd(A(kFigTable) + 8ull * f, row) || row != f || !mem::Rd(A(kFigTable) + 8ull * f + 4, code)) return 0;
    return code;
}
std::uint32_t CoverCode(int level) {
    std::int32_t row = -1;
    std::uint32_t code = 0;
    if (level < 0 || level > 1 || !mem::Rd(A(kCoverTable) + 8ull * level, row) || row != level || !mem::Rd(A(kCoverTable) + 8ull * level + 4, code)) return 0;
    return code;
}
// The colour list as the menu reaches it (0x1431340E0 -> 0x142FFFB10: [0x143006410(ui) + 0x388], where 0x143006410 returns
// [ui + 0x388] and loads it when null): [[[0x147C00128] + 0x388] + 0x388], only when already loaded (never the loader). 0 when
// it is not loaded or its 24 entries' ShaderColorIndex values do not read as colours (0..255).
std::uintptr_t ColourList() {
    const std::uintptr_t ui = mem::Q(A(kUiRes));
    const std::uintptr_t ref = ui ? mem::Q(ui + 0x388) : 0;
    const std::uintptr_t res = ref ? mem::Q(ref + 0x388) : 0;
    if (!res) return 0;
    for (int k = 0; k < 24; ++k) {
        std::uint16_t idx = 0xFFFF;
        if (!mem::Rd(res + 0x28 + 32ull * k, idx) || idx > 255) return 0;
    }
    return res;
}
// Her colour (a ShaderColorIndex) offered here: the feature's fact (+0x20), then the entry with that index: IsDefault (+0x18)
// or its fact (+0x10; 0x143007EA0 -> 0x14298C2C0(fact, 0x141B0A700() = &0x1448887B0)). -1: not checked (no list): hers is kept.
int ColourUnlocked(float colour, const char** why) {
    const std::uintptr_t res = ColourList();
    if (!res) return *why = "the colour list is not loaded or not read", -1;
    const std::uintptr_t feat = mem::Q(res + 0x20);
    bool v = true;
    if (feat && !CallFact(A(kColourCtx), feat, &v)) return *why = "the colour change's fact did not read", -1;
    if (!v) return *why = "the colour change is not opened here", 0;
    const long want = std::lround(colour);
    for (int k = 0; k < 24; ++k) {
        const std::uintptr_t e = res + 0x28 + 32ull * k;
        std::uint16_t idx = 0xFFFF;
        std::uint8_t def = 0;
        if (!mem::Rd(e, idx) || idx != want) continue;
        if (mem::Rd(e + 0x18, def) && def) return *why = "a default colour", 1;
        const std::uintptr_t fact = mem::Q(e + 0x10);
        bool on = false;
        if (fact && CallFact(A(kColourCtx), fact, &on) && on) return *why = "unlocked (its fact is true)", 1;
        return *why = "its fact is false", 0;
    }
    return *why = "not in the colour list", 0;
}
// This world's unlocks for her layout; each item left off logged ("not unlocked in this world").
B::Unlocks ReadUnlocks(const B::Layout& want, const B::Layout& world, std::uint32_t serial) {
    B::Unlocks u;
    const Items it = IndexItems();
    char nb[24];
    bool seen[256] = {};
    for (int k = 0; k < want.n; ++k) {
        const std::uint8_t t = want.opt[k].type;
        if (seen[t]) continue;
        seen[t] = true;
        const char* why = "?";
        const std::uint32_t code = TypeCode(t);
        u.type[t] = ItemUnlocked(it, code, &why) == 1;
        if (!u.type[t])
            Log("[gstate] pack: world #%u: her %s (NameCode %u) is not unlocked in this world (%s): left off her pack here; her stored layout keeps it", serial,
                TypeName(t, nb, sizeof(nb)), code, why);
    }
    u.figure[0] = true;
    if (want.figure) {
        const char* why = "?";
        const std::uint32_t code = FigureCode(want.figure);
        if (want.figure <= B::kFigures) u.figure[want.figure] = ItemUnlocked(it, code, &why) == 1;
        if (!(want.figure <= B::kFigures && u.figure[want.figure]))
            Log("[gstate] pack: world #%u: her figure %c (NameCode %u) is not unlocked in this world (%s): no figure here; her stored layout keeps it", serial,
                want.figure <= B::kFigures ? static_cast<char>('A' + want.figure - 1) : '?', code, why);
    }
    if (want.cover_worn && want.cover_level >= 0 && want.cover_level < B::kCoverLevels) {
        // the menu's two cover items are levels 0 and 1 (0x144BB4328); level 2 has no item of its own: it needs level 1's
        const char* why = "?";
        const std::uint32_t code = CoverCode(want.cover_level > 1 ? 1 : want.cover_level);
        u.cover[want.cover_level] = ItemUnlocked(it, code, &why) == 1;
        if (!u.cover[want.cover_level] && !(world.valid && world.cover_worn && world.cover_level == want.cover_level))
            Log("[gstate] pack: world #%u: her rain cover level %d (NameCode %u) is not unlocked in this world (%s): this world's cover stays", serial,
                want.cover_level, code, why);
    }
    const char* cwhy = "?";
    u.colour = ColourUnlocked(want.colour, &cwhy) != 0;  // -1 (not checked): hers is kept
    if (!u.colour && !(world.valid && std::fabs(world.colour - want.colour) <= 0.001f))
        Log("[gstate] pack: world #%u: her colour %.0f is not unlocked in this world (%s): this world's colour %.0f stays", serial, want.colour, cwhy,
            world.valid ? world.colour : 13.0f);
    return u;
}

struct Piece {
    std::uint32_t idx = 0, code = 0;
};
std::vector<Piece> SamPieces() {
    std::vector<Piece> r;
    static cargostrip::HeldPiece pcs[256];
    int n = 0, total = 0;
    if (cargostrip::ReadSamPieces(pcs, 256, &n, &total))
        for (int i = 0; i < n; ++i) r.push_back(Piece{pcs[i].idx, pcs[i].code});
    return r;
}

struct PackRun {
    bool want_valid = false, from_snap = false;
    B::Layout want;  // her layout: her stored one, or her newest change in this game process
    bool base_valid = false;
    B::Layout base;  // what this world's pack is meant to be now (the mod's last apply, or this world's own when nothing was applied)
    bool seen = false;
    std::uint32_t serial = 0;
    enum class P { idle, wait, verify, done, failed } ph = P::idle;
    double ready_at = 0, at = 0, now = 0;
    int tries = 0;
    bool filtered = false;  // this world left part of her layout off: her stored layout is kept unchanged here
    bool told_wait = false, told_unread = false, told_hold = false;
    std::uint8_t prev_bits = 0;
    double next_snap = 0;
    std::vector<std::uint8_t> want_blk;
    bool window = false;  // gstate::PackApplyWindow(): from the commit until 3 s after the verify
    double window_until = 0;
    std::vector<Piece> before;  // her Sam's pieces before the commit (the capacity recompute's moves and deletes are logged)
    unsigned applies = 0, snaps = 0, fails = 0, moved = 0;
    char result[220] = "nothing yet";
} g_pk;

bool PackOn() { return g_on && g_role == 2 && g_backpack == 1; }
const char* PackPhase() {
    switch (g_pk.ph) {
        case PackRun::P::idle: return "idle";
        case PackRun::P::wait: return "waiting";
        case PackRun::P::verify: return "verifying";
        case PackRun::P::done: return "done";
        case PackRun::P::failed: return "failed";
    }
    return "?";
}
// What a transition or a load in progress would make unsafe (her own game: the host's private room does not matter here).
const char* PackBlock() {
    const scene::CutSync c = scene::GetCutSync();
    if (c.kind != 0) return "a cutscene plays here";
    if (const char* b = coop::StoryCleanBlock()) return b;
    if (coop::HostSaveIncoming()) return "a load of the host's save is on its way";
    return nullptr;
}

void PackOnStored(const G::State& st) {
    if (!st.bpack.valid) return;
    char d[300];
    B::Describe(st.bpack, d, sizeof(d));
    if (!PackOn()) {
        Log("[gstate] pack: her stored layout is kept in her file but not put on (guest_state_backpack=0 here): %s", d);
        return;
    }
    if (g_pk.from_snap) {
        Log("[gstate] pack: her stored layout arrived after she changed her pack in this game: hers from this game stays (stored: %s)", d);
        return;
    }
    g_pk.want = st.bpack;
    g_pk.want_valid = true;
    Log("[gstate] pack: her stored layout: %s; put on after each load of the host's save", d);
    if (g_pk.seen && (g_pk.ph == PackRun::P::done || g_pk.ph == PackRun::P::failed)) g_pk.ph = PackRun::P::wait, g_pk.tries = 0, g_pk.told_wait = false;
}

bool PackForStore(const G::State* stored, B::Layout* out) {
    *out = B::Layout{};
    if (!scene::PeerCaps3(scenerules::kCap3GuestPack)) return false;  // a host that does not keep it (an older build, or its key off)
    if (PackOn() && g_pk.want_valid) *out = g_pk.want;
    else if (stored && stored->bpack.valid) *out = stored->bpack;  // kept as stored (the key off here, or nothing of hers in this game yet)
    return out->valid;
}

void PackDiffLog(const char* what) {
    const std::vector<Piece> after = SamPieces();
    int gone = 0;
    for (const Piece& p : g_pk.before) {
        bool still = false;
        for (const Piece& q : after) still = still || (q.idx == p.idx && q.code == p.code);
        if (still) continue;
        ++gone, ++g_pk.moved;
        Log("[gstate] pack: %s: her %s (piece #%u) left her Sam: the game's pouch capacity recompute (moved into a locker's slot 0x13, or "
            "deleted with no locker near); her own storage move, never a drop", what, K::NameOf(p.code), p.idx);
    }
    Log("[gstate] pack: %s: her Sam carries %zu piece(s) (was %zu): %d left her Sam during the recompute", what, after.size(), g_pk.before.size(), gone);
    g_pk.before.clear();
}

// The apply: a copy of the live block with her (filtered) layout, fresh ids, the commit, bit 4.
void PackApply(double now, std::uintptr_t t) {
    std::vector<std::uint8_t>& want = g_pk.want_blk;
    if (!PackRead(t, &want)) {
        Log("[gstate] pack: world #%u: the pack block did not read: not put on", g_pk.serial);
        g_pk.ph = PackRun::P::failed;
        return;
    }
    B::Layout world;
    const B::ReadWhy rw = B::FromBlock(want.data(), want.size(), &world);
    if (rw != B::ReadWhy::ok) {
        // r15 review fix: the commit copies 0x21D8 bytes into whatever PackT() names: only onto a block that reads as a pack layout
        // (a lifted option waits; anything else is not her Sam's pack: never written)
        if (rw == B::ReadWhy::held) {
            if (!g_pk.told_hold) Log("[gstate] pack: world #%u: an option is lifted in the live block: her layout waits", g_pk.serial);
            g_pk.told_hold = true;
            return;
        }
        Log("[gstate] pack: world #%u: the live pack block does not read as a pack layout (%s): not put on (nothing written)", g_pk.serial, B::ReadWhyName(rw));
        std::snprintf(g_pk.result, sizeof(g_pk.result), "world #%u: the live block is not a pack layout (%s): not put on", g_pk.serial, B::ReadWhyName(rw));
        g_pk.ph = PackRun::P::failed;
        return;
    }
    const B::Unlocks u = ReadUnlocks(g_pk.want, world, g_pk.serial);
    const B::Filtered f = B::Filter(g_pk.want, world, u);
    g_pk.filtered = f.Any();
    char d[300], w[300];
    B::Describe(f.out, d, sizeof(d));
    B::Describe(world, w, sizeof(w));
    if (world.valid && B::Same(f.out, world)) {
        g_pk.base = f.out, g_pk.base_valid = true, g_pk.ph = PackRun::P::done;
        std::snprintf(g_pk.result, sizeof(g_pk.result), "world #%u: already hers (%d option(s))", g_pk.serial, f.out.n);
        Log("[gstate] pack: world #%u: her pack is already as hers here: %s", g_pk.serial, d);
        return;
    }
    std::uint32_t counter = 0;
    if (!mem::Rd(A(kIdCounter), counter)) {
        Log("[gstate] pack: world #%u: the id counter did not read: not put on", g_pk.serial);
        g_pk.ph = PackRun::P::failed;
        return;
    }
    const std::uint32_t first = B::FirstId(counter), next = B::NextCounter(counter, f.out.n);
    if (!B::Build(want.data(), want.size(), f.out, first)) {
        Log("[gstate] pack: world #%u: her layout does not build (%s): not put on", g_pk.serial, d);
        g_pk.ph = PackRun::P::failed;
        return;
    }
    g_pk.before = SamPieces();
    const bool cw = WriteBytes(A(kIdCounter), &next, 4);
    const bool ok = cw && CallCommit(t, want.data());
    const bool b4 = ok && SetRecompute(t);
    ++g_pk.tries;
    if (!ok) {
        ++g_pk.fails;
        g_pk.ph = PackRun::P::failed;
        g_pk.before.clear();
        Log("[gstate] pack: world #%u: the commit FAILED (%s): her pack is not put on in this game process", g_pk.serial,
            cw ? "a fault" : "the id counter not written");
        if (cw) g_pfeat &= ~kPApply;
        return;
    }
    ++g_pk.applies;
    g_pk.base = f.out, g_pk.base_valid = true;
    g_pk.window = true, g_pk.window_until = 1e18;
    g_pk.ph = PackRun::P::verify, g_pk.at = now + 1500;
    char drop[200] = "";
    int at = 0;
    char nb[24];
    for (int i = 0; i < f.n_dropped && at < static_cast<int>(sizeof(drop)) - 24; ++i)
        at += std::snprintf(drop + at, sizeof(drop) - at, "%s%s", i ? ", " : "", TypeName(f.dropped[i], nb, sizeof(nb)));
    Log("[gstate] pack: world #%u: her layout put on (try %d): %s; ids %u..%u (counter %u -> %u); bit 4 %s; this world gave: %s%s%s%s%s%s", g_pk.serial,
        g_pk.tries, d, first, first + static_cast<std::uint32_t>(f.out.n ? f.out.n - 1 : 0), counter, next, b4 ? "set" : "NOT set", w,
        f.Any() ? "; not unlocked in this world: " : "", drop, f.figure ? (f.n_dropped ? ", her figure" : "her figure") : "",
        f.cover ? " (cover: this world's)" : "", f.colour ? " (colour: this world's)" : "");
}

void PackTick(double now, bool ready, std::uint32_t serial) {
    g_pk.now = now;
    if (!PackOn() || !automation::SavesRedirected()) return;
    if (!ready) return;
    if (!g_pk.seen || serial != g_pk.serial) {
        g_pk.seen = true, g_pk.serial = serial, g_pk.ph = PackRun::P::wait, g_pk.ready_at = now, g_pk.tries = 0, g_pk.filtered = false;
        g_pk.base_valid = false, g_pk.window = false, g_pk.before.clear();
        g_pk.told_wait = g_pk.told_unread = g_pk.told_hold = false, g_pk.next_snap = now + 5000;
    }
    if (!PackCheck()) {
        if (g_pk.ph != PackRun::P::failed) std::snprintf(g_pk.result, sizeof(g_pk.result), "the byte checks failed: not kept");
        g_pk.ph = PackRun::P::failed;
        return;
    }
    if (!(g_pfeat & kPApply)) {
        g_pk.ph = PackRun::P::failed;
        return;
    }
    const std::uintptr_t t = PackT();
    std::uint8_t bits = 0;
    if (!PackBits(t, &bits)) return;
    switch (g_pk.ph) {
        case PackRun::P::wait: {
            if (now - g_pk.ready_at < 3000) break;  // the world settles first (as guestcos's restore)
            if (!g_pk.want_valid) {
                // nothing of hers yet: her stored layout may still come with the host's answer (60 s at most)
                if (!g_g.answered && scene::PeerCaps3(scenerules::kCap3GuestState) && now - g_pk.ready_at < 60000) break;
                if (!B::Settled(bits)) break;
                std::vector<std::uint8_t> b;
                B::Layout l;
                if (PackRead(t, &b) && B::FromBlock(b.data(), b.size(), &l) == B::ReadWhy::ok) g_pk.base = l, g_pk.base_valid = true;
                g_pk.ph = PackRun::P::done;
                char d[300];
                B::Describe(g_pk.base, d, sizeof(d));
                std::snprintf(g_pk.result, sizeof(g_pk.result), "world #%u: no layout of hers: this world's stays", serial);
                Log("[gstate] pack: world #%u: no layout of hers stored yet: this world's (the host's save's) pack stays until she changes it: %s", serial, d);
                break;
            }
            if (const char* why = PackBlock()) {
                if (!g_pk.told_wait) Log("[gstate] pack: world #%u: her layout waits: %s", serial, why);
                g_pk.told_wait = true;
                break;
            }
            if (!B::Settled(bits)) break;
            PackApply(now, t);
            break;
        }
        case PackRun::P::verify: {
            if (now < g_pk.at) break;
            std::vector<std::uint8_t> cur;
            const bool rd = PackRead(t, &cur);
            const bool same = rd && B::Applied(cur.data(), g_pk.want_blk.data());
            if (same && !(bits & (B::kBitPending | B::kBitRecompute))) {
                g_pk.ph = PackRun::P::done;
                g_pk.window_until = now + 3000;
                std::snprintf(g_pk.result, sizeof(g_pk.result), "world #%u: her layout on (%d option(s)%s)", serial, g_pk.base.n,
                              g_pk.filtered ? ", part left off: not unlocked here" : "");
                Log("[gstate] pack: world #%u: after the apply (+%.1f s): her layout is on (ok); state bits 0x%02X", serial, (now - g_pk.at + 1500) / 1000.0, bits);
                break;
            }
            if (now - g_pk.at < 1000 && (bits & (B::kBitPending | B::kBitRecompute))) break;  // the entity still applies
            if (g_pk.tries >= 3) {
                ++g_pk.fails;
                g_pk.ph = PackRun::P::failed;
                g_pk.window_until = now + 3000;
                std::snprintf(g_pk.result, sizeof(g_pk.result), "world #%u: not on after 3 tries", serial);
                Log("[gstate] pack: world #%u: after 3 tries her layout is NOT on (state bits 0x%02X, %s): given up in this world", serial, bits,
                    rd ? "the block differs" : "the block did not read");
            } else {
                Log("[gstate] pack: world #%u: after try %d her layout is not on yet (state bits 0x%02X): again", serial, g_pk.tries, bits);
                g_pk.ph = PackRun::P::wait;
            }
            break;
        }
        case PackRun::P::done:
        case PackRun::P::failed: {
            if (B::MenuClosed(g_pk.prev_bits, bits)) {
                g_pk.next_snap = now + 500;  // her menu closed: her change is taken in 0.5 s
                Log("[gstate] pack: world #%u: her customize menu closed", serial);
            }
            if (g_pk.ph == PackRun::P::done && now >= g_pk.next_snap) {
                g_pk.next_snap = now + 2000;
                PackSnap(nullptr);
            }
            break;
        }
        case PackRun::P::idle:
            break;
    }
    g_pk.prev_bits = bits;
}

// Her change becomes her layout: the live block when settled and different from what this world's pack is meant to be.
void PackSnap(const char* why) {
    if (!PackOn() || !g_pk.seen || g_pk.ph != PackRun::P::done || !(g_pfeat & kPApply)) return;
    const std::uintptr_t t = PackT();
    std::uint8_t bits = 0;
    if (!PackBits(t, &bits) || !B::Settled(bits)) return;
    std::vector<std::uint8_t> b;
    B::Layout l;
    if (!PackRead(t, &b)) return;
    const B::ReadWhy rw = B::FromBlock(b.data(), b.size(), &l);
    if (rw != B::ReadWhy::ok) {
        if (!g_pk.told_unread) Log("[gstate] pack: world #%u: her pack is not read as a layout (%s): not taken", g_pk.serial, B::ReadWhyName(rw));
        g_pk.told_unread = true;
        return;
    }
    if (g_pk.base_valid && B::Same(l, g_pk.base)) return;
    char d[300];
    B::Describe(l, d, sizeof(d));
    if (g_g.held || g_pk.filtered) {
        if (!g_pk.told_hold)
            Log("[gstate] pack: world #%u: her pack changed in a world that %s: not taken (her stored layout stays for a later save): %s", g_pk.serial,
                g_g.held ? "is an earlier save" : "has not unlocked all of her layout", d);
        g_pk.told_hold = true;
        g_pk.base = l, g_pk.base_valid = true;
        return;
    }
    g_pk.want = l, g_pk.want_valid = true, g_pk.from_snap = true;
    g_pk.base = l, g_pk.base_valid = true;
    ++g_pk.snaps;
    std::snprintf(g_pk.result, sizeof(g_pk.result), "world #%u: her change taken (%d option(s))", g_pk.serial, l.n);
    Log("[gstate] pack: world #%u: her layout taken (%s): %s", g_pk.serial, why ? why : "her change", d);
}

// ---- the debug action guest_state 3 (dev tools or a hidden run; the edits on a sandboxed save only)
// An edit of the live layout the way the menu makes one: the changed option takes a fresh id from the counter, the others keep
// theirs; the commit, and bit 4 for a pouch change. Any role (the solo probe too).
template <class F>
bool PackEdit(const char* what, bool recompute, F edit, char* msg, std::size_t cap) {
    const std::uintptr_t t = PackT();
    std::uint8_t bits = 0;
    if (!PackBits(t, &bits)) return std::snprintf(msg, cap, "guest_state 3: no pack block (no player)"), false;
    if (!B::Settled(bits)) return std::snprintf(msg, cap, "guest_state 3: the pack is not settled (state bits 0x%02X)", bits), false;
    std::vector<std::uint8_t> blk;
    B::Layout l;
    B::ReadWhy rw = B::ReadWhy::size;
    if (!PackRead(t, &blk) || (rw = B::FromBlock(blk.data(), blk.size(), &l)) != B::ReadWhy::ok)
        return std::snprintf(msg, cap, "guest_state 3: the pack does not read as a layout (%s)", B::ReadWhyName(rw)), false;
    int fresh = -1;  // the option that takes a fresh id
    if (!edit(l, &fresh)) return std::snprintf(msg, cap, "guest_state 3: %s: nothing to change", what), false;
    std::uint32_t counter = 0;
    if (!mem::Rd(A(kIdCounter), counter)) return std::snprintf(msg, cap, "guest_state 3: the id counter did not read"), false;
    std::vector<std::uint8_t> want = blk;
    if (!B::Build(want.data(), want.size(), l, 1)) return std::snprintf(msg, cap, "guest_state 3: the edit does not build"), false;
    const std::uint32_t id_new = B::FirstId(counter);
    for (int k = 0; k < l.n; ++k) {
        const std::uint32_t id = k == fresh || l.opt[k].old_id == 0 ? id_new : l.opt[k].old_id;
        for (int i = 0; i < B::kCells; ++i)
            if (l.opt[k].cells & (1u << i)) B::Put32(want.data() + B::kCell * i + B::kId, id);
    }
    const std::uint32_t next = fresh >= 0 ? B::NextCounter(counter, 1) : counter;
    g_pk.before = SamPieces();
    if (fresh >= 0 && !WriteBytes(A(kIdCounter), &next, 4)) return std::snprintf(msg, cap, "guest_state 3: the id counter was not written"), false;
    if (!CallCommit(t, want.data())) return std::snprintf(msg, cap, "guest_state 3: the commit FAILED"), false;
    const bool b4 = recompute && SetRecompute(t);
    if (recompute) g_pk.window = true, g_pk.window_until = g_pk.now + 3000;  // the recompute's moves / deletes logged 3 s later
    char d[300];
    B::Describe(l, d, sizeof(d));
    Log("[gstate] pack TEST: %s: committed: %s; %s%s", what, d, fresh >= 0 ? "a fresh id for the changed option" : "ids kept",
        recompute ? (b4 ? "; bit 4 set" : "; bit 4 NOT set") : "");
    if (fresh >= 0) Log("[gstate] pack TEST: the changed option's id %u (counter %u -> %u)", id_new, counter, next);
    std::snprintf(msg, cap, "guest_state 3: %s committed", what);
    return true;
}

void PackDump(char* msg, std::size_t cap, bool table) {
    const std::uintptr_t t = PackT();
    std::uint8_t bits = 0;
    std::vector<std::uint8_t> b;
    if (!PackBits(t, &bits) || !PackRead(t, &b)) {
        std::snprintf(msg, cap, "guest_state 3: no pack block (no player)");
        return;
    }
    char nb[24];
    int used = 0;
    for (int i = 0; i < B::kCells; ++i) {
        const std::uint8_t* c = b.data() + B::kCell * i;
        if (!c[B::kType] && !B::U32(c + B::kId)) continue;
        ++used;
        std::uint8_t pay[B::kPayload];
        std::memcpy(pay, c + B::kPayloadAt, B::kPayload);
        std::uintptr_t ent = 0;
        mem::Rd(t + 0x43B0 + 0x60ull * i + 0x48, ent);  // the runtime cell record's spawned option entity ([9])
        Log("[gstate] pack dump cell %2d (x %d y %d): %s, id %u, anchor %u, rot %u, flags 0x%X, +0x1E 0x%02X, entity %s, payload %s", i, i % 5, i / 5,
            TypeName(c[B::kType], nb, sizeof(nb)), B::U32(c + B::kId), c[B::kAnchor], B::U16(c + B::kRot), B::U16(c + B::kFlags), c[B::kB1e],
            ent ? "yes" : "none", B::PayloadHex(pay).c_str());
    }
    B::Layout l;
    const B::ReadWhy rw = B::FromBlock(b.data(), b.size(), &l);
    char d[300];
    B::Describe(l, d, sizeof(d));
    std::uint32_t counter = 0;
    mem::Rd(A(kIdCounter), counter);
    const std::uintptr_t ed = mem::Q(A(kMenuEditor));
    const std::uintptr_t cached = ed ? mem::Q(ed + 0x43B0) : 0;
    std::uintptr_t fig = 0;
    mem::Rd(t + 0x51C8, fig);
    std::int32_t lvl = 0;
    std::memcpy(&lvl, b.data() + B::kCoverLevel, 4);
    const std::vector<Piece> pcs = SamPieces();
    K::Kit kit;
    for (const Piece& p : pcs) K::Add(kit, p.code);
    char ks[300];
    K::Summary(kit, ks, sizeof(ks));
    const stx::Sha256 h = stx::Sha256Of(b.data(), b.size());
    char hex[17];
    Hex(h.data(), 8, hex);
    Log("[gstate] pack dump: %d cell(s) used; layout %s (%s); figure %u, colour %.3f, cover worn %u level %d durability %.3f; state bits 0x%02X; id "
        "counter %u; figure entity %s; the menu editor's cached block %s; hash %s",
        used, rw == B::ReadWhy::ok ? d : "-", B::ReadWhyName(rw), b[B::kFigure], B::F32(b.data() + B::kColour), b[B::kCoverWorn], lvl,
        B::F32(b.data() + B::kCoverDur), bits, counter, fig ? "yes" : "none",
        !ed ? "(no editor)" : !cached ? "(none cached)" : cached == t ? "= the live one" : "STALE (another block)", hex);
    Log("[gstate] pack dump: her Sam carries %zu piece(s); kit: %s", pcs.size(), ks);
    if (PackCheck() || (g_pfeat & kPUnlock)) {
        const Items it = IndexItems();
        if (table)
            for (int tt = 1; tt <= B::kLastPatch; ++tt) {
                const char* why = "?";
                const std::uint32_t code = TypeCode(static_cast<std::uint8_t>(tt));
                const int v = ItemUnlocked(it, code, &why);
                Log("[gstate] pack unlock: %s (NameCode %u): %s", TypeName(static_cast<std::uint8_t>(tt), nb, sizeof(nb)), code, v ? "unlocked" : why);
            }
        else
            for (int k = 0; k < l.n; ++k) {
                const char* why = "?";
                const int v = ItemUnlocked(it, TypeCode(l.opt[k].type), &why);
                Log("[gstate] pack unlock: on her pack: %s at cell %d: %s", TypeName(l.opt[k].type, nb, sizeof(nb)), l.opt[k].anchor, v ? "unlocked" : why);
            }
        for (int f = 1; f <= B::kFigures; ++f) {
            if (!table && f != b[B::kFigure]) continue;
            const char* why = "?";
            const int v = ItemUnlocked(it, FigureCode(static_cast<std::uint8_t>(f)), &why);
            Log("[gstate] pack unlock: figure %c (NameCode %u): %s", 'A' + f - 1, FigureCode(static_cast<std::uint8_t>(f)), v ? "unlocked" : why);
        }
        for (int lv = 0; lv < 2; ++lv) {
            const char* why = "?";
            const int v = ItemUnlocked(it, CoverCode(lv), &why);
            Log("[gstate] pack unlock: rain cover item level %d (NameCode %u): %s", lv, CoverCode(lv), v ? "unlocked" : why);
        }
        const char* cwhy = "?";
        const int cv = ColourUnlocked(B::F32(b.data() + B::kColour), &cwhy);
        Log("[gstate] pack unlock: her colour %.0f: %s; %zu catalogue item(s) listed", B::F32(b.data() + B::kColour), cv == 1 ? "offered" : cwhy, it.res.size());
        if (table) {
            const std::uintptr_t res = ColourList();
            if (!res) Log("[gstate] pack unlock: the colour list is not loaded or not read");
            for (int k = 0; res && k < 24; ++k) {
                const std::uintptr_t e = res + 0x28 + 32ull * k;
                std::uint16_t idx = 0;
                std::uint8_t def = 0;
                mem::Rd(e, idx), mem::Rd(e + 0x18, def);
                const std::uintptr_t fact = mem::Q(e + 0x10);
                bool on = false;
                const bool rd = fact && CallFact(A(kColourCtx), fact, &on);
                Log("[gstate] pack unlock: colour entry %d: index %u, default %u, fact %s", k, idx, def, !fact ? "none" : !rd ? "not read" : on ? "true" : "false");
            }
        }
    }
    std::snprintf(msg, cap, "guest_state 3 %d: %d cell(s), %s, bits 0x%02X, hash %s", table ? 7 : 0, used, rw == B::ReadWhy::ok ? "a layout" : B::ReadWhyName(rw), bits, hex);
}

// Op 5 / 6 (the guest): her layout set to a test layout and put on through the real apply (the filter, fresh ids, the commit,
// the verify), then sent to the host like her own change. 5: the live one with another colour, a figure and a moved (or added)
// patch. 6: the live one plus the highest figure and the highest patch this world has unlocked (the late items).
bool PackTestLayout(bool late, int a, int b, char* msg, std::size_t cap) {
    if (!PackOn()) return std::snprintf(msg, cap, "guest_state 3 %d: the guest with guest_state_backpack=1 only", late ? 6 : 5), false;
    const std::uintptr_t t = PackT();
    std::vector<std::uint8_t> blk;
    B::Layout l;
    if (!PackRead(t, &blk) || B::FromBlock(blk.data(), blk.size(), &l) != B::ReadWhy::ok)
        return std::snprintf(msg, cap, "guest_state 3: the pack does not read as a layout"), false;
    char nb[24], line[220] = "";
    if (!late) {
        l.colour = a > 0 ? static_cast<float>(a) : (std::lround(l.colour) == 4 ? 9.0f : 4.0f);
        l.figure = static_cast<std::uint8_t>(b > 0 && b <= B::kFigures ? b : l.figure % B::kFigures + 1);
        int from = -1;
        const bool mv = B::MovePatch(l, -1, B::kFirstPatch, &from);
        std::snprintf(line, sizeof(line), "colour %.0f, figure %c, %s", l.colour, 'A' + l.figure - 1,
                      mv ? (from >= 0 ? "a patch moved" : "a patch added") : "no free cell for a patch");
    } else {
        if (!(g_pfeat & kPUnlock)) return std::snprintf(msg, cap, "guest_state 3 6: the unlock checks failed"), false;
        const Items it = IndexItems();
        const char* why = "?";
        int fig = 0, patch = 0;
        for (int f = B::kFigures; f >= 1 && !fig; --f)
            if (ItemUnlocked(it, FigureCode(static_cast<std::uint8_t>(f)), &why) == 1) fig = f;
        bool on[256] = {};
        for (int k = 0; k < l.n; ++k) on[l.opt[k].type] = true;
        for (int p = B::kLastPatch; p >= B::kFirstPatch && !patch; --p)
            if (!on[p] && ItemUnlocked(it, TypeCode(static_cast<std::uint8_t>(p)), &why) == 1) patch = p;
        if (fig) l.figure = static_cast<std::uint8_t>(fig);
        bool added = patch && B::AddOne(l, static_cast<std::uint8_t>(patch));
        int swapped = -1;  // a full pack (the 100 % / post-game save's): the late patch takes a 1x1 patch's place
        for (int k = 0; patch && !added && k < l.n; ++k)
            if (l.opt[k].type >= B::kFirstPatch && l.opt[k].type <= B::kLastPatch && B::Bits(l.opt[k].cells) == 1) {
                l.opt[k].type = static_cast<std::uint8_t>(patch), swapped = l.opt[k].anchor, added = true;
                std::memset(l.opt[k].payload, 0, sizeof(l.opt[k].payload)), std::memset(l.opt[k].rest, 0, sizeof(l.opt[k].rest));
            }
        char where[48] = "";
        if (swapped >= 0) std::snprintf(where, sizeof(where), " in place of the patch at cell %d", swapped);
        std::snprintf(line, sizeof(line), "the late items: figure %c (NameCode %u)%s, %s (NameCode %u)%s", fig ? static_cast<char>('A' + fig - 1) : '-',
                      fig ? FigureCode(static_cast<std::uint8_t>(fig)) : 0, fig ? "" : " (none unlocked)",
                      patch ? TypeName(static_cast<std::uint8_t>(patch), nb, sizeof(nb)) : "no patch", patch ? TypeCode(static_cast<std::uint8_t>(patch)) : 0,
                      added ? where : " (not added)");
    }
    g_pk.want = l, g_pk.want_valid = true, g_pk.from_snap = true;
    if (g_pk.seen) g_pk.ph = PackRun::P::wait, g_pk.tries = 0, g_pk.told_wait = false, g_pk.ready_at = 0;
    char d[300];
    B::Describe(l, d, sizeof(d));
    Log("[gstate] pack TEST: her layout set to a test layout (%s): %s; put on now", line, d);
    std::snprintf(msg, cap, "guest_state 3 %d: test layout set (%s)", late ? 6 : 5, line);
    return true;
}

bool PackCommand(int op, double a, double b, char* msg, std::size_t cap) {
    if (!g_dev) return std::snprintf(msg, cap, "guest_state 3: dev tools or a hidden run only"), false;
    PackCheck();
    if (!(g_pfeat & kPApply)) return std::snprintf(msg, cap, "guest_state 3: the pack's byte checks failed"), false;
    if (op == 0 || op == 7) {
        PackDump(msg, cap, op == 7);
        return true;
    }
    if (!automation::SavesRedirected()) return std::snprintf(msg, cap, "guest_state 3 %d: refused: this game plays on its real save", op), false;
    const int ia = static_cast<int>(a), ib = static_cast<int>(b);
    switch (op) {
        case 1:
            return PackEdit("colour", false, [&](B::Layout& l, int*) { l.colour = static_cast<float>(ia); return true; }, msg, cap);
        case 2:
            return PackEdit("figure", false, [&](B::Layout& l, int*) {
                l.figure = static_cast<std::uint8_t>(ia < 0 ? 0 : ia > B::kFigures ? B::kFigures : ia);
                return true;
            }, msg, cap);
        case 3:
            return PackEdit("a 1x1 patch moved", true, [&](B::Layout& l, int* fresh) {
                int from = -1;
                const std::uint8_t add = static_cast<std::uint8_t>(ib >= B::kFirstPatch && ib <= B::kLastPatch ? ib : B::kFirstPatch);
                if (!B::MovePatch(l, ia > 0 ? ia : -1, add, &from, fresh)) return false;
                Log("[gstate] pack TEST: patch %s %d -> cell %d", from >= 0 ? "moved from cell" : "added (no 1x1 patch on the pack), type", from >= 0 ? from : add,
                    *fresh >= 0 ? l.opt[*fresh].anchor : -1);
                return true;
            }, msg, cap);
        case 4: {
            std::vector<std::uint8_t> blk;
            B::Layout cur;
            bool any = false;
            if (PackRead(PackT(), &blk) && B::FromBlock(blk.data(), blk.size(), &cur) == B::ReadWhy::ok)
                for (int k = 0; k < cur.n; ++k) any = any || cur.opt[k].type == B::kGrenadePouch4 || cur.opt[k].type == B::kGrenadePouch;
            if (!any) {
                Log("[gstate] pack TEST: no grenade pouch on her pack: nothing removed");
                return std::snprintf(msg, cap, "guest_state 3 4: no grenade pouch on the pack"), true;
            }
        }
            return PackEdit("a grenade pouch removed", true, [&](B::Layout& l, int*) {
                char nb[24];
                const std::uint8_t t = B::RemoveType(l, B::kGrenadePouch4, B::kGrenadePouch);
                if (t) Log("[gstate] pack TEST: removing her %s", TypeName(t, nb, sizeof(nb)));
                return t != 0;
            }, msg, cap);
        case 5:
        case 6:
            return PackTestLayout(op == 6, ia, ib, msg, cap);
        default:
            break;
    }
    return std::snprintf(msg, cap, "guest_state 3 <op>: 0 dump, 1 colour, 2 figure, 3 move a patch, 4 remove a grenade pouch, 5 / 6 test layouts, 7 unlock table"),
           false;
}

// The window logging also for an edit outside the guest's world flow (the solo probe): game thread, each tick.
void PackWindowTick(double now) {
    g_pk.now = now;
    if (g_pk.window && g_pk.window_until < 1e17 && now >= g_pk.window_until) {
        g_pk.window = false;
        PackDiffLog(g_pk.ph == PackRun::P::done || g_pk.ph == PackRun::P::failed ? "after the apply" : "after the edit");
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
    g_dev = cfg.dev_tools || automation::Enabled();
    g_dir = automation::Enabled() ? automation::OutDir() : mod_dir;
    if (!g_role) return;
    if (!g_on) {
        Log("[gstate] %s: guest_state off (%s)", RoleName(), !cfg.guest_state ? "guest_state=0" : "host_save=0");
        return;
    }
    if (g_role == 1)
        Log("[gstate] host: guest_state on: the guest's state is kept in this game's folder (guest-state\\<host>\\<guest>.txt; never a save); her pack's "
            "customization %s", g_backpack == 1 ? "kept too (guest_state_backpack=1)" : "not taken (guest_state_backpack=0)");
    else
        Log("[gstate] guest: guest_state on: her state is kept on the host's machine and put back when she joins again (position %s, max %.0f m; "
            "her pack's customization %s)",
            g_pos_on ? "on" : "off (guest_state_pos=0)", g_pos_max, g_backpack == 1 ? "kept (guest_state_backpack=1)" : "not kept (guest_state_backpack=0)");
}

bool On() noexcept { return g_on; }

void Tick(double now_ms) noexcept {
    PackWindowTick(now_ms);  // r15 (B4): the pack edit's / apply's recompute logged (any role: the solo probe too)
    if (!g_on || g_role != 2) return;
    if (!automation::SavesRedirected()) return;  // never against a real save
    GuestTick(now_ms);
}

void BeforeLoad(const char* why) noexcept {
    if (!g_on || g_role != 2 || !g_g.first_done) return;
    if (g_g.w != GuestState::W::live && g_g.w != GuestState::W::held) return;
    char w[96];
    std::snprintf(w, sizeof(w), "before the load (%s)", why && why[0] ? why : "a host save");
    PackSnap(w);  // r15 (B4): her pack's change right before the load gives the host's layout again
    g_g.last_body.clear();
    SendNow(g_g.last_tick, w);  // r14 fixer: the game clock (the non-null reason forces the send)
}

bool IsWire(const std::uint8_t* b, std::size_t n) noexcept { return G::IsGst(b, n); }

void OnWire(unsigned slot, const std::uint8_t* b, std::size_t n, double now_ms) noexcept {
    G::Msg m;
    if (!g_on || slot >= link::kMaxGuests) return;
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
        for (unsigned i = 0; i < link::Slots() && i < link::kMaxGuests; ++i) {
            Slot& s = g_slot[i];
            const bool up = i == 0 ? connected : link::GuestSlotConnected(i);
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

bool Command(const double (&v)[3], double x0, char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 3) return PackCommand(static_cast<int>(v[1]), v[2], x0, msg, cap);  // r15 (B4)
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
        unsigned writes = 0;
        for (unsigned i = 0; i < link::kMaxGuests; ++i) {
            const Slot& s = g_slot[i];
            writes += s.writes;
            if (i > 1 && (s.asks || s.puts)) Log("[gstate] host: status: guest %u: %u ask(s), %u put(s), %u write(s), %u refused", i + 1, s.asks, s.puts, s.writes, s.refused);
        }
        return std::snprintf(msg, cap, "guest_state: host, %u write(s)", writes), true;
    }
    Log("[gstate] guest: status: guest_state=%d pos=%d; key %s; %s; stored %s rev %u; world #%u %s, verdict: %s; %s; %u put(s), acked rev %u; %u retr%s", g_on ? 1 : 0,
        g_pos_on ? 1 : 0, g_g.key.empty() ? "unknown" : "known", g_g.answered ? "answered" : "not answered", g_g.have_stored ? "yes" : "no", g_g.stored.rev, g_g.serial,
        WName(g_g.w), G::WorldName(g_g.verdict), g_g.result, g_g.puts, g_g.acked, g_g.retries, g_g.retries == 1 ? "y" : "ies");
    {  // r15 (B4)
        char d[300];
        B::Describe(g_pk.want, d, sizeof(d));
        Log("[gstate] guest: pack status: guest_state_backpack=%d; world #%u %s; %s; her layout %s (%s); %u apply(s), %u change(s) taken, %u fail(s), %u "
            "piece(s) moved by the recompute", g_backpack, g_pk.serial, PackPhase(), g_pk.result, g_pk.want_valid ? d : "none",
            g_pk.from_snap ? "from this game" : g_pk.want_valid ? "stored" : "-", g_pk.applies, g_pk.snaps, g_pk.fails, g_pk.moved);
    }
    return std::snprintf(msg, cap, "guest_state: %s; %s", WName(g_g.w), g_g.result), true;
}

// r15 (B4)
bool PackOnHere() noexcept { return g_on && g_backpack == 1; }

bool PackBusy(std::uint32_t serial) noexcept {
    if (!PackOn() || !automation::SavesRedirected() || (g_pchecked && !(g_pfeat & kPApply))) return false;
    if (!g_pk.seen || g_pk.serial != serial) return coop::Active();  // this world's apply has not started yet
    if (g_pk.ph == PackRun::P::verify) return true;
    if (g_pk.ph != PackRun::P::wait) return false;
    return g_pk.want_valid || (!g_g.answered && scene::PeerCaps3(scenerules::kCap3GuestState));
}

bool PackApplyWindow() noexcept { return g_pk.window; }
int StoredPack() noexcept {
    if (!g_on || g_role != 2 || !scene::PeerCaps3(scenerules::kCap3GuestState)) return 0;
    if (!g_g.answered) return -1;
    return g_g.have_stored && g_g.stored.pack.pieces > 0 ? 1 : 0;
}

}  // namespace st::gstate
