#!/bin/bash
# Host test of components/image_decode (JPEG and PNG to gray, scaled). The
# pictures are made with Python's PIL. Run from WSL in the repo.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
ID=$R/components/image_decode
BUILD=$(mktemp -d)
mkdir -p "$BUILD/inc"
for n in esp_heap_caps esp_log; do echo "#include \"$T/host_stubs.h\"" > "$BUILD/inc/$n.h"; done
python3 - "$BUILD" <<'EOF'
import sys
from PIL import Image
d = sys.argv[1]
Image.new("L", (1501, 2001), 255).save(d + "/white_1501x2001.jpg", quality=90)
Image.new("RGB", (1203, 1803), (255, 255, 255)).save(d + "/white_1203x1803.jpg", quality=90)
Image.new("L", (301, 199), 255).save(d + "/white_301x199.jpg", quality=90)
Image.new("L", (1501, 2001), 255).save(d + "/white_1501x2001.png")
EOF
gcc -O1 -w -I"$BUILD/inc" -I"$ID/src" -c "$ID/src/vendor_decoders.c" -o "$BUILD/vendor_decoders.o"
g++ -std=gnu++20 -O1 -Wall -I"$BUILD/inc" -I"$ID/include" -I"$ID/src" "$T/test_image.cc" "$ID/src/image_gray.cc" \
  "$BUILD/vendor_decoders.o" -o "$BUILD/test_image"
"$BUILD/test_image" "$BUILD"
rm -rf "$BUILD"
