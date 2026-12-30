# Make a test game folder for scripted runs: work/<name>/game with copies of the disc files and the memory card.
# The game enters its game folder and writes kh.ini, kh.log and memcard there: never test in ../disc.
# usage (from anywhere): sh khrecomp/tools/mkgame.sh <name>   -> prints the folder
# then, from that folder: <repo>/khrecomp/build/kh.exe --image "<path to ../Kingdom Hearts (USA)/SLUS-20370 (1.01).iso>" .
set -e
unset CDPATH
R=$(cd -- "$(dirname "$0")/../.." && pwd)
case "$1" in
  ""|.*|*/*|*\\*|*:*) echo "usage: sh mkgame.sh <name> (letters, digits, - or _)" >&2; exit 2;;
esac
G="$R/work/$1/game"
rm -rf "$R/work/$1"; mkdir -p "$G"
cp -r "$R/disc/." "$G/"
mkdir -p "$G/memcard"
echo "$G"
