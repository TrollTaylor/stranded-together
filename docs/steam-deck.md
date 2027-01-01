# SteamOS / Steam Deck (Proton) Setup

Stranded Together v1.5.3 was tested and verified on **Steam Deck (SteamOS, Proton 11.0)** for single-screen co-op (both **Steam** transport and **LAN / VPN (UDP)** with `host_save=1`, sandboxed `coop-guest` saves, D3D12 `vkd3d-proton` overlay, name tags, and `F9` debug menu).

> **Why prebuilt v1.5.3 releases stalled or crashed on Proton:**
> Prebuilt `winhttp.dll` releases up through v1.5.3 forwarded WinHTTP exports via `\\.\GLOBALROOT\SystemRoot\System32\winhttp.dll.<Func>`. Windows accepts that NT object path, whereas Wine/Proton's `ntdll` `find_forwarded_export` returns `STATUS_DLL_NOT_FOUND (0xc0000135)`, aborting `ds.exe` on `WinHttpOpen`.
>
> Current source builds replace those static forwarders with runtime lookup (`native/mod/winhttp_proxy.cpp` + `native/mod/winhttp_proxy_x64.asm` via `GetSystemDirectoryW()` + `LoadLibraryExW`), which works identically on Windows (any drive letter) and Wine/Proton. For prebuilt v1.5.3 zips, `tools/steamdeck/patch-proton-winhttp.py` patches the forwarders in-place and updates `stranded_together/package.json`.

## 1. Install on Steam Deck

1. Extract the release zip (`StrandedTogether.exe`, `winhttp.dll`, and `stranded_together\`) into the game folder next to `ds.exe` (typically `~/.local/share/Steam/steamapps/common/DEATH STRANDING DIRECTORS CUT/`).
2. Copy [`tools/steamdeck/patch-proton-winhttp.py`](../tools/steamdeck/patch-proton-winhttp.py) and [`tools/steamdeck/launch-steamdeck.sh`](../tools/steamdeck/launch-steamdeck.sh) into `<game>\stranded_together\`, and mark the launcher script executable:

```bash
chmod +x ~/.local/share/Steam/steamapps/common/"DEATH STRANDING DIRECTORS CUT"/stranded_together/launch-steamdeck.sh
```

## 2. Launch from Steam (Gaming Mode or Desktop Mode)

Set **Properties → General → Launch Options** on *DEATH STRANDING DIRECTOR'S CUT* to:

```bash
"/home/deck/.local/share/Steam/steamapps/common/DEATH STRANDING DIRECTORS CUT/stranded_together/launch-steamdeck.sh" %command%
```

What `launch-steamdeck.sh` does:
1. Runs `patch-proton-winhttp.py` idempotently (patches legacy `GLOBALROOT` forwarders to `C:\windows\system32\winhttp.dll.<Func>` and updates `package.json`, or exits immediately as a no-op on runtime-proxy builds).
2. Ensures `WINEDLLOVERRIDES` contains `winhttp=n,b` without clobbering any existing overrides.
3. Replaces `ds.exe` in Steam's `%command%` with `StrandedTogether.exe` inside Steam's own `1850570` Proton prefix and `SteamLinuxRuntime_sniper` container.

* **Temporary vanilla launch:** put `STRANDED_TOGETHER_VANILLA=1` before `launch-steamdeck.sh` in Launch Options (skips the launcher and forces Wine's builtin `winhttp.dll`):
  ```bash
  STRANDED_TOGETHER_VANILLA=1 "/home/deck/.local/share/Steam/steamapps/common/DEATH STRANDING DIRECTORS CUT/stranded_together/launch-steamdeck.sh" %command%
  ```
* **With MAKO Frame Generation:** put `mako-run` before `launch-steamdeck.sh` (`MAKO` runs at the Vulkan layer below `vkd3d-proton`, unlike DXGI/D3D12 DLL proxies):
  ```bash
  /home/deck/.local/bin/mako-run "/home/deck/.local/share/Steam/steamapps/common/DEATH STRANDING DIRECTORS CUT/stranded_together/launch-steamdeck.sh" %command%
  ```
* **Standalone Desktop Mode:** running `launch-steamdeck.sh` with no arguments launches `StrandedTogether.exe` inside the `1850570` Proton 11.0 prefix. *(Note: under KDE/KWin Desktop Mode, if `ds.exe` starts behind the launcher without window focus, click its window once so the game does not stay suspended.)*

## 3. LAN / VPN (UDP) Co-op (e.g. Tailscale or Steam Offline Mode)

1. In `StrandedTogether.exe`, open **Play → Advanced: connection and name** on **both** PCs and select **LAN / VPN (UDP)**.
2. Enter your partner's IPv4 address (for example a `100.x.y.z` Tailscale address) in **PARTNER'S IP ADDRESS** and keep port `27555` (default for both **YOUR PORT** and **PARTNER'S PORT**).
3. On Windows peers, allow UDP port `27555` for `ds.exe` in Windows Firewall if prompted.
4. Host presses **Host game** and sends the join code (`DST1-...`); Guest pastes it under **Play → Join** and presses **Join game**.
