# Toolchain setup

AlphaSwitch builds for the Switch, the Switch 2 and the host from one tree:

| Target | Command | What it is for |
|---|---|---|
| Switch | `make` | `build/<ver>/AlphaSwitch-<ver>.nro` — the game, for the Homebrew Menu |
| Switch title | `make nsp` | `build/<ver>/nsp-out/<title id>.nsp` — the same binary, installable |
| Switch 2 | `make TARGET=switch2` | `build/switch2-<ver>/AlphaSwitch2-<ver>.nro` — native Switch 2 build (libounce) |
| Switch 2 title | `make TARGET=switch2 nsp` | `build/switch2-<ver>/nsp-out/<title id>.nsp` — its own title ID |
| Host | `make host && make test` | core + tests under ASan/UBSan, the CLI harness |

## The Switch 2 devkit (libounce)

The Switch 2 target uses [libounce](https://github.com/ouncebrew/libounce) (libnx with Switch 2
support) instead of libnx, from the `[ounce]` pacman repository
([setup](https://github.com/ouncebrew/pacman)):

```sh
curl -fsSLO https://pkg.ouncebrew.org/ounce.gpg
sudo dkp-pacman-key --add ounce.gpg
sudo dkp-pacman-key --lsign-key DFEAE7FA965D1E6C0D41D4D75DB9FDBFA4A4DE29
# add to /opt/devkitpro/pacman/etc/pacman.conf:  [ounce]  Server = https://pkg.ouncebrew.org
sudo dkp-pacman -Sy libounce ouncevk libkaihen
```

`TARGET=switch2` uses `$DEVKITPRO/portlibs/switch2/bin/aarch64-none-elf-cmake` (libounce's
`Switch2.cmake` toolchain). It defines `NINTENDO_SWITCH2` for CMake and `__SWITCH__` **and**
`__SWITCH2__` for the compiler, so Switch code compiles unchanged and Switch 2-only code is guarded
with `__SWITCH2__` (e.g. `debug_stats.cpp`: the Tegra X1 nvgpu PMU ioctl is Switch 1 only). The
Switch 2 build is its own title: `versions/<id>.json` `switch2.titleId` / `switch2.appTitle` (ID blocks: `build-versions.md`),
and every file is named `AlphaSwitch2-<ver>.*`. **Switch 2 builds link and are not run on hardware
by CI**; CI packs no NSP for the Switch 2 (the NSP path is untested on a Switch 2, and it is not
known that the Switch 1 keys and hacBrewPack apply), so its releases carry the NRO only.

## devkitPro for the Switch

```sh
sudo dkp-pacman -S --needed switch-dev switch-mesa switch-zlib
# optional: audio decoding (without them the build is silent, never broken)
sudo dkp-pacman -S --needed switch-libvorbisidec switch-libogg
# optional: the Switch users' pictures on the Controllers screen (without it, placeholders)
sudo dkp-pacman -S --needed switch-libjpeg-turbo
```

- `switch-dev` — devkitA64, libnx, `switch-tools` (`elf2nro`, `nacptool`, `npdmtool`,
  `build_pfs0`, `nxlink`), `switch-cmake` (`$DEVKITPRO/portlibs/switch/bin/aarch64-none-elf-cmake`).
- `switch-mesa` — EGL and OpenGL ES 3 on the Switch's GPU (nouveau). The game renders through it.
- `switch-zlib` — required; chunk files and Map Chunk payloads.

The Makefile defaults `DEVKITPRO=/opt/devkitpro` (devkitPro's standard location) and
`DEVKITA64=$DEVKITPRO/devkitA64`, so nothing has to be sourced first. If devkitPro is installed
somewhere else, or to use the tools outside `make`, set them yourself:

```sh
export DEVKITPRO=/path/to/devkitpro        # fish: set -gx DEVKITPRO /path/to/devkitpro
export DEVKITA64="$DEVKITPRO/devkitA64"    # fish: set -gx DEVKITA64 $DEVKITPRO/devkitA64
```

## Shaders

GLSL ES 3.00 sources in `shaders/` are embedded in the binary as raw string literals (CMake writes
`shader_sources.hpp`) and compiled by the driver at startup. Nothing is on the SD card.

## The NRO

`make` also writes `AlphaSwitch-<ver>.nro` with the icon and a NACP whose per-user save size is set
(`tools/patch_nacp.py`). Copy it to `sdmc:/alpha/` and start it from the Homebrew Menu,
or `make run` with the menu's netloader open (Y).

## The NSP

An installable title's NCAs are encrypted with keys from a console, so the repository can't make
them. `make nsp` runs `tools/make_nsp.sh`, which lays out the ExeFS (`main` + `main.npdm`), control
data and logos and calls [hacBrewPack](https://github.com/rlaphoenix/hacBrewPack) (a mirror of the deleted The-4n original) with
`~/.switch/prod.keys`. The title ID is the manifest's `packaging.titleId`. **Not verified on
hardware**: the NRO is the tested path.

## GitHub builds

`.github/workflows/build.yml` tests and builds every manifest in `versions/` on each push, and a push
to `main` also publishes a release tagged `R<n>` — see [build-versions.md](build-versions.md#ci).

An NSP needs console keys, so CI reads them from a repository secret named `SWITCH_PROD_KEYS_B64`.
It holds only the two lines of `prod.keys` that packing uses, in base64, because the rest of that file
includes entries specific to one console. A fork does not inherit it. To set or replace it, print the
value in your own terminal and paste it into the repository's
*Settings -> Secrets and variables -> Actions*:

```sh
grep -E '^(header_key|key_area_key_application_00)[[:space:]]*=' .switch/prod.keys | base64 -w0
```

`_00` is the key for hacBrewPack's default keygeneration of 1; a different `--keygeneration N` needs
`N - 1`.

Any workflow in the repository can read the secret, so anyone with write access could too. Without it,
a run still builds and publishes every NRO and warns that it has no NSP.

The core is the `AlphaCore/` submodule (`Grisu-FTP/AlphaCore`). That repository is public, so the
test and build jobs check it out with `submodules: true` and need no secret.

## Seeing the log

`sdmc:/alpha/log.txt` is rewritten every run. With the Homebrew Menu's netloader,
`nxlink -s AlphaSwitch-a1.1.2.nro` also streams stdout to the terminal. The frame timings (`perf:`, `spike:`) are written only while the
debug overlay's Performance row is on, or in a build with the section timer running.
