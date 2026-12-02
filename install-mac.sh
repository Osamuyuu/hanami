#!/bin/bash
# Hanami for macOS: download the latest release and install it for the current user (no admin password).
#   curl -fsSL https://raw.githubusercontent.com/Osamuyuu/hanami/main/install-mac.sh | bash
# Files downloaded with curl are not quarantined by macOS, so Gatekeeper does not block the plug-ins.
set -e
URL="https://github.com/Osamuyuu/hanami/releases/latest/download/Hanami-mac.zip"
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "Downloading Hanami..."
curl -fsSL "$URL" -o "$TMP/Hanami-mac.zip"
ditto -x -k "$TMP/Hanami-mac.zip" "$TMP"

mkdir -p "$VST3_DIR" "$AU_DIR"
rm -rf "$VST3_DIR/Hanami.vst3" "$AU_DIR/Hanami.component"
cp -R "$TMP/Hanami-mac/Hanami.vst3" "$VST3_DIR/"
cp -R "$TMP/Hanami-mac/Hanami.component" "$AU_DIR/"
xattr -dr com.apple.quarantine "$VST3_DIR/Hanami.vst3" "$AU_DIR/Hanami.component" 2>/dev/null || true
killall -9 AudioComponentRegistrar 2>/dev/null || true

echo "[OK] Hanami installed:"
echo "  $VST3_DIR/Hanami.vst3"
echo "  $AU_DIR/Hanami.component"
for f in /Library/Audio/Plug-Ins/VST3/Hanami.vst3 /Library/Audio/Plug-Ins/Components/Hanami.component; do
    if [ -e "$f" ]; then
        echo "Note: an older copy is also in $f - remove it with:  sudo rm -rf \"$f\""
    fi
done
echo "Restart Studio One / Logic."
