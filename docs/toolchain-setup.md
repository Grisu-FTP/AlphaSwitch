# Toolchain setup

AlphaSwitch builds two ways from one tree:

| Target | Command | What it is for |
|---|---|---|
| Switch | `make` | `build/<ver>/AlphaSwitch-<ver>.nro` — the game, for the Homebrew Menu |
| Switch title | `make nsp` | `build/<ver>/nsp-out/<title id>.nsp` — the same binary, installable |
| Host | `make host && make test` | core + tests under ASan/UBSan, the CLI harness |

## devkitPro for the Switch

```sh
sudo dkp-pacman -S --needed switch-dev switch-mesa switch-zlib
# optional: audio decoding (without them the build is silent, never broken)
sudo dkp-pacman -S --needed switch-libvorbisidec switch-libogg
```

- `switch-dev` — devkitA64, libnx, `switch-tools` (`elf2nro`, `nacptool`, `npdmtool`,
  `build_pfs0`, `nxlink`), `switch-cmake` (`$DEVKITPRO/portlibs/switch/bin/aarch64-none-elf-cmake`).
- `switch-mesa` — EGL and OpenGL ES 3 on the Switch's GPU (nouveau). The game renders through it.
- `switch-zlib` — required; chunk files and Map Chunk payloads.

The Makefile defaults `DEVKITPRO=/opt/devkitpro` and `DEVKITA64=$DEVKITPRO/devkitA64`, so nothing
has to be sourced first. For an interactive fish shell:

```sh
set -gx DEVKITPRO /opt/devkitpro
set -gx DEVKITA64 /opt/devkitpro/devkitA64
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
`~/.switch/prod.keys`. The title ID is `0100C0A1F5A00000`. **Not verified on hardware**: the NRO is
the tested path.

## Seeing the log

`sdmc:/alpha/log.txt` is rewritten every run. With the Homebrew Menu's netloader,
`nxlink -s AlphaSwitch-a1.1.2.nro` also streams stdout to the terminal.
