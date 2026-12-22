// Stranded Together launcher core: test saves and the local two-instance test (core_sandbox.hpp).
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core_sandbox.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>

#include "core_util.hpp"
#include "sandbox.hpp"   // native/mod: the low-graphics settings text shared with the mod's side

namespace st::core {
namespace {

bool AllDigits(const std::wstring& s) {
    if (s.empty()) return false;
    for (wchar_t c : s)
        if (c < L'0' || c > L'9') return false;
    return true;
}

bool IsSlotName(const std::wstring& name) {
    const std::wstring n = UpperInvariant(name);
    for (const wchar_t* p : {L"AUTOSAVE", L"MANUALSAVE", L"QUICKSAVE"}) {
        const std::wstring prefix = p;
        if (n.size() > prefix.size() && n.compare(0, prefix.size(), prefix) == 0 && AllDigits(n.substr(prefix.size()))) return true;
    }
    return false;
}

int CountSlots(const std::wstring& dir) {
    if (!IsDir(dir)) return 0;
    int n = 0;
    for (const DirEntry& e : ListDirectory(dir))
        if (e.directory && !e.reparse && IsSlotName(e.name) && IsFile(JoinPath2(JoinPath2(dir, e.name), L"checkpoint.dat"))) ++n;
    return n;
}

std::vector<std::wstring> DigitDirs(const std::wstring& dir) {
    std::vector<std::wstring> out;
    if (!IsDir(dir)) return out;
    for (const DirEntry& e : ListDirectory(dir))
        if (e.directory && !e.reparse && AllDigits(e.name)) out.push_back(e.name);
    return out;
}

bool SandboxPlaceOk(const InstancePaths& paths, const SandboxPaths& sandbox, const std::wstring& real_root, std::string& error) {
    const std::wstring base = FullPath(JoinPath2(paths.mod, L"sandbox"));
    const std::wstring root = FullPath(sandbox.root);
    if (!PathInside(root, base) || IEquals(root, base)) {
        error = "The test-save folder must be inside stranded_together\\sandbox.";
        return false;
    }
    if (!real_root.empty()) {
        const std::wstring real = FullPath(real_root);
        if (PathInside(root, real) || PathInside(real, root)) {
            error = "The test-save folder and your save folder overlap: nothing was copied.";
            return false;
        }
    }
    return true;
}

void ManifestOf(const std::wstring& root, const std::wstring& rel, std::vector<std::string>& lines) {
    const std::wstring dir = rel.empty() ? root : JoinPath2(root, rel);
    for (const DirEntry& e : ListDirectory(dir)) {
        if (e.reparse) continue;
        const std::wstring child = rel.empty() ? e.name : rel + L"\\" + e.name;
        if (e.directory) {
            lines.push_back(Utf8(child) + "\\\t-\t-");
            ManifestOf(root, child, lines);
        } else {
            std::string hex;
            std::uint64_t size = 0;
            if (!Sha256FileHex(JoinPath2(root, child), hex, &size)) hex = "unreadable";
            lines.push_back(Utf8(child) + "\t" + std::to_string(size) + "\t" + hex);
        }
    }
}

}  // namespace

SandboxPaths GetSandboxPaths(const InstancePaths& paths, const std::string& name) {
    SandboxPaths s;
    s.root = JoinPath2(JoinPath2(paths.mod, L"sandbox"), Wide(name));
    s.saves = JoinPath2(s.root, L"saves");
    s.settings = JoinPath2(s.root, L"settings.cfg");
    s.marker = JoinPath2(s.root, L"sandbox.json");
    return s;
}

bool SandboxSeeded(const SandboxPaths& sandbox) { return IsFile(JoinPath2(sandbox.saves, kProbeName)); }

SeedCheck CheckSeedFolder(const std::wstring& folder_in) {
    SeedCheck c;
    if (folder_in.empty()) {
        c.note = "Pick a folder with a DEATH STRANDING save in it.";
        return c;
    }
    const std::wstring folder = FullPath(folder_in);
    if (!IsDir(folder)) {
        c.note = "That folder does not exist any more.";
        return c;
    }
    const std::wstring real = RealSaveRoot();
    if (!real.empty() && PathInside(folder, FullPath(real))) {
        // Allowed (it is only read), but say what it is.
        c.note = "your own save folder: ";
    }
    std::vector<std::wstring> tries;
    for (const std::wstring& base : {JoinPath2(folder, L"DeathStrandingDC"), folder}) {
        tries.push_back(base);
        for (const std::wstring& d : DigitDirs(base)) tries.push_back(JoinPath2(base, d));
    }
    for (const std::wstring& t : tries) {
        const int n = CountSlots(t);
        if (n > 0) {
            c.ok = true;
            c.slots_dir = t;
            c.slots = n;
            c.note += std::to_string(n) + (n == 1 ? " save slot" : " save slots") + " found";
            return c;
        }
    }
    c.note = "No save slots there. Pick the folder that holds DeathStrandingDC (with autosave/manualsave folders inside).";
    return c;
}

std::wstring RealSaveRoot() {
    wchar_t buf[1024] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, 1024);
    if (n == 0 || n >= 1024) return {};
    return JoinPath2(std::wstring(buf, n), L"KojimaProductions");
}

bool SeedSandbox(const InstancePaths& paths, const SandboxPaths& sandbox, const SeedCheck* seed, const std::wstring& real_root,
                 std::uint32_t account, const std::string& seed_label, std::string& error) {
    if (!SandboxPlaceOk(paths, sandbox, real_root, error)) return false;
    if (seed && !seed->ok) {
        error = seed->note.empty() ? "The test save folder has no save slots." : seed->note;
        return false;
    }
    if (seed && PathInside(FullPath(seed->slots_dir), FullPath(JoinPath2(paths.mod, L"sandbox")))) {
        // It would be emptied below before it is copied (or be another test copy).
        error = "Pick a test save outside stranded_together\\sandbox (that folder holds the test copies themselves).";
        return false;
    }
    // The probe first: a sandbox that could not be emptied completely is never taken for seeded.
    DeleteFileChecked(JoinPath2(sandbox.saves, kProbeName));
    RemoveTree(sandbox.saves);
    if (!CreateDirectories(sandbox.saves)) {
        error = "Could not create " + Utf8(sandbox.saves) + ".";
        return false;
    }
    const std::wstring real_dc = real_root.empty() ? std::wstring() : JoinPath2(real_root, L"DeathStrandingDC");
    std::vector<std::wstring> accounts;
    if (account) accounts.push_back(std::to_wstring(account));
    else accounts = DigitDirs(real_dc);
    if (accounts.empty()) {
        error = "Your Steam account is not known (start Steam and log in), so the test save has no account folder.";
        return false;
    }
    for (const std::wstring& a : accounts) {
        const std::wstring src = real_dc.empty() ? std::wstring() : JoinPath2(real_dc, a);
        const std::wstring dst = JoinPath2(JoinPath2(sandbox.saves, L"DeathStrandingDC"), a);
        if (!CreateDirectories(dst)) {
            error = "Could not create the test-save account folder.";
            return false;
        }
        // Your profile (options, key bindings, the account-bound profile.dat): never another account's,
        // which makes the game stall before its first frame (docs/hidden-testing.md "Using another save").
        if (!src.empty() && IsDir(src)) {
            for (const DirEntry& e : ListDirectory(src)) {
                if (e.reparse) continue;
                const bool slot = e.directory && IsSlotName(e.name);
                if (slot && seed) continue;               // the test save's slots instead
                if (!e.directory && IEquals(e.name, L"steam_autocloud.vdf")) continue;   // Steam's own file
                const std::wstring from = JoinPath2(src, e.name), to = JoinPath2(dst, e.name);
                const bool ok = e.directory ? CopyTree(from, to, error) : CopyFileChecked(from, to, true, error);
                if (!ok) return false;
            }
        }
        if (seed) {
            for (const DirEntry& e : ListDirectory(seed->slots_dir)) {
                if (!e.directory || e.reparse || !IsSlotName(e.name)) continue;
                if (!CopyTree(JoinPath2(seed->slots_dir, e.name), JoinPath2(dst, e.name), error)) return false;
            }
        }
        CreateDirectories(JoinPath2(JoinPath2(JoinPath2(sandbox.saves, L"DeathStranding"), a), L"transfer"));
    }
    std::string werr;
    if (!WriteAtomic(JoinPath2(sandbox.saves, kProbeName), std::string("Stranded Together test save: the mod redirects the saves here\n"), true,
                     werr)) {
        error = "Could not write the test-save probe file: " + werr;
        return false;
    }
    std::string marker = "{\"v\":1,\"seed\":\"";
    for (char ch : seed_label) marker += (ch == '"' || ch == '\\') ? '_' : ch;
    marker += "\",\"slots\":" + std::to_string(seed ? seed->slots : 0) + "}\n";
    WriteAtomic(sandbox.marker, marker, true, werr);
    return true;
}

bool ResetSandbox(const InstancePaths& paths, const SandboxPaths& sandbox, std::string& error) {
    if (!SandboxPlaceOk(paths, sandbox, RealSaveRoot(), error)) return false;
    if (!IsDir(sandbox.root)) return true;
    if (!RemoveTree(sandbox.root)) {
        error = "Some test-save files could not be deleted (is the game still running?).";
        return false;
    }
    return true;
}

bool IsSaveSlotName(const std::wstring& name) { return IsSlotName(name); }

// ---- The host-held save session ----------------------------------------------------------------
namespace {

// The first link (junction, symbolic link, mount point) anywhere below `dir`, relative to it; "" when there is none.
// Links are never followed. Deeper than `depth` levels counts as a link too (the co-op folder is three levels deep).
std::wstring FirstLinkBelow(const std::wstring& dir, const std::wstring& rel, int depth) {
    for (const DirEntry& e : ListDirectory(rel.empty() ? dir : JoinPath2(dir, rel))) {
        const std::wstring child = rel.empty() ? e.name : rel + L"\\" + e.name;
        if (e.reparse) return child;
        if (!e.directory) continue;
        if (depth <= 0) return child + L" (too deep)";
        const std::wstring below = FirstLinkBelow(dir, child, depth - 1);
        if (!below.empty()) return below;
    }
    return {};
}

}  // namespace

namespace {
// ManifestOf, but a link is a line of its own ("<rel>\tlink\t-": a new link changes the record, and the refresh then refuses it).
void ProfileManifestOf(const std::wstring& root, const std::wstring& rel, std::vector<std::string>& lines, int depth) {
    for (const DirEntry& e : ListDirectory(JoinPath2(root, rel))) {
        const std::wstring child = rel + L"\\" + e.name;
        if (e.reparse || (e.directory && depth <= 0)) {
            lines.push_back(Utf8(child) + "\tlink\t-");
        } else if (e.directory) {
            lines.push_back(Utf8(child) + "\\\t-\t-");
            ProfileManifestOf(root, child, lines, depth - 1);
        } else {
            std::string hex;
            std::uint64_t size = 0;
            if (!Sha256FileHex(JoinPath2(root, child), hex, &size)) hex = "unreadable";
            lines.push_back(Utf8(child) + "\t" + std::to_string(size) + "\t" + hex);
        }
    }
}
}  // namespace

std::string ProfileSourceRecord(const std::wstring& src, std::uint32_t account) {
    if (src.empty() || !IsDir(JoinPath2(src, L"profile")) || IsReparsePoint(JoinPath2(src, L"profile"))) return {};
    std::vector<std::string> lines;
    for (const DirEntry& e : ListDirectory(src)) {
        if (e.reparse) continue;
        if (e.directory) {
            if (!IEquals(e.name, L"profile")) continue;
            lines.push_back("profile\\\t-\t-");
            ProfileManifestOf(src, e.name, lines, 8);
        } else if (!IEquals(e.name, L"steam_autocloud.vdf")) {
            std::string hex;
            std::uint64_t size = 0;
            if (!Sha256FileHex(JoinPath2(src, e.name), hex, &size)) hex = "unreadable";
            lines.push_back(Utf8(e.name) + "\t" + std::to_string(size) + "\t" + hex);
        }
    }
    std::string out = "stranded-together profile-source v1\naccount " + std::to_string(account) + "\n";
    for (const std::string& l : lines) out += l + "\n";
    return out;
}

bool SandboxIsSessionGuest(const SandboxPaths& sandbox) {
    std::string text;
    return ReadTextShared(sandbox.marker, text, 1u << 16) && text.find("\"seed\":\"session-guest\"") != std::string::npos;
}

bool SeedSessionGuest(const InstancePaths& paths, const std::wstring& real_root, std::uint32_t account, SessionGuestReport& report,
                      std::string& error, const char* name, bool refresh_profile) {
    report = SessionGuestReport{};
    if (!name || !IsHostSaveGuestSandbox(name)) {
        error = "Not a co-op guest folder.";
        return false;
    }
    const std::string where = std::string("stranded_together\\sandbox\\") + name;
    const SandboxPaths sb = GetSandboxPaths(paths, name);
    if (!SandboxPlaceOk(paths, sb, real_root, error)) return false;
    if (!account) {
        error = "Your Steam account is not known (start Steam and log in), so the co-op folder has no account folder.";
        return false;
    }
    if (HasReparsePoint(sb.saves, paths.game)) {
        error = "The co-op save folder (" + where + ") is a link (junction or symbolic link). Make it a normal folder.";
        return false;
    }
    // Nothing below it may be a link either: the wipe below deletes slot folders and other accounts' folders, and a link
    // there (say DeathStrandingDC\<account> pointing at the real save folder) would take the real saves with it. Checked
    // before anything is deleted; links are never followed.
    if (IsDir(sb.saves)) {
        const std::wstring link = FirstLinkBelow(sb.saves, L"", 12);
        if (!link.empty()) {
            error = "A folder inside the co-op save folder (" + where + "\\saves\\" + Utf8(link) +
                    ") is a link (junction or symbolic link). Nothing was deleted. Remove the link (or make it a normal folder).";
            return false;
        }
    }
    // The probe first: a folder that could not be prepared completely is never taken for seeded.
    if (IsFile(JoinPath2(sb.saves, kProbeName)) && !DeleteFileChecked(JoinPath2(sb.saves, kProbeName))) {
        error = "The co-op save folder is in use (is the game still running?).";
        return false;
    }
    if (!CreateDirectories(sb.saves)) {
        error = "Could not create " + Utf8(sb.saves) + ".";
        return false;
    }
    const std::wstring incoming = JoinPath2(sb.saves, L"incoming");
    if (IsDir(incoming)) {
        if (!RemoveTree(incoming)) {
            error = "The last session's received save could not be deleted (is the game still running?).";
            return false;
        }
        report.wiped_incoming = true;
    }
    const std::wstring dc = JoinPath2(sb.saves, L"DeathStrandingDC");
    const std::wstring me = std::to_wstring(account);
    for (const DirEntry& e : ListDirectory(dc)) {
        if (!e.directory || e.reparse || !AllDigits(e.name) || e.name == me) continue;
        if (!RemoveTree(JoinPath2(dc, e.name))) {
            error = "An old account folder in the co-op save folder could not be deleted (is the game still running?).";
            return false;
        }
        ++report.removed_accounts;
    }
    const std::wstring dst = JoinPath2(dc, me);
    if (!CreateDirectories(dst)) {
        error = "Could not create the co-op save folder's account folder.";
        return false;
    }
    if (HasReparsePoint(dst, sb.saves)) {   // made a link since the check above: still never wiped through it
        error = "The co-op save folder's account folder is a link (junction or symbolic link). Nothing was deleted.";
        return false;
    }
    // The last session's copies of the host's save (and the guest game's own autosaves of that world).
    for (const DirEntry& e : ListDirectory(dst)) {
        if (!e.directory || !IsSlotName(e.name)) continue;
        if (e.reparse || !RemoveTree(JoinPath2(dst, e.name))) {
            error = "The last co-op session's saves could not be deleted (is the game still running?).";
            return false;
        }
        ++report.wiped_slots;
    }
    // Your own profile and settings. Round 18 (B3a): the copy follows your real files. DS DC takes its text and voice language
    // from profile\profile.dat (Steam's language is only a new profile's default), so a copy made once and never again kept the
    // guest's co-op game in the language of her first Join (the r18 tester). profile-source.txt records the real files the copy
    // was made from: no copy -> copied; a copy and no record (every guest before r18) -> refreshed once; the real files changed
    // (a solo session, a language change in the game without the mod) -> refreshed; the same -> kept (co-op-only changes stay,
    // D1-6). Only her real folder is read; only this folder is written.
    const std::wstring src = real_root.empty() ? std::wstring() : JoinPath2(JoinPath2(real_root, L"DeathStrandingDC"), me);
    const std::wstring record_path = JoinPath2(sb.root, kProfileSourceName);
    const std::string record = src.empty() ? std::string() : ProfileSourceRecord(src, account);
    const bool have_copy = IsDir(JoinPath2(dst, L"profile"));
    if (record.empty() || (have_copy && !refresh_profile)) {
        report.profile = have_copy ? "kept" : "none";   // no real profile (yet): the copy, if any, stays
    } else if (!have_copy) {
        // First use: as before, a copy that cannot be made refuses the session (the game would make a default profile).
        for (const DirEntry& e : ListDirectory(src)) {
            if (e.reparse) continue;
            const std::wstring from = JoinPath2(src, e.name), to = JoinPath2(dst, e.name);
            if (e.directory) {
                if (!IEquals(e.name, L"profile") || IsDir(to)) continue;   // slots and anything else: never
                if (!CopyTree(from, to, error)) return false;
            } else {
                if (IEquals(e.name, L"steam_autocloud.vdf")) continue;   // Steam's own file
                if (!CopyFileChecked(from, to, true, error)) return false;
            }
            ++report.copied;
        }
        report.profile = "copied";
        std::string werr;
        WriteAtomic(record_path, record, true, werr);
    } else {
        std::string stored;
        const bool have_record = ReadTextShared(record_path, stored, 1u << 20);
        if (have_record && stored == record) {
            report.profile = "kept";
        } else {
            // Staged next to saves\ (never seen by the game), then swapped in. A failure before the swap keeps the old copy; a swap
            // whose put-back also fails leaves the old profile\ in profile-old.tmp (never deleted then: the next Join finds no copy
            // and copies her real files again); a loose file failing after the swap leaves the new profile\ with the old loose files
            // ("failed ... partly refreshed": tried again at the next Join, the record is deleted).
            const std::wstring stage = JoinPath2(sb.root, L"profile-refresh.tmp"), old = JoinPath2(sb.root, L"profile-old.tmp");
            RemoveTree(stage);   // an interrupted refresh's leftovers (a link there: only the link goes)
            RemoveTree(old);
            std::string rerr;
            int n = 0;
            bool swapped = false, old_kept = false;
            bool ok = CreateDirectories(stage) && !IsReparsePoint(stage);
            if (!ok) rerr = "the staging folder could not be made";
            for (const DirEntry& e : ok ? ListDirectory(src) : std::vector<DirEntry>()) {
                if (e.reparse) continue;
                const std::wstring from = JoinPath2(src, e.name), to = JoinPath2(stage, e.name);
                if (e.directory) {
                    if (!IEquals(e.name, L"profile")) continue;
                    ok = CopyTree(from, to, rerr);
                } else {
                    if (IEquals(e.name, L"steam_autocloud.vdf")) continue;
                    ok = CopyFileChecked(from, to, false, rerr);
                }
                if (!ok) break;
                ++n;
            }
            if (ok) {
                // the swap: the old profile\ aside, the new one in (put back when that fails), then the loose files
                const std::wstring cur = JoinPath2(dst, L"profile");
                ok = CreateDirectories(old) && MovePath(cur, JoinPath2(old, L"profile"), rerr);
                if (ok && !MovePath(JoinPath2(stage, L"profile"), cur, rerr)) {
                    std::string back;
                    if (!MovePath(JoinPath2(old, L"profile"), cur, back)) {
                        old_kept = true;   // the only copy of the old profile\ is there: never deleted (review fix)
                        rerr += "; the old copy could not be put back (left in profile-old.tmp: " + back + ")";
                    }
                    ok = false;
                }
                swapped = ok;
                if (ok)
                    for (const DirEntry& e : ListDirectory(stage))
                        if (!e.directory && !e.reparse && !CopyFileChecked(JoinPath2(stage, e.name), JoinPath2(dst, e.name), true, rerr)) ok = false;
                if (swapped && !ok) rerr = "partly refreshed (the new profile\\ is in, a loose file is not): " + rerr;
            }
            RemoveTree(stage);
            if (!old_kept) RemoveTree(old);
            if (ok) {
                report.profile = have_record ? "refreshed" : "refreshed-no-record";
                report.refreshed = n;
                std::string werr;
                WriteAtomic(record_path, record, true, werr);
            } else {
                report.profile = "failed";
                report.profile_error = rerr.empty() ? "unknown" : rerr;
                DeleteFileChecked(record_path);   // tried again at the next Join
            }
        }
    }
    // Round 33: the Join guest reads <game>\settings.cfg (the graphics settings) from this folder (appdir_settings=1): your
    // own copied once when missing, so your graphics stay; the game folder's file is only read, never changed. Kept between
    // sessions (the game writes its changes into the copy). The local test writes its own low-quality file (start_local_test).
    if (std::string(name) == kCoopGuestSandbox && !IsFile(sb.settings)) {
        const std::wstring game_settings = JoinPath2(paths.game, L"settings.cfg");
        std::string cerr;
        if (IsFile(game_settings) && CopyFileChecked(game_settings, sb.settings, false, cerr)) report.settings_cfg_copied = true;
        // (not copied: the game makes its default settings there; never a reason to refuse the session)
    }
    CreateDirectories(JoinPath2(JoinPath2(JoinPath2(sb.saves, L"DeathStranding"), me), L"transfer"));
    std::string werr;
    if (!WriteAtomic(JoinPath2(sb.saves, kProbeName), std::string("Stranded Together co-op guest folder: the mod redirects the saves here\n"),
                     true, werr)) {
        error = "Could not write the co-op folder's probe file: " + werr;
        return false;
    }
    WriteAtomic(sb.marker, std::string("{\"v\":1,\"seed\":\"session-guest\",\"slots\":0}\n"), true, werr);
    return true;
}

std::wstring HostBackupsDir(const InstancePaths& paths) { return JoinPath2(paths.mod, L"backups"); }

namespace {

// yyyyMMdd-HHmmss with an optional -N (two backups in one second).
bool IsBackupStampName(const std::wstring& name) {
    if (name.size() < 15 || name.size() > 18 || name[8] != L'-') return false;
    for (std::size_t i = 0; i < 15; ++i)
        if (i != 8 && (name[i] < L'0' || name[i] > L'9')) return false;
    if (name.size() == 15) return true;
    return name[15] == L'-' && AllDigits(name.substr(16));
}

// Ours (backup.json with our product), and its sequence number ("seq": 0 for a backup.json without one).
bool IsOurBackup(const std::wstring& dir, std::uint64_t* seq = nullptr) {
    std::string text;
    if (!ReadTextShared(JoinPath2(dir, L"backup.json"), text, 1u << 16) ||
        text.find("\"product\":\"stranded-together-backup\"") == std::string::npos)
        return false;
    if (seq) {
        *seq = 0;
        const std::size_t at = text.find("\"seq\":");
        for (std::size_t i = at == std::string::npos ? text.size() : at + 6; i < text.size() && text[i] >= '0' && text[i] <= '9' && *seq < (1ull << 50); ++i)
            *seq = *seq * 10 + static_cast<std::uint64_t>(text[i] - '0');
    }
    return true;
}

struct OurBackup {
    std::wstring name;
    std::uint64_t seq = 0;
};
std::vector<OurBackup> ListOurBackups(const std::wstring& base) {
    std::vector<OurBackup> out;
    for (const DirEntry& e : ListDirectory(base)) {
        if (!e.directory || e.reparse || !IsBackupStampName(e.name)) continue;
        OurBackup b;
        b.name = e.name;
        if (IsOurBackup(JoinPath2(base, e.name), &b.seq)) out.push_back(b);
    }
    return out;
}

}  // namespace

bool BackupHostSaves(const InstancePaths& paths, const std::wstring& real_root, std::uint32_t account, const std::string& stamp, int keep,
                     HostBackupReport& report, std::string& error, const char* reason, const std::wstring& restored_from) {
    report = HostBackupReport{};
    const std::wstring base = HostBackupsDir(paths);
    const std::wstring stamp_w = Wide(stamp);
    if (stamp_w.size() != 15 || !IsBackupStampName(stamp_w)) {
        error = "The backup name must be a time stamp (yyyyMMdd-HHmmss).";
        return false;
    }
    if (!account) {
        error = "Your Steam account is not known (start Steam and log in), so your saves could not be backed up.";
        return false;
    }
    if (real_root.empty()) {
        error = "Your save folder is not known (LOCALAPPDATA is not set), so your saves could not be backed up.";
        return false;
    }
    const std::wstring real = FullPath(real_root), full_base = FullPath(base);
    if (PathInside(full_base, real) || PathInside(real, full_base)) {
        error = "The backup folder and your save folder overlap: nothing was copied.";
        return false;
    }
    const std::wstring me = std::to_wstring(account);
    const std::wstring src = JoinPath2(JoinPath2(real_root, L"DeathStrandingDC"), me);
    if (!IsDir(src)) return true;   // no saves yet (a first game): nothing to keep
    if (!CreateDirectories(base) || HasReparsePoint(base, paths.game)) {
        error = "Could not create the backup folder (stranded_together\\backups), or it is a link.";
        return false;
    }
    std::wstring name = stamp_w;
    for (int n = 2; PathExists(JoinPath2(base, name)) && n <= 99; ++n) name = stamp_w + L"-" + std::to_wstring(n);
    const std::wstring final_dir = JoinPath2(base, name);
    const std::wstring partial = final_dir + L".partial";
    if (PathExists(final_dir) || (PathExists(partial) && !RemoveTree(partial))) {
        error = "The backup folder for this time stamp is in use.";
        return false;
    }
    const std::wstring dst = JoinPath2(JoinPath2(partial, L"DeathStrandingDC"), me);
    if (!CreateDirectories(dst)) {
        error = "Could not create the backup folder.";
        return false;
    }
    const auto fail = [&](const std::string& why) {
        RemoveTree(partial);
        error = "Your saves could not be backed up: " + why;
        return false;
    };
    for (const DirEntry& e : ListDirectory(src)) {
        if (e.reparse) continue;
        const std::wstring from = JoinPath2(src, e.name), to = JoinPath2(dst, e.name);
        std::string why;
        if (e.directory) {
            if (!CopyTree(from, to, why)) return fail(why);
            if (IsSlotName(e.name)) ++report.slots;
            for (const std::string& line : SplitLines(SaveTreeManifest(to)))
                if (!line.empty() && line.find("\\\t-\t-") == std::string::npos) ++report.files;
        } else {
            if (IEquals(e.name, L"steam_autocloud.vdf")) continue;
            if (!CopyFileChecked(from, to, false, why)) return fail(why);
            ++report.files;
        }
    }
    // "seq" orders the backups (the local-time stamp in the name does not: a clock set ahead once, or a DST fall-back,
    // gives older backups later names): one more than the highest seq of our complete backups.
    std::uint64_t seq = 1;
    for (const OurBackup& b : ListOurBackups(base))
        if (b.seq >= seq) seq = b.seq + 1;
    std::string werr;
    // round 49 (M15 G133): why it was made ("co-op" / "restore") and, for "restore", the backup put back then
    const std::string why = reason && *reason ? reason : "co-op";
    const std::string from = IsBackupStampName(restored_from) ? ",\"from\":\"" + Utf8(restored_from) + "\"" : std::string();
    const std::string marker = "{\"v\":1,\"product\":\"stranded-together-backup\",\"stamp\":\"" + Utf8(name) + "\",\"seq\":" +
                               std::to_string(seq) + ",\"slots\":" + std::to_string(report.slots) + ",\"files\":" + std::to_string(report.files) +
                               ",\"reason\":\"" + why + "\"" + from + "}\n";
    if (!WriteAtomic(JoinPath2(partial, L"backup.json"), marker, true, werr)) return fail(werr);
    if (!MovePath(partial, final_dir, werr)) return fail(werr);
    report.dir = final_dir;
    // The newest `keep` complete backups stay (by seq, then name); never the one just made. Half-done ones of earlier
    // launches go too. Only our own folders.
    for (const DirEntry& e : ListDirectory(base)) {
        if (!e.directory || e.reparse) continue;
        if (e.name.size() > 8 && e.name.compare(e.name.size() - 8, 8, L".partial") == 0 && IsBackupStampName(e.name.substr(0, e.name.size() - 8)))
            RemoveTree(JoinPath2(base, e.name));
    }
    std::vector<OurBackup> complete = ListOurBackups(base);
    std::sort(complete.begin(), complete.end(), [](const OurBackup& a, const OurBackup& b) {
        return a.seq != b.seq ? a.seq < b.seq : a.name < b.name;
    });
    const std::size_t kept = keep < 1 ? 1u : static_cast<std::size_t>(keep);
    std::size_t prune = complete.size() > kept ? complete.size() - kept : 0;
    for (std::size_t i = 0; i < complete.size(); ++i) {
        if (IEquals(complete[i].name, name)) continue;   // the backup of this session is never pruned
        // nor the one being restored (round 49: the next oldest goes in its place)
        if (!restored_from.empty() && IEquals(complete[i].name, restored_from)) continue;
        if (prune > 0) {
            --prune;
            if (RemoveTree(JoinPath2(base, complete[i].name))) ++report.pruned;
        } else if (complete[i].name.compare(0, 15, name, 0, 15) > 0) {
            ++report.newer_named;   // kept, with a later time stamp than this backup's
        }
    }
    return true;
}

// ---- Round 49 (M15 G133 = M2 G23): Tools > Save backups --------------------------------------------------------
namespace {

// The value of "key":"..." in a small JSON text ("" when missing; no escapes in our own values).
std::string JsonStringField(const std::string& text, const char* key) {
    const std::string k = std::string("\"") + key + "\":\"";
    const std::size_t at = text.find(k);
    if (at == std::string::npos) return {};
    const std::size_t end = text.find('"', at + k.size());
    return end == std::string::npos ? std::string() : text.substr(at + k.size(), end - at - k.size());
}

// A link (junction, symbolic link) at `dir` or anywhere below it.
bool TreeHasLink(const std::wstring& dir) {
    if (IsReparsePoint(dir)) return true;
    for (const DirEntry& e : ListDirectory(dir)) {
        if (e.reparse) return true;
        if (e.directory && TreeHasLink(JoinPath2(dir, e.name))) return true;
    }
    return false;
}

void CountTree(const std::wstring& dir, int& files, std::uint64_t& bytes) {
    for (const DirEntry& e : ListDirectory(dir)) {
        if (e.reparse) continue;
        if (e.directory) CountTree(JoinPath2(dir, e.name), files, bytes);
        else ++files, bytes += e.size;
    }
}

// A manifest without Steam's own file at the top (steam_autocloud.vdf is kept, never restored).
std::string WithoutAutocloud(const std::string& manifest) {
    std::string out;
    for (const std::string& line : SplitLines(manifest)) {
        if (line.empty()) continue;
        const std::size_t tab = line.find('\t');
        if (IEquals(Wide(tab == std::string::npos ? line : line.substr(0, tab)), L"steam_autocloud.vdf")) continue;
        out += line + "\n";
    }
    return out;
}

}  // namespace

std::vector<HostBackupInfo> ListHostBackups(const InstancePaths& paths) {
    std::vector<HostBackupInfo> out;
    const std::wstring base = HostBackupsDir(paths);
    if (!IsDir(base) || HasReparsePoint(base, paths.game)) return out;
    for (const OurBackup& b : ListOurBackups(base)) {
        HostBackupInfo info;
        info.name = b.name;
        info.dir = JoinPath2(base, b.name);
        info.seq = b.seq;
        std::string text;
        ReadTextShared(JoinPath2(info.dir, L"backup.json"), text, 1u << 16);
        const std::string reason = JsonStringField(text, "reason");
        if (reason == "restore") info.reason = reason;
        const std::wstring from = Wide(JsonStringField(text, "from"));
        if (IsBackupStampName(from)) info.restored_from = from;
        const std::wstring dc = JoinPath2(info.dir, L"DeathStrandingDC");
        for (const std::wstring& a : DigitDirs(dc)) {
            if (a.size() > 10) continue;
            const unsigned long long v = std::wcstoull(a.c_str(), nullptr, 10);
            if (!v || v > 0xFFFFFFFFull) continue;
            info.accounts.push_back(static_cast<std::uint32_t>(v));
            info.slots += CountSlots(JoinPath2(dc, a));
            CountTree(JoinPath2(dc, a), info.files, info.bytes);
        }
        out.push_back(info);
    }
    std::sort(out.begin(), out.end(), [](const HostBackupInfo& a, const HostBackupInfo& b) {
        return a.seq != b.seq ? a.seq > b.seq : a.name > b.name;
    });
    return out;
}

std::string BackupWhen(const std::wstring& name) {
    if (!IsBackupStampName(name)) return Utf8(name);
    const std::string s = Utf8(name);
    std::string out = s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + " " + s.substr(9, 2) + ":" + s.substr(11, 2) + ":" +
                      s.substr(13, 2);
    if (s.size() > 16) out += " (" + s.substr(16) + ")";
    return out;
}

bool RestoreHostBackup(const InstancePaths& paths, const std::wstring& real_root, std::uint32_t account, const std::wstring& name,
                       const std::string& stamp, int keep, HostRestoreReport& report, std::string& error) {
    report = HostRestoreReport{};
    const std::wstring base = HostBackupsDir(paths);
    if (!IsBackupStampName(name)) {
        error = "That is not one of the launcher's save backups.";
        return false;
    }
    if (!account) {
        error = "Your Steam account is not known (start Steam and log in): a backup goes back into your account's save folder.";
        return false;
    }
    if (real_root.empty()) {
        error = "Your save folder is not known (LOCALAPPDATA is not set), so nothing was restored.";
        return false;
    }
    const std::wstring dir = JoinPath2(base, name);
    if (!IsDir(dir) || HasReparsePoint(dir, paths.game) || !IsOurBackup(dir)) {
        error = "That backup is gone or is not one of the launcher's backups (stranded_together\\backups). Nothing was restored.";
        return false;
    }
    const std::wstring real = FullPath(real_root), full_base = FullPath(base);
    if (PathInside(full_base, real) || PathInside(real, full_base)) {
        error = "The backup folder and your save folder overlap: nothing was restored.";
        return false;
    }
    const std::wstring me = std::to_wstring(account);
    const std::wstring src = JoinPath2(JoinPath2(dir, L"DeathStrandingDC"), me);
    if (!IsDir(src)) {
        error = DigitDirs(JoinPath2(dir, L"DeathStrandingDC")).empty()
                    ? "That backup holds no saves. Nothing was restored."
                    : "That backup holds the saves of another Steam account on this PC, not the one logged in now. Log in to that "
                      "account in Steam to restore it. Nothing was restored.";
        return false;
    }
    if (TreeHasLink(src)) {
        error = "That backup has a link (junction or symbolic link) in it. Nothing was restored.";
        return false;
    }
    if (ListDirectory(src).empty()) {
        error = "That backup is empty. Nothing was restored.";
        return false;
    }
    const std::wstring dc = JoinPath2(real_root, L"DeathStrandingDC");
    const std::wstring target = JoinPath2(dc, me);
    if (HasReparsePoint(IsDir(dc) ? dc : real_root, real_root) || (PathExists(target) && TreeHasLink(target))) {
        error = "Your save folder has a link (junction or symbolic link) in it. The launcher does not restore through links: nothing "
                "was restored.";
        return false;
    }
    if (PathExists(target) && !IsDir(target)) {
        error = "Your account's save folder is a file, not a folder. Nothing was restored.";
        return false;
    }
    const std::wstring staging = target + L".st-restore";
    const std::wstring aside = target + L".st-old";
    // An earlier restore stopped between its two renames (the PC went off): its old folder goes back first.
    if (!PathExists(target) && IsDir(aside) && !IsReparsePoint(aside)) {
        std::string werr;
        if (!MovePath(aside, target, werr)) {
            error = "An earlier restore was interrupted and its folder could not be put back: " + werr + ". Nothing was restored.";
            return false;
        }
    }
    if (PathExists(staging) && (IsReparsePoint(staging) || !RemoveTree(staging))) {
        error = "A half-done restore copy (" + Utf8(LeafOf(staging)) + ") could not be deleted. Nothing was restored.";
        return false;
    }
    // Your current saves first: a restore can be undone by restoring this one. The restored backup is never pruned here.
    if (IsDir(target)) {
        HostBackupReport br;
        std::string berr;
        if (!BackupHostSaves(paths, real_root, account, stamp, keep, br, berr, "restore", name)) {
            error = berr + " Nothing was restored.";
            return false;
        }
        report.undo_dir = br.dir;
    }
    if (!CreateDirectories(dc)) {
        error = "Could not create your DeathStrandingDC save folder. Nothing was restored.";
        return false;
    }
    std::string why;
    if (!CopyTree(src, staging, why)) {
        RemoveTree(staging);
        error = "The backup could not be copied into your save folder (" + why + "). Nothing was restored.";
        return false;
    }
    // Steam's own file stays exactly as it is (a backup never holds one).
    const std::wstring autocloud = JoinPath2(target, L"steam_autocloud.vdf");
    if (IsFile(autocloud)) {
        if (!CopyFileChecked(autocloud, JoinPath2(staging, L"steam_autocloud.vdf"), true, why)) {
            RemoveTree(staging);
            error = "Steam's steam_autocloud.vdf could not be kept (" + why + "). Nothing was restored.";
            return false;
        }
        report.kept_autocloud = true;
    }
    // The swap: the current folder aside, the copy in (a failed second rename puts the old folder back).
    std::wstring old;
    if (IsDir(target)) {
        old = UniquePath(aside, L"");
        if (!MovePath(target, old, why)) {
            RemoveTree(staging);
            error = "Your save folder is in use (Steam syncing, an antivirus, an Explorer window in it?): " + why +
                    ". Nothing was restored; try again in a moment.";
            return false;
        }
    }
    if (!MovePath(staging, target, why)) {
        std::string back;
        const bool put_back = old.empty() || MovePath(old, target, back);
        RemoveTree(staging);
        error = put_back ? "The restored folder could not be moved in (" + why + "). Your saves were put back as they were."
                         : "The restored folder could not be moved in (" + why + ") and your old folder could not be put back (" + back +
                               "): it is " + Utf8(LeafOf(old)) + " next to it, and the backup of it is in stranded_together\\backups.";
        return false;
    }
    report.slots = CountSlots(target);
    for (const std::string& line : SplitLines(SaveTreeManifest(src)))
        if (!line.empty() && line.find("\\\t-\t-") == std::string::npos) ++report.files;
    report.verified = WithoutAutocloud(SaveTreeManifest(target)) == WithoutAutocloud(SaveTreeManifest(src));
    if (!old.empty() && !RemoveTree(old)) report.old_left = true;
    if (!report.verified) {
        error = "The restored files do not match the backup (a file changed while it was copied?). Your saves from before the "
                "restore are in the newest backup.";
        return false;
    }
    return true;
}

std::string NonSlotManifest(const std::string& manifest) {
    std::string out;
    for (const std::string& line : SplitLines(manifest)) {
        if (line.empty()) continue;
        const std::size_t tab = line.find('\t');
        const std::string path = tab == std::string::npos ? line : line.substr(0, tab);
        bool slot = false;
        std::size_t at = 0;
        while (!slot && at < path.size()) {
            std::size_t sep = path.find('\\', at);
            if (sep == std::string::npos) sep = path.size();
            if (sep > at) slot = IsSlotName(Wide(path.substr(at, sep - at)));
            at = sep + 1;
        }
        if (!slot) out += line + "\n";
    }
    return out;
}

std::string SaveTreeManifest(const std::wstring& root) {
    if (root.empty() || !IsDir(root)) return {};
    std::vector<std::string> lines;
    ManifestOf(root, L"", lines);
    std::sort(lines.begin(), lines.end());
    std::string out;
    for (const std::string& l : lines) out += l + "\n";
    return out;
}

std::vector<std::string> ManifestChanges(const std::string& before, const std::string& after) {
    const auto parse = [](const std::string& text) {
        std::map<std::string, std::string> m;
        for (const std::string& l : SplitLines(text)) {
            const auto tab = l.find('\t');
            if (tab == std::string::npos) continue;
            m[l.substr(0, tab)] = l.substr(tab + 1);
        }
        return m;
    };
    const auto a = parse(before), b = parse(after);
    std::vector<std::string> out;
    for (const auto& [k, v] : a) {
        const auto it = b.find(k);
        if (it == b.end()) out.push_back("removed " + k);
        else if (it->second != v) out.push_back("changed " + k);
    }
    for (const auto& [k, v] : b)
        if (!a.count(k)) out.push_back("added " + k);
    return out;
}

std::string LocalTestSettingsCfg(const std::string& current, unsigned fps) {
    return st::sandbox::MergeGameSettings(current, st::sandbox::LowGraphicsSettingsCfgAt(fps));
}

}  // namespace st::core
