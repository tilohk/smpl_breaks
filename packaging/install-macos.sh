#!/bin/bash
# Installs smpl_breaks (VST3, AU, the standalone app and the factory loops) on macOS.
#
# Two ways to run it:
#   1. From an unpacked release zip: open Terminal, type "bash ", drag this file into the
#      window and press Enter. It installs the files next to it and unblocks them.
#   2. On its own: downloads the latest release with the GitHub CLI (gh). The repository is
#      private, so gh has to be signed in to an account with access (gh auth login).
#
# Everything goes into your user folders (no administrator password needed):
#   ~/Library/Audio/Plug-Ins/VST3/smpl_breaks.vst3
#   ~/Library/Audio/Plug-Ins/Components/smpl_breaks.component
#   ~/Library/Application Support/smpl_breaks/Factory   (the factory loops)
set -euo pipefail

REPO="tilohk/smpl_breaks"
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"
FACTORY_DIR="${SMPL_BREAKS_FACTORY_DIR:-$HOME/Library/Application Support/smpl_breaks/Factory}" # override only for testing

say() { printf '%s\n' "$*"; }
fail() {
    printf 'Error: %s\n' "$*" >&2
    exit 1
}

[ "$(uname -s)" = "Darwin" ] || fail "this installer is for macOS."

if pgrep -x Live > /dev/null 2>&1; then
    say "Ableton Live is running. Please quit Live first, then run the installer again."
    exit 1
fi

# --- find the files: next to this script, or download the latest release -------------------
SCRIPT_DIR=""
if [ -n "${BASH_SOURCE[0]:-}" ] && [ -f "${BASH_SOURCE[0]}" ]; then
    SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
fi

WORK=""
cleanup() {
    if [ -n "$WORK" ]; then rm -rf "$WORK"; fi
}
trap cleanup EXIT

if [ -n "$SCRIPT_DIR" ] && [ -d "$SCRIPT_DIR/smpl_breaks.vst3" ]; then
    SOURCE="$SCRIPT_DIR"
    say "Installing smpl_breaks from $SOURCE"
else
    command -v gh > /dev/null 2>&1 ||
        fail "no smpl_breaks.vst3 next to this script, and the GitHub CLI (gh) is not installed to download it."
    WORK="$(mktemp -d)"
    say "Downloading the latest smpl_breaks release..."
    gh release download --repo "$REPO" --pattern '*-macOS.zip' --dir "$WORK" ||
        fail "download failed (is gh signed in with access to $REPO?)."
    ditto -x -k "$WORK"/*-macOS.zip "$WORK" || fail "could not unpack the download."
    SOURCE="$(dirname "$(find "$WORK" -maxdepth 2 -name smpl_breaks.vst3 -type d | head -n 1)")"
    [ -d "$SOURCE/smpl_breaks.vst3" ] || fail "the download does not contain smpl_breaks.vst3."
fi

[ -d "$SOURCE/smpl_breaks.component" ] || fail "smpl_breaks.component is missing in $SOURCE."
[ -f "$SOURCE/Factory/index.json" ] || fail "the factory loops (Factory folder) are missing in $SOURCE."

# --- install ------------------------------------------------------------------------------
mkdir -p "$VST3_DIR" "$AU_DIR"
rm -rf "$VST3_DIR/smpl_breaks.vst3" "$AU_DIR/smpl_breaks.component"
cp -R "$SOURCE/smpl_breaks.vst3" "$VST3_DIR/"
cp -R "$SOURCE/smpl_breaks.component" "$AU_DIR/"
xattr -dr com.apple.quarantine "$VST3_DIR/smpl_breaks.vst3" "$AU_DIR/smpl_breaks.component" 2> /dev/null || true
say "Installed: $VST3_DIR/smpl_breaks.vst3"
say "Installed: $AU_DIR/smpl_breaks.component"

if [ -d "$SOURCE/smpl_breaks.app" ]; then
    APP_DIR="${SMPL_BREAKS_APP_DIR:-/Applications}" # override only for testing
    [ -w "$APP_DIR" ] || APP_DIR="$HOME/Applications"
    mkdir -p "$APP_DIR"
    rm -rf "$APP_DIR/smpl_breaks.app"
    cp -R "$SOURCE/smpl_breaks.app" "$APP_DIR/"
    xattr -dr com.apple.quarantine "$APP_DIR/smpl_breaks.app" 2> /dev/null || true
    say "Installed: $APP_DIR/smpl_breaks.app"
fi

# The factory loops: replaced as a whole, so a new release never leaves old loops behind.
# Your own loops, presets and settings live elsewhere and are not touched.
mkdir -p "$(dirname "$FACTORY_DIR")"
rm -rf "$FACTORY_DIR"
cp -R "$SOURCE/Factory" "$FACTORY_DIR"
xattr -dr com.apple.quarantine "$FACTORY_DIR" 2> /dev/null || true
say "Installed: $FACTORY_DIR ($(find "$FACTORY_DIR" -name '*.flac' | wc -l | tr -d ' ') loops)"

# Ask macOS to re-register the Audio Unit right away.
killall -9 AudioComponentRegistrar > /dev/null 2>&1 || true

# --- copies in the system-wide folders would be found twice (and may still be blocked) ----
SYSTEM_COPIES=()
for p in /Library/Audio/Plug-Ins/VST3/smpl_breaks.vst3 /Library/Audio/Plug-Ins/Components/smpl_breaks.component; do
    [ -e "$p" ] && SYSTEM_COPIES+=("$p")
done
if [ ${#SYSTEM_COPIES[@]} -gt 0 ]; then
    say ""
    say "Note: there is also a copy in the system-wide plug-in folder. Remove it with"
    say "(asks for your Mac password):"
    say "  sudo rm -rf ${SYSTEM_COPIES[*]}"
fi

say ""
say "Done. Start your DAW and rescan plug-ins."
say "Ableton Live: Settings > Plug-Ins, hold Option and click Rescan"
say "(Option also retries plug-ins that failed to load before)."
