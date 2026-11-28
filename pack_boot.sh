#!/usr/bin/env bash
# Repack a stock SM-N770F boot.img with the freshly built kernel Image and DTB.
#
# Usage: STOCK_BOOT_IMAGE=/path/to/stock/boot.img ./pack_boot.sh [output.img]
#
# The stock image hash is checked against N770FXXS9HXA3 by default; set
# STOCK_BOOT_SHA256 to the hash of your own stock boot.img to use another build.
set -euo pipefail

SRC=$(cd -- "$(dirname -- "$0")" && pwd)
STOCK=${STOCK_BOOT_IMAGE:?Set STOCK_BOOT_IMAGE to the stock boot.img path}
OUT=$(realpath -m -- "${1:-$PWD/new-boot.img}")
NEWDTB=$SRC/arch/arm64/boot/dts/exynos/exynos9810.dtb

EXPECTED=${STOCK_BOOT_SHA256:-5484f6cf98180a560fd8e83a883d30720c905daa42bd19ee7024308cd9476d96}
[[ $(sha256sum "$STOCK" | cut -d' ' -f1) == "$EXPECTED" ]] || {
    echo "Stock boot.img hash mismatch (set STOCK_BOOT_SHA256 to override)" >&2
    exit 1
}
[[ -s $NEWDTB && -s $SRC/arch/arm64/boot/Image ]] || {
    echo "Build the kernel first (Image or exynos9810.dtb missing)" >&2
    exit 1
}

WORK_DIR=$(mktemp -d)
trap 'rm -rf -- "$WORK_DIR"' EXIT
cd "$WORK_DIR"
magiskboot unpack "$STOCK"

# Preserve Samsung's single-entry DT table and update both size fields.
python3 - "$NEWDTB" <<'PY'
from pathlib import Path
import struct
import sys

original = Path('dtb').read_bytes()
header = struct.unpack_from('>8I', original)
assert header == (0xd7b7ab1e, len(original), 32, 32, 1, 32, 2048, 0), \
    'Unexpected stock DT table header'
size, offset = struct.unpack_from('>2I', original, 32)
assert offset == 64 and size + offset == len(original), 'Unexpected DT entry'
payload = Path(sys.argv[1]).read_bytes()
magic, total = struct.unpack_from('>2I', payload)
assert magic == 0xd00dfeed and total == len(payload), 'Invalid compiled DTB'
container = bytearray(original[:offset])
struct.pack_into('>I', container, 4, offset + len(payload))
struct.pack_into('>I', container, 32, len(payload))
Path('dtb').write_bytes(container + payload)
PY

cp "$SRC/arch/arm64/boot/Image" kernel
magiskboot repack "$STOCK" "$OUT"
echo "Done: $OUT"
