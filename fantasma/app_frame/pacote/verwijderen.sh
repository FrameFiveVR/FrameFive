#!/usr/bin/env bash
# Haalt FrameFive weg, met de instellingen. Zet eerst de firewall terug: ./firewall.sh uit
D="$HOME/Applications/FrameFive"
rm -f "$HOME/.local/share/applications/framefive.desktop"
rm -rf "$D" "${XDG_DATA_HOME:-$HOME/.local/share}/framefive"
echo "FrameFive is verwijderd."
