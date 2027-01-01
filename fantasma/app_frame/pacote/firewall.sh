#!/usr/bin/env bash
# De PS5 maakt zelf verbinding met de Frame; de firewall van SteamOS houdt dat standaard tegen.
#   ./firewall.sh aan    opent 47360 (tcp+udp), 47361 en 47362 (tcp)      ./firewall.sh uit    zet alles terug
set -euo pipefail
P="47360/tcp 47360/udp 47361/tcp 47362/tcp"
case "${1:-}" in aan) W=--add-port;; uit) W=--remove-port;; *) echo "Gebruik: ./firewall.sh aan | uit"; exit 1;; esac
command -v firewall-cmd >/dev/null || { echo "Geen firewalld gevonden: niets te doen."; exit 0; }
A=(); for p in $P; do A+=("$W=$p"); done
sudo firewall-cmd --permanent "${A[@]}"; sudo firewall-cmd --reload
echo "Nu open:"; sudo firewall-cmd --list-ports
