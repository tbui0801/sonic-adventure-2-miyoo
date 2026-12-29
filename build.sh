#!/bin/sh
# build.sh [DISC]: from your own copy of the US Dreamcast disc of Sonic Adventure 2 to a folder ready for the Miyoo's card.
# DISC: a .gdi, .cue, .chd, .7z or .zip, or a folder with one in it; without it, whatever lies in disc/. Needs only Docker.
# JOBS=N: how much runs side by side (4). A run that was stopped goes on where it was.
set -eu
cd "$(dirname "$0")"
DECOMP=b57ac30a9abad37e342f0eaa5d2b89b5cb2d83c0   # github.com/reshaped/sonic-adventure-2
SH4ZAM=1707a39701429066c6eb5787d2dbe6670be27cb6   # github.com/gyrovorbis/sh4zam
JOBS=${JOBS:-4}
say() { printf '\n== %s\n' "$*"; }
die() { echo "build.sh: $*" >&2; exit 1; }
docker info >/dev/null 2>&1 || die "Docker is not running. Start Docker Desktop (or colima start), then try again."
mkdir -p build/log disc

say "1/7 the tools (a container; the first time takes a while)"
docker build -q -t sa2-miyoo-build . >/dev/null || die "the container could not be made"
run() { docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e JOBS="$JOBS" -v "$PWD:/w" -w /w "$@"; }

say "2/7 the disc"
if [ ! -f disc/files/.checked ]; then
    given=${1:-disc}
    [ -e "$given" ] || die "there is no $given"
    if [ -d "$given" ]; then folder=$given; name=.; else folder=$(dirname "$given"); name=$(basename "$given"); fi
    folder=$(cd "$folder" && pwd)
    run -v "$folder:/given:ro" sa2-miyoo-build python3 tools/open_disc.py "/given/$name" build/disc-work disc/files || die "no usable disc image. Usage: ./build.sh \"Sonic Adventure 2 (USA).chd\""
fi

say "3/7 the decompilation and SH4ZAM, from their own places"
fetch() { # FOLDER REPOSITORY COMMIT A_FILE_OF_IT
    [ -f "$1/$4" ] && return
    mkdir -p "$1"
    run sa2-miyoo-build sh -c 'set -e; curl -fsSL "https://github.com/$2/archive/$3.tar.gz" -o "/tmp/x.tgz"; tar xzf /tmp/x.tgz -C "$1" --strip-components 1' _ "$1" "$2" "$3" || die "could not fetch $2"
}
fetch decomp reshaped/sonic-adventure-2 $DECOMP Makefile
fetch external/sh4zam gyrovorbis/sh4zam $SH4ZAM LICENSE
if [ ! -f disc/files/.checked ]; then
    run -w /w/disc/files sa2-miyoo-build sha256sum -c --quiet ../../decomp/config/us-disc.sha256 > build/log/disc.txt 2>&1 ||
        { head -5 build/log/disc.txt; die "this is not the US release (the only one that works), or the image is damaged: see build/log/disc.txt"; }
    touch disc/files/.checked; rm -rf build/disc-work
    echo "the US release, every file as it should be"
fi

say "4/7 the game's data, out of the disc"
run sa2-miyoo-build sh tools/gen_all.sh || die "see build/log/gen-*.txt"

say "5/7 the console's assembly, as C"
[ -f build/trans/.done ] || { run sa2-miyoo-build sh tools/translate.sh && touch build/trans/.done; }

say "6/7 the game"
run sa2-miyoo-build sh -c 'make -j$JOBS all > build/log/make.txt 2>&1' || { grep -E -A4 'error|undefined|cannot' build/log/make.txt | head -40; die "see build/log/make.txt"; }

say "7/7 the folder for the card"
[ -f build/icon.png ] && [ -f build/ports.png ] || run --shm-size 64m sa2-miyoo-build sh tools/pictures.sh || echo "no pictures; the game does not need them"
sh tools/pack.sh
cat <<'E2'

Done. Copy what is in build/card onto the root of the Miyoo's card (Onion):
  App/SonicAdventure2                        the game, with your disc's files: keep it to yourself
  Roms/PORTS/...                             its entry in Ports; start it there for the Game Switcher
To update, copy it over the old one. Your saves are in App/SonicAdventure2/saves and are not touched.
E2
