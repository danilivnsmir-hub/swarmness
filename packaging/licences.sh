#!/usr/bin/env bash
# Collects the licence texts that go with every download: licences.sh <folder>...
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
for dest in "$@"; do
  mkdir -p "$dest/Licences"
  cp "$ROOT/LICENSE" "$dest/Licences/LICENSE.txt"
  cp "$ROOT/THIRD_PARTY_NOTICES.md" "$ROOT/Source/Assets/Fonts/LICENSE-SwarmnessSting.txt" "$ROOT/Source/Assets/Fonts/OFL-Barlow.txt" "$dest/Licences/"
done
