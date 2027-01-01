#!/usr/bin/env bash
set -euo pipefail

# Steam Deck / Linux Proton launcher wrapper for Stranded Together.
# Works either:
#   - Installed inside <game>/stranded_together/ alongside patch-proton-winhttp.py, OR
#   - Directly from <repo>/tools/steamdeck/ (with ds.exe detected from %command% or Steam library).
#
# Usage:
#   Steam Launch Options:  "/path/to/launch-steamdeck.sh" %command%
#   With MAKO framegen:    /home/deck/.local/bin/mako-run "/path/to/launch-steamdeck.sh" %command%
#   Standalone Desktop:    "/path/to/launch-steamdeck.sh"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

find_library_root() {
  local base="${1:-}"
  if [ -n "$base" ]; then
    local p2
    p2="$(cd "$base/../.." 2>/dev/null && pwd || true)"
    if [ -n "$p2" ] && [ "$(basename "$p2")" = "steamapps" ]; then
      dirname "$p2"
      return 0
    fi
  fi
  return 1
}

find_steam_client_root() {
  local base="${1:-}"
  for cand in "$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.steam/debian-installation"; do
    if [ -d "$cand/steamapps" ]; then
      echo "$cand"
      return 0
    fi
  done
  find_library_root "$base"
}

resolve_game_dir() {
  if [ -n "${GAME_DIR:-}" ] && [ -f "$GAME_DIR/ds.exe" ]; then
    echo "$GAME_DIR"
    return 0
  fi
  local parent
  parent="$(cd "$SCRIPT_DIR/.." && pwd)"
  if [ -f "$parent/ds.exe" ]; then
    echo "$parent"
    return 0
  fi
  local arg
  for arg in "$@"; do
    case "$arg" in
      */ds.exe)
        local d
        d="$(dirname "$arg")"
        if [ -f "$d/ds.exe" ]; then
          echo "$d"
          return 0
        fi
        ;;
    esac
  done
  local sroot
  sroot="$(find_steam_client_root || true)"
  if [ -n "$sroot" ] && [ -f "$sroot/steamapps/common/DEATH STRANDING DIRECTORS CUT/ds.exe" ]; then
    echo "$sroot/steamapps/common/DEATH STRANDING DIRECTORS CUT"
    return 0
  fi
  return 1
}

set_winhttp_override() {
  local mode="$1"
  local current="${WINEDLLOVERRIDES:-}"
  if [ "$mode" = "vanilla" ]; then
    local out=""
    if [ -n "$current" ]; then
      local parts=()
      IFS=';' read -r -a parts <<< "$current" || true
      local part
      for part in "${parts[@]}"; do
        [ -z "$part" ] && continue
        case "$part" in
          winhttp=*|winhttp.dll=*) continue ;;
        esac
        out="${out:+${out};}${part}"
      done
    fi
    WINEDLLOVERRIDES="${out:+${out};}winhttp=b"
  else
    if [ -n "$current" ]; then
      case ";${current};" in
        *";winhttp="*|*";winhttp.dll="* ) WINEDLLOVERRIDES="$current" ;;
        * ) WINEDLLOVERRIDES="${current};winhttp=n,b" ;;
      esac
    else
      WINEDLLOVERRIDES="winhttp=n,b"
    fi
  fi
  export WINEDLLOVERRIDES
}

GAME_DIR="$(resolve_game_dir "$@" || true)"
if [ -z "$GAME_DIR" ] || [ ! -f "$GAME_DIR/ds.exe" ]; then
  echo "[Stranded Together] ERROR: Could not locate DEATH STRANDING DIRECTOR'S CUT (ds.exe)." >&2
  exit 1
fi
cd "$GAME_DIR"

VANILLA="${STRANDED_TOGETHER_VANILLA:-0}"

if [ "$VANILLA" = "1" ]; then
  set_winhttp_override vanilla
  if [ "$#" -gt 0 ]; then
    exec "$@"
  fi
else
  PATCH_SCRIPT=""
  if [ -f "$SCRIPT_DIR/patch-proton-winhttp.py" ]; then
    PATCH_SCRIPT="$SCRIPT_DIR/patch-proton-winhttp.py"
  elif [ -f "$GAME_DIR/stranded_together/patch-proton-winhttp.py" ]; then
    PATCH_SCRIPT="$GAME_DIR/stranded_together/patch-proton-winhttp.py"
  fi

  if [ "${STRANDED_TOGETHER_SKIP_PATCH:-0}" != "1" ] && [ -n "$PATCH_SCRIPT" ] && [ -f "$GAME_DIR/winhttp.dll" ]; then
    if ! python3 "$PATCH_SCRIPT" "$GAME_DIR" >&2; then
      echo "[Stranded Together] ERROR: Failed to prepare winhttp.dll for Proton." >&2
      exit 1
    fi
  fi

  set_winhttp_override mod

  if [ ! -f "$GAME_DIR/StrandedTogether.exe" ]; then
    echo "[Stranded Together] ERROR: Could not find StrandedTogether.exe in $GAME_DIR." >&2
    exit 1
  fi

  # Mode A: Arguments provided (Steam Launch Options "%command%")
  if [ "$#" -gt 0 ]; then
    ARGS=()
    for arg in "$@"; do
      case "$arg" in
        ds.exe|*/ds.exe)
          ARGS+=("$GAME_DIR/StrandedTogether.exe")
          ;;
        *)
          ARGS+=("$arg")
          ;;
      esac
    done
    exec "${ARGS[@]}"
  fi
fi

# Mode B: No arguments (Desktop Mode / terminal / non-Steam shortcut)
find_proton() {
  local root
  for pref in "Proton 11.0" "Proton - Experimental"; do
    for root in "$@"; do
      [ -z "$root" ] && continue
      if [ -x "$root/steamapps/common/$pref/proton" ]; then
        echo "$root/steamapps/common/$pref/proton"
        return 0
      fi
    done
  done
  local candidates=()
  local dir
  for root in "$@"; do
    [ -z "$root" ] && continue
    for dir in "$root/steamapps/common"/Proton\ *; do
      if [ -x "$dir/proton" ]; then
        candidates+=("$(basename "$dir")|$dir/proton")
      fi
    done
  done
  if [ "${#candidates[@]}" -gt 0 ]; then
    local best
    best="$(printf '%s\n' "${candidates[@]}" | LC_ALL=C sort -t'|' -k1,1V | tail -n 1)"
    echo "${best#*|}"
    return 0
  fi
  return 1
}

LIB_ROOT="$(find_library_root "$GAME_DIR" || true)"
STEAM_ROOT="${STEAM_ROOT:-$(find_steam_client_root "$GAME_DIR" || true)}"
if [ -z "$STEAM_ROOT" ] || [ ! -d "$STEAM_ROOT/steamapps" ]; then
  echo "[Stranded Together] ERROR: Could not locate Steam directory." >&2
  exit 1
fi

PROTON_BIN="${PROTON_BIN:-$(find_proton "$STEAM_ROOT" "$LIB_ROOT" || true)}"
if [ -z "$PROTON_BIN" ] || [ ! -x "$PROTON_BIN" ]; then
  echo "[Stranded Together] ERROR: Could not find Proton under Steam library common folders." >&2
  exit 1
fi

if [ -z "${STEAM_COMPAT_DATA_PATH:-}" ]; then
  if [ -n "$LIB_ROOT" ] && [ -d "$LIB_ROOT/steamapps/compatdata/1850570" ]; then
    STEAM_COMPAT_DATA_PATH="$LIB_ROOT/steamapps/compatdata/1850570"
  elif [ -d "$STEAM_ROOT/steamapps/compatdata/1850570" ]; then
    STEAM_COMPAT_DATA_PATH="$STEAM_ROOT/steamapps/compatdata/1850570"
  else
    STEAM_COMPAT_DATA_PATH="${LIB_ROOT:-$STEAM_ROOT}/steamapps/compatdata/1850570"
  fi
fi

export STEAM_COMPAT_CLIENT_INSTALL_PATH="$STEAM_ROOT"
export STEAM_COMPAT_DATA_PATH
export SteamAppId="1850570"
export SteamGameId="1850570"

if [ "$VANILLA" = "1" ]; then
  exec "$PROTON_BIN" run "./ds.exe"
fi
exec "$PROTON_BIN" run "./StrandedTogether.exe"
