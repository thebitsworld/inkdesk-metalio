#!/bin/bash
# Copy the current build next to the web installer page (tools/web-installer/firmware/,
# not in git) with a manifest, then serve the folder:
#   bash tools/web-installer/pack.sh
#   python3 -m http.server -d tools/web-installer 8000    # open http://localhost:8000 in Chrome/Edge
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
B=$R/build
OUT=$T/firmware
for f in inkdesk.bin bootloader/bootloader.bin partition_table/partition-table.bin ota_data_initial.bin; do
  [ -f "$B/$f" ] || { echo "missing build/$f: run idf.py build first" >&2; exit 1; }
done
rm -rf "$OUT"
mkdir -p "$OUT"
cp "$B/inkdesk.bin" "$B/bootloader/bootloader.bin" "$B/partition_table/partition-table.bin" "$B/ota_data_initial.bin" "$OUT/"
# "2026-11-28 2b04fd8" (date and commit; "+" when built from uncommitted changes)
VERSION="$(git -C "$R" log -1 --format=%cd --date=format:%Y-%m-%d 2>/dev/null) $(git -C "$R" rev-parse --short HEAD 2>/dev/null)"
git -C "$R" diff --quiet HEAD 2>/dev/null || VERSION="$VERSION+"
cat > "$OUT/manifest.json" <<JSON
{
  "version": "$VERSION",
  "built": "$(date -u +%Y-%m-%dT%H:%MZ)",
  "files": ["inkdesk.bin", "bootloader.bin", "partition-table.bin", "ota_data_initial.bin"]
}
JSON
echo "firmware $VERSION in $OUT"
