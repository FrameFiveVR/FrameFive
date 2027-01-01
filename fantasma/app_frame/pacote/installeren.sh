#!/usr/bin/env bash
# Zet FrameFive in je eigen map (~/Applications/FrameFive). Geen root nodig; verandert niets aan SteamOS.
set -euo pipefail
B="$(cd "$(dirname "$0")" && pwd)"; D="$HOME/Applications/FrameFive"
[ "$(uname -m)" = aarch64 ] || { echo "Dit pakket is voor de Steam Frame zelf (arm64), niet voor een pc."; exit 1; }
if [ "$B" != "$D" ]; then mkdir -p "$D"; cp -f "$B"/* "$D/"; fi
chmod +x "$D/framefive" "$D"/*.sh
mkdir -p "$HOME/.local/share/applications"
printf '[Desktop Entry]\nType=Application\nName=FrameFive\nExec="%s/start.sh"\nPath=%s\nCategories=Game;\n' "$D" "$D" > "$HOME/.local/share/applications/framefive.desktop"
if "$D/framefive" --version; then echo "Klaar: $D"; else echo "Het programma start hier niet; stuur deze melding door."; exit 1; fi
echo "Volgende stap: ./firewall.sh aan    en daarna in Steam: Add a Non-Steam Game -> FrameFive"
