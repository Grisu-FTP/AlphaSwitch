#!/usr/bin/env bash
# Packs the installable title (.nsp) from a finished build.
#
#   tools/make_nsp.sh build/a1.1.2 a1.1.2 [AlphaSwitch|AlphaSwitch2]
#
# An NSP is a PFS0 of NCAs, and NCAs are encrypted with keys that come out of
# *your* console, so this repository neither contains nor makes them. What it
# does is lay the build out the way hacBrewPack expects and run it:
#
#   exefs/    main + main.npdm       from the build's ExeFS (cmake: alphaswitch_exefs)
#   control/  control.nacp, icon     the NACP with its per-user save size set
#   logo/     NintendoLogo, StartupMovie
#   romfs/    (empty -- the game ships no assets)
#
# Needs: hacbrewpack (https://github.com/rlaphoenix/hacBrewPack (mirror of the deleted The-4n original)) on PATH and your
# prod.keys in ./.switch/ or ~/.switch/ (or KEYS=/path/to/keys). Output: <build>/nsp-out/<title id>.nsp.
#
# **Not verified on hardware.** The NRO is the tested path; this packs the same
# binary as a title, which also switches on the per-user save (docs/switch-port.md).
set -euo pipefail

build="${1:?usage: make_nsp.sh <build dir> <version>}"
version="${2:?usage: make_nsp.sh <build dir> <version>}"
# The binary's name prefix: AlphaSwitch, or AlphaSwitch2 for the Switch 2 build.
name="${3:-AlphaSwitch}"
# The ID this build's NACP and NPDM were made with: the manifest's, as
# tools/configure.py wrote it. Every version has its own.
title_id="$(sed -n 's/^set(MCVER_TITLE_ID "\(.*\)")$/\1/p' "$build/gen/version.cmake")"
if [ -z "$title_id" ]; then
    echo "make_nsp: no title ID in $build/gen/version.cmake; build this version first." >&2
    exit 2
fi
root="$(cd "$(dirname "$0")/.." && pwd)"
# The project's own .switch/ first (gitignored), then the usual home folder.
if [ -n "${KEYS:-}" ]; then keys="$KEYS"
elif [ -f "$root/.switch/prod.keys" ]; then keys="$root/.switch/prod.keys"
else keys="$HOME/.switch/prod.keys"; fi

if ! command -v hacbrewpack >/dev/null 2>&1; then
    echo "make_nsp: hacbrewpack is not on PATH." >&2
    echo "  Get it from https://github.com/rlaphoenix/hacBrewPack (mirror of the deleted The-4n original), build it, and put it on PATH." >&2
    echo "  The ExeFS and NACP it packs are already built:" >&2
    echo "    $build/.dkp-generated/alphaswitch_exefs/{main,main.npdm}" >&2
    echo "    $build/$name-$version.nacp" >&2
    exit 2
fi
if [ ! -f "$keys" ]; then
    echo "make_nsp: no keys at $keys (set KEYS=/path/to/prod.keys)." >&2
    exit 2
fi

work="$build/nsp"
rm -rf "$work"
mkdir -p "$work/exefs" "$work/control" "$work/romfs" "$work/logo"

cp "$build/.dkp-generated/alphaswitch_exefs/main" "$build/.dkp-generated/alphaswitch_exefs/main.npdm" "$work/exefs/"
cp "$build/$name-$version.nacp" "$work/control/control.nacp"
cp "$root/packaging/icon.jpg" "$work/control/icon_AmericanEnglish.dat"
# hacBrewPack's own logos are the ones a title must carry; it ships them next to
# its binary.
hacdir="$(dirname "$(command -v hacbrewpack)")"
if [ -d "$hacdir/logo" ]; then
    cp "$hacdir"/logo/* "$work/logo/"
fi
# Without NintendoLogo.png and StartupMovie.gif there is nothing to put in the
# logo section, and an empty one is worse than none: skip it (a black boot
# screen without the Nintendo logo, which is what homebrew titles show).
logo_flag=""
if [ ! -f "$work/logo/NintendoLogo.png" ] || [ ! -f "$work/logo/StartupMovie.gif" ]; then
    logo_flag="--nologo"
fi

(
    cd "$work"
    hacbrewpack --titleid "$title_id" --keyset "$keys" --nopatchnacplogo $logo_flag \
        --exefsdir exefs --controldir control --romfsdir romfs --logodir logo \
        --nspdir ../nsp-out --ncadir ../nca-tmp --tempdir ../hbp-tmp
)
echo "make_nsp: $build/nsp-out/$(echo $title_id | tr A-F a-f).nsp"
