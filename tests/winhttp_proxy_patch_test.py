"""Checks for the runtime WinHTTP proxy and Steam Deck Proton tooling."""
import hashlib
import json
import os
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MOD_DIR = os.path.join(ROOT, "native", "mod")
TOOLS_GEN = os.path.join(ROOT, "tools", "gen_winhttp_proxy.py")
STEAMDECK_DIR = os.path.join(ROOT, "tools", "steamdeck")
PATCH_SCRIPT = os.path.join(STEAMDECK_DIR, "patch-proton-winhttp.py")
LAUNCH_SCRIPT = os.path.join(STEAMDECK_DIR, "launch-steamdeck.sh")


def _load_module(name: str, path: str):
    import importlib.util

    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    assert spec and spec.loader
    spec.loader.exec_module(mod)
    return mod


def _make_synthetic_pe32plus(strings_in_rdata: list) -> bytearray:
    """Builds a minimal PE32+ image with a .rdata export table pointing to forwarders."""
    # Single section mapped at RVA 0x1000, file offset 0x200
    sec_rva = 0x1000
    sec_raw = 0x200

    # Reserve header (0x200 bytes) + build .rdata payload
    payload = bytearray()
    # Export directory (40 bytes) at start of .rdata (RVA 0x1000)
    payload.extend(b"\x00" * 40)
    funcs_rva = sec_rva + len(payload)
    nfuncs = len(strings_in_rdata)
    payload.extend(b"\x00" * (4 * nfuncs))

    fwd_rvas = []
    for s in strings_in_rdata:
        fwd_rvas.append(sec_rva + len(payload))
        payload.extend(s + b"\x00")

    exp_sz = len(payload)
    # Name(12), Base=1(16), NumberOfFunctions(20), NumberOfNames(24), AddressOfFunctions(28), Names(32), Ordinals(36)
    struct.pack_into("<IIIIIII", payload, 12, 0, 1, nfuncs, 0, funcs_rva, 0, 0)
    for i, rva in enumerate(fwd_rvas):
        struct.pack_into("<I", payload, 40 + i * 4, rva)

    raw_size = ((len(payload) + 0x1FF) // 0x200) * 0x200
    payload.extend(b"\x00" * (raw_size - len(payload)))

    hdr = bytearray(sec_raw)
    hdr[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", hdr, 0x3C, pe_off)
    hdr[pe_off : pe_off + 4] = b"PE\x00\x00"
    opt_size = 0xF0
    # COFF: Machine=AMD64, NumberOfSections=1, SizeOfOptionalHeader=0xF0
    struct.pack_into("<HHIIIHH", hdr, pe_off + 4, 0x8664, 1, 0, 0, 0, opt_size, 0x2022)
    opt = pe_off + 24
    # Optional Header PE32+ (Magic=0x20b) + Export DataDirectory at opt+112
    struct.pack_into("<H", hdr, opt, 0x20B)
    struct.pack_into("<II", hdr, opt + 112, sec_rva, exp_sz)
    # Section header (.rdata)
    sec_hdr = opt + opt_size
    struct.pack_into("<8sIIII", hdr, sec_hdr, b".rdata\x00\x00", len(payload), sec_rva, raw_size, sec_raw)

    return hdr + payload


class WinHttpProxyAndPatchTests(unittest.TestCase):
    def test_generated_exports_match_across_inc_and_asm(self):
        exports_inc = os.path.join(MOD_DIR, "winhttp_exports.inc")
        forwards_inc = os.path.join(MOD_DIR, "winhttp_forwards.inc")
        asm_path = os.path.join(MOD_DIR, "winhttp_proxy_x64.asm")

        inc_rows = []
        with open(exports_inc, "r", encoding="utf-8") as f:
            for line in f:
                m = re.match(r"^ST_WINHTTP_EXPORT\((\d+),\s*(\d+),\s*([A-Za-z_][A-Za-z0-9_]*)\)$", line.strip())
                if m:
                    inc_rows.append((int(m.group(1)), int(m.group(2)), m.group(3)))

        fwd_rows = []
        with open(forwards_inc, "r", encoding="utf-8") as f:
            text = f.read()
            self.assertNotIn("GLOBALROOT", text)
            for line in text.splitlines():
                m = re.match(
                    r'^#pragma\s+comment\(linker,\s*"/export:([A-Za-z_][A-Za-z0-9_]*)=st_winhttp_stub_([A-Za-z_][A-Za-z0-9_]*),@(\d+)"\)$',
                    line.strip(),
                )
                if m:
                    self.assertEqual(m.group(1), m.group(2))
                    fwd_rows.append((int(m.group(3)), m.group(1)))

        with open(asm_path, "r", encoding="utf-8") as f:
            asm_text = f.read()

        asm_rows = [
            (int(m.group(1)), m.group(2))
            for m in re.finditer(r"^ST_WINHTTP_STUB\s+(\d+),\s*([A-Za-z_][A-Za-z0-9_]*)$", asm_text, re.MULTILINE)
        ]

        self.assertEqual(len(inc_rows), 92)
        self.assertEqual([r[0] for r in inc_rows], list(range(92)))
        self.assertEqual([(o, n) for _, o, n in inc_rows], fwd_rows)
        self.assertEqual([(i, n) for i, _, n in inc_rows], asm_rows)

        # Verify x64 MASM ABI alignment & unwind metadata
        for needle in (
            "st_winhttp_lazy_jump PROC FRAME",
            "sub rsp, 88h",
            ".allocstack 88h",
            ".endprolog",
            "call st_winhttp_resolve",
            "add rsp, 88h",
        ):
            self.assertIn(needle, asm_text)
        self.assertTrue(asm_text.rstrip().endswith("END"))

        # Verify winhttp_proxy.cpp keeps both runtime proxy marker and .rdata legacy updater compat
        # signature (so already-shipped v1.0-v1.5.3 launchers' auto-updater accepts new winhttp.dll).
        with open(os.path.join(MOD_DIR, "winhttp_proxy.cpp"), "r", encoding="utf-8") as f:
            proxy_cpp = f.read()
        self.assertIn('"StrandedTogether.WinHttpProxy.v1"', proxy_cpp)
        self.assertIn(r'"\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll."', proxy_cpp)

    def test_gen_winhttp_proxy_from_existing_matches_repo(self):
        gen_mod = _load_module("gen_winhttp_proxy", TOOLS_GEN)
        with tempfile.TemporaryDirectory() as tmp:
            mod_copy = os.path.join(tmp, "native", "mod")
            os.makedirs(mod_copy, exist_ok=True)
            for fname in ("winhttp_exports.inc", "winhttp_forwards.inc", "winhttp_proxy_x64.asm"):
                shutil.copyfile(os.path.join(MOD_DIR, fname), os.path.join(mod_copy, fname))

            count = gen_mod.generate(tmp, from_existing=True)
            self.assertEqual(count, 92)
            for fname in ("winhttp_exports.inc", "winhttp_forwards.inc", "winhttp_proxy_x64.asm"):
                with open(os.path.join(MOD_DIR, fname), "r", encoding="utf-8") as expected, open(
                    os.path.join(mod_copy, fname), "r", encoding="utf-8"
                ) as actual:
                    self.assertEqual(actual.read(), expected.read(), fname)

    def test_patch_proton_winhttp_legacy_and_runtime_noop(self):
        patch_mod = _load_module("patch_proton_winhttp", PATCH_SCRIPT)
        with tempfile.TemporaryDirectory() as tmp:
            st_dir = os.path.join(tmp, "stranded_together")
            os.makedirs(st_dir, exist_ok=True)

            # 1. Legacy GLOBALROOT PE32+ DLL: patches forwarders (keeps Private1) & updates package.json
            legacy = _make_synthetic_pe32plus(
                [
                    b"\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.Private1",
                    b"\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.WinHttpOpen",
                    b"\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.WinHttpCloseHandle",
                    b"stranded_together",
                ]
            )
            dll_path = os.path.join(tmp, "winhttp.dll")
            with open(dll_path, "wb") as f:
                f.write(legacy)
            pkg_path = os.path.join(st_dir, "package.json")
            orig_sha = hashlib.sha256(legacy).hexdigest().upper()
            with open(pkg_path, "w", encoding="utf-8") as f:
                json.dump(
                    {
                        "product": "stranded-together-package",
                        "v": 1,
                        "version": "1.5.3",
                        "files": [{"path": "winhttp.dll", "sha256": orig_sha, "size": len(legacy)}],
                    },
                    f,
                )

            patch_mod.patch_mod(tmp)
            with open(dll_path, "rb") as f:
                patched = f.read()
            self.assertEqual(len(patched), len(legacy))
            self.assertIn(b"\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.Private1\x00", patched)
            self.assertIn(b"C:\\windows\\system32\\winhttp.dll.WinHttpOpen\x00", patched)
            self.assertIn(b"C:\\windows\\system32\\winhttp.dll.WinHttpCloseHandle\x00", patched)

            patched_sha = hashlib.sha256(patched).hexdigest().upper()
            self.assertNotEqual(patched_sha, orig_sha)
            with open(pkg_path, "r", encoding="utf-8") as f:
                self.assertEqual(json.load(f)["files"][0]["sha256"], patched_sha)

            # Idempotent rerun
            patch_mod.patch_mod(tmp)
            with open(dll_path, "rb") as f:
                self.assertEqual(f.read(), patched)

            # 2. Runtime proxy DLL (including .rdata legacy updater compat string):
            # clean no-op without modifying DLL or package.json
            runtime = _make_synthetic_pe32plus(
                [
                    b"StrandedTogether.WinHttpProxy.v1",
                    b"\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.",
                    b"stranded_together",
                ]
            )
            rt_sha = hashlib.sha256(runtime).hexdigest().upper()
            with open(dll_path, "wb") as f:
                f.write(runtime)
            with open(pkg_path, "w", encoding="utf-8") as f:
                json.dump(
                    {
                        "product": "stranded-together-package",
                        "v": 1,
                        "version": "1.5.4",
                        "files": [{"path": "winhttp.dll", "sha256": rt_sha, "size": len(runtime)}],
                    },
                    f,
                )
            patch_mod.patch_mod(tmp)
            with open(dll_path, "rb") as f:
                self.assertEqual(f.read(), runtime)

            # 3. Already fully patched legacy DLL (even if Private1 uses NEW_PREFIX): idempotent no-op
            fully_patched = _make_synthetic_pe32plus(
                [
                    b"C:\\windows\\system32\\winhttp.dll.Private1",
                    b"C:\\windows\\system32\\winhttp.dll.WinHttpOpen",
                    b"stranded_together",
                ]
            )
            with open(dll_path, "wb") as f:
                f.write(fully_patched)
            os.unlink(pkg_path)
            patch_mod.patch_mod(tmp)
            with open(dll_path, "rb") as f:
                self.assertEqual(f.read(), fully_patched)

            # 4. BSS/unmapped RVA (VirtualSize > SizeOfRawData) must fail cleanly instead of reading past section
            bad_bss = bytearray(legacy)
            pe_off = struct.unpack_from("<I", bad_bss, 0x3C)[0]
            opt_size = struct.unpack_from("<H", bad_bss, pe_off + 20)[0]
            sec_hdr = pe_off + 24 + opt_size
            # Inflate VirtualSize, shrink SizeOfRawData below export table end
            struct.pack_into("<I", bad_bss, sec_hdr + 8, 0x2000)
            struct.pack_into("<I", bad_bss, sec_hdr + 16, 40)
            with open(dll_path, "wb") as f:
                f.write(bad_bss)
            with self.assertRaises(RuntimeError):
                patch_mod.patch_mod(tmp)

    def test_powershell_helpers_recognize_runtime_and_legacy_markers(self):
        for rel in (
            os.path.join("tools", "package.ps1"),
            os.path.join("tools", "deploy.ps1"),
            os.path.join("tools", "launcher", "Uninstall.ps1"),
        ):
            with open(os.path.join(ROOT, rel), "r", encoding="utf-8") as f:
                txt = f.read()
            self.assertIn("StrandedTogether.WinHttpProxy.v1", txt, rel)
            self.assertIn(r"\\.\GLOBALROOT\SystemRoot\System32\winhttp.dll.", txt, rel)
            self.assertIn(r"C:\windows\system32\winhttp.dll.", txt, rel)

    def test_launch_steamdeck_syntax_and_mode_a(self):
        bash = shutil.which("bash")
        if not bash or os.name == "nt":
            self.skipTest("bash validation runs on POSIX")
        res = subprocess.run([bash, "-n", LAUNCH_SCRIPT], capture_output=True, text=True)
        self.assertEqual(res.returncode, 0, res.stderr)
        st_mode = os.stat(LAUNCH_SCRIPT).st_mode
        self.assertTrue(st_mode & stat.S_IXUSR, "launch-steamdeck.sh should be executable")

        with tempfile.TemporaryDirectory() as tmp:
            open(os.path.join(tmp, "ds.exe"), "wb").close()
            open(os.path.join(tmp, "StrandedTogether.exe"), "wb").close()
            env = dict(os.environ)
            env["GAME_DIR"] = tmp
            env["WINEDLLOVERRIDES"] = "dinput8=n"

            # Mode A: disabled/missing winhttp.dll does not crash the patcher and still launches StrandedTogether.exe
            out = subprocess.check_output(
                [
                    LAUNCH_SCRIPT,
                    bash,
                    "-c",
                    'printf "%s|%s" "$WINEDLLOVERRIDES" "$1"',
                    "_",
                    os.path.join(tmp, "ds.exe"),
                ],
                env=env,
                text=True,
            )
            self.assertEqual(out, f"dinput8=n;winhttp=n,b|{os.path.join(tmp, 'StrandedTogether.exe')}")

            # Mode A vanilla: skips patcher, strips winhttp=n,b to winhttp=b, and launches ds.exe untouched
            env_vanilla = dict(env)
            env_vanilla["STRANDED_TOGETHER_VANILLA"] = "1"
            env_vanilla["WINEDLLOVERRIDES"] = "dinput8=n;winhttp=n,b;xinput1_3=n"
            out_vanilla = subprocess.check_output(
                [
                    LAUNCH_SCRIPT,
                    bash,
                    "-c",
                    'printf "%s|%s" "$WINEDLLOVERRIDES" "$1"',
                    "_",
                    os.path.join(tmp, "ds.exe"),
                ],
                env=env_vanilla,
                text=True,
            )
            self.assertEqual(out_vanilla, f"dinput8=n;xinput1_3=n;winhttp=b|{os.path.join(tmp, 'ds.exe')}")

            # Mode B with game on microSD library and Proton on internal Steam client root (version-sorted)
            fake_home = os.path.join(tmp, "home")
            steam_root = os.path.join(fake_home, ".local", "share", "Steam")
            sd_lib = os.path.join(tmp, "sdcard")
            sd_game = os.path.join(sd_lib, "steamapps", "common", "DEATH STRANDING DIRECTORS CUT")
            sd_compat = os.path.join(sd_lib, "steamapps", "compatdata", "1850570")
            os.makedirs(sd_game, exist_ok=True)
            os.makedirs(sd_compat, exist_ok=True)
            open(os.path.join(sd_game, "ds.exe"), "wb").close()
            open(os.path.join(sd_game, "StrandedTogether.exe"), "wb").close()
            for pname in ("Proton 9.0", "Proton 10.0"):
                pdir = os.path.join(steam_root, "steamapps", "common", pname)
                os.makedirs(pdir, exist_ok=True)
                pbin = os.path.join(pdir, "proton")
                with open(pbin, "w", encoding="utf-8") as f:
                    f.write(
                        f'#!/usr/bin/env bash\n'
                        f'printf "%s|%s|%s|%s|%s" "{pname}" "$STEAM_COMPAT_CLIENT_INSTALL_PATH" '
                        f'"$STEAM_COMPAT_DATA_PATH" "$WINEDLLOVERRIDES" "$*"\n'
                    )
                os.chmod(pbin, 0o755)

            env_sd = {
                "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
                "HOME": fake_home,
                "GAME_DIR": sd_game,
            }
            out_sd = subprocess.check_output([LAUNCH_SCRIPT], env=env_sd, text=True)
            self.assertEqual(
                out_sd,
                f"Proton 10.0|{steam_root}|{sd_compat}|winhttp=n,b|run ./StrandedTogether.exe",
            )


if __name__ == "__main__":
    unittest.main()
