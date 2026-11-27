#!/bin/bash
# Host test of the StarDict reader (main/dictionary.cc): builds two small
# dictionaries (plain .dict with HTML, dictzip with typed fields and tiny
# chunks) and looks words up in each. Run from WSL in the repo.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
CT=$R/components/crossink_text
BUILD=$(mktemp -d)
mkdir -p "$BUILD/inc" "$BUILD/cache"
for n in esp_heap_caps esp_memory_utils esp_timer esp_log; do echo "#include \"$T/host_stubs.h\"" > "$BUILD/inc/$n.h"; done
python3 "$T/make_test_dict.py" "$BUILD/dicts"
cat > "$BUILD/cache_dir.cc" <<EOF
const char* BookCacheDir() { return "$BUILD/cache"; }
EOF
for kind in dz plain; do
  g++ -std=gnu++20 -O1 -Wall -I"$BUILD/inc" -I"$R/main" -I"$CT/uzlib" -I"$CT/EpdFont" -I"$CT/Utf8" \
    -DINKDESK_DICT_DIR="\"$BUILD/dicts/$kind\"" "$T/test_dict.cc" "$R/main/dictionary.cc" "$BUILD/cache_dir.cc" \
    -x c "$CT/uzlib/tinflate.c" "$CT/uzlib/uzlib_checksums.c" -o "$BUILD/test_dict_$kind"
  echo "== $kind"
  "$BUILD/test_dict_$kind"
done
rm -rf "$BUILD"
