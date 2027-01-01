#!/usr/bin/env python3
"""Prepare Stranded Together's winhttp.dll for SteamOS / Proton compatibility.

1. If winhttp.dll carries the native runtime proxy marker
   ("StrandedTogether.WinHttpProxy.v1"), no binary patch is needed.
2. Otherwise (prebuilt v1.5.3 releases using static PE GLOBALROOT forwarders,
   which fail in Wine/Proton ntdll with STATUS_DLL_NOT_FOUND 0xc0000135),
   rewrites 91 of 92 PE export forwarders in-place from:
     \\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.<fn>
   to:
     C:\\windows\\system32\\winhttp.dll.<fn>
   while leaving .Private1 intact so StrandedTogether.exe's LooksLikeOurDll
   heuristic continues to match, and updates stranded_together/package.json.
"""
import hashlib
import json
import os
import struct
import sys
import tempfile

RUNTIME_MARKER = b"StrandedTogether.WinHttpProxy.v1"
OLD_PREFIX = b"\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll."
NEW_PREFIX = b"C:\\windows\\system32\\winhttp.dll."


def _write_atomic(path: str, payload: bytes) -> None:
    parent = os.path.dirname(os.path.abspath(path))
    fd, tmp_path = tempfile.mkstemp(prefix=".st-tmp-", dir=parent)
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(payload)
            f.flush()
        os.replace(tmp_path, path)
    except BaseException:
        try:
            os.unlink(tmp_path)
        except OSError:
            pass
        raise


def patch_mod(game_dir: str) -> None:
    dll_path = os.path.join(game_dir, "winhttp.dll")
    pkg_path = os.path.join(game_dir, "stranded_together", "package.json")

    with open(dll_path, "rb") as f:
        data = bytearray(f.read())

    orig_size = len(data)
    old_sha = hashlib.sha256(data).hexdigest().upper()

    if orig_size < 0x40 or data[:2] != b"MZ":
        raise RuntimeError("winhttp.dll does not start with MZ")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if pe + 24 > orig_size or data[pe : pe + 4] != b"PE\x00\x00":
        raise RuntimeError("Invalid PE signature")

    if RUNTIME_MARKER in data:
        print(f"runtime proxy build already Wine/Proton-compatible (no patch needed); sha256={old_sha}")
        return

    num_sec = struct.unpack_from("<H", data, pe + 6)[0]
    opt_size = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    if opt + opt_size > orig_size or opt_size < 120:
        raise RuntimeError("Invalid PE optional header size")
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic != 0x20B:
        raise RuntimeError(f"Expected PE32+ (0x20b), got 0x{magic:x}")

    exp_rva, exp_sz = struct.unpack_from("<II", data, opt + 112)
    if exp_rva == 0 or exp_sz < 40:
        raise RuntimeError("Missing PE export directory in winhttp.dll")

    secs = []
    sec_off = opt + opt_size
    if sec_off + num_sec * 40 > orig_size:
        raise RuntimeError("PE section table exceeds file size")
    for i in range(num_sec):
        _, _, va, rsz, ra = struct.unpack_from("<8sIIII", data, sec_off + i * 40)
        secs.append((va, rsz, ra))

    def rva2off(rva: int) -> int:
        for va, rsz, ra in secs:
            if rsz > 0 and va <= rva < va + rsz:
                off = ra + (rva - va)
                if off < orig_size:
                    return off
        raise RuntimeError(f"RVA 0x{rva:x} not mapped to raw file data")

    exp_off = rva2off(exp_rva)
    if exp_off + 40 > orig_size:
        raise RuntimeError("PE export directory exceeds file size")
    _, _, _, _, _, _, nfuncs, _, funcs_rva, _, _ = struct.unpack_from("<IIIIHHIIIII", data, exp_off)
    funcs_off = rva2off(funcs_rva)
    if funcs_off + nfuncs * 4 > orig_size:
        raise RuntimeError("PE export address table exceeds file size")

    patched_fwd = 0
    already_fwd = 0
    saw_private1 = False

    for i in range(nfuncs):
        frva = struct.unpack_from("<I", data, funcs_off + i * 4)[0]
        if not (exp_rva <= frva < exp_rva + exp_sz):
            continue
        foff = rva2off(frva)
        end = data.find(b"\x00", foff)
        if end < 0:
            raise RuntimeError(f"Unterminated PE export forwarder string at offset 0x{foff:x}")
        fwd = bytes(data[foff:end])
        if fwd.startswith(NEW_PREFIX):
            already_fwd += 1
            if fwd == NEW_PREFIX + b"Private1":
                saw_private1 = True
            continue
        if not fwd.startswith(OLD_PREFIX):
            continue
        func_name = fwd[len(OLD_PREFIX) :]
        if func_name == b"Private1":
            saw_private1 = True
            continue
        replacement = NEW_PREFIX + func_name
        if len(replacement) >= len(fwd):
            raise RuntimeError(f"Forwarder replacement too long for {func_name!r}")
        padded = replacement + b"\x00" * (len(fwd) - len(replacement))
        data[foff:end] = padded
        patched_fwd += 1

    if patched_fwd + already_fwd < 1:
        raise RuntimeError("No WinHTTP PE export forwarders found in winhttp.dll")
    if not saw_private1:
        raise RuntimeError("Did not find Private1 forwarder in winhttp.dll")
    if len(data) != orig_size:
        raise RuntimeError("Unexpected file size change while patching winhttp.dll")

    new_sha = hashlib.sha256(data).hexdigest().upper()
    if new_sha != old_sha:
        _write_atomic(dll_path, bytes(data))

    if os.path.isfile(pkg_path):
        with open(pkg_path, "r", encoding="utf-8") as f:
            pkg = json.load(f)

        pkg_changed = False
        found_row = False
        for row in pkg.get("files", []):
            if isinstance(row, dict) and row.get("path", "").lower() == "winhttp.dll":
                found_row = True
                if row.get("sha256") != new_sha:
                    row["sha256"] = new_sha
                    pkg_changed = True
        if not found_row:
            raise RuntimeError("Could not find winhttp.dll row in stranded_together/package.json")

        if pkg_changed:
            pkg_bytes = (json.dumps(pkg, indent=2) + "\n").encode("utf-8")
            _write_atomic(pkg_path, pkg_bytes)

    print(
        f"forwarders: patched={patched_fwd} already={already_fwd} (Private1 kept); "
        f"sha256={new_sha} (changed={new_sha != old_sha})"
    )


if __name__ == "__main__":
    default_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    target_dir = sys.argv[1] if len(sys.argv) > 1 else default_dir
    patch_mod(target_dir)
