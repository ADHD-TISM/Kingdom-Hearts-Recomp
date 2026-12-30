#!/bin/sh
# From your own disc image to C code: disc/ (boot files, 12 overlays), gen/ and gen_iop/. Then: sh build.sh
# usage (from anywhere): sh khrecomp/tools/setup.sh "<Kingdom Hearts USA image.iso>"
set -e
unset CDPATH
[ -f "$1" ] || { echo "usage: sh setup.sh <image.iso>" >&2; exit 2; }
ISO=$(cd -- "$(dirname "$1")" && pwd)/$(basename "$1")
cd "$(dirname "$0")/.."
mkdir -p ../disc/ov ../disc/memcard build gen gen_iop gen_vu
python -I tools/isoextract.py "$ISO" ../disc
[ -f ../disc/SLUS_203.70 ] || { echo "not Kingdom Hearts USA (SLUS-20370)" >&2; exit 1; }
${CC:-clang} -O2 -D_CRT_SECURE_NO_WARNINGS tools/khimg.c -o build/khimg.exe
rm -rf build/x; mkdir build/x
build/khimg.exe "$ISO" build/x code
for n in 000728ea 000a239a 005f1996 0066621e 00fe0c82 014e1866 01c1e3ca 01d13cbe 01ec96da 01ed52a2 01fc61ae 0fe8bc12; do
  cp "build/x/$n.bin" ../disc/ov/
done
python -I tools/recomp_iop.py ../disc/LIBSSL.IRX libssl 40000 gen_iop
sh regen.sh
