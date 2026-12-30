#!/bin/sh
# Regenerate the EE C code: main program, 12 overlays (disc/ov, cut out by tools/khimg.c), then the main program again
# with the functions that only an overlay points to.
set -e
cd "$(dirname "$0")"
touch extra_ee.txt
ELF=../disc/SLUS_203.70
main() { python -I tools/recomp_ee.py $ELF gen --code 26d0f8-26d128 --extra extra_ee.txt $(for x in gen/ovmain_*.txt; do [ -f "$x" ] && echo "--extra $x"; done) "$@"; }
main "$@"
pids=
for f in ../disc/ov/*.bin; do
  n=$(basename "$f" .bin)
  python -I tools/recomp_ee.py "$f" gen --main $ELF --overlay f20000:$n --extra extra_ov_$n.txt & pids="$pids $!"
done
for p in $pids; do wait $p; done
main "$@"
mkdir -p gen_vu
{ echo '/* generated */'; echo '#include "ee.h"'
  for f in gen/ovtab_*.c; do n=$(basename "$f" .c); echo "extern const ee_overlay ov_${n#ovtab_};"; done
  echo 'const ee_overlay *const ee_overlays[] = {'
  for f in gen/ovtab_*.c; do n=$(basename "$f" .c); echo "  &ov_${n#ovtab_},"; done
  echo '  0 };'; } > gen/overlays.c.new
cmp -s gen/overlays.c.new gen/overlays.c && rm gen/overlays.c.new || mv gen/overlays.c.new gen/overlays.c
# the VU programs: cut out of the same files, then to C
python -I tools/vuprogs.py gen_vu $ELF ../disc/ov/*.bin
python -I tools/recomp_vu.py gen_vu/vu1_rec.h gen_vu/vu1_*.bin gen_vu/vu0_*.bin
