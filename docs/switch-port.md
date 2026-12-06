# The Switch port

AlphaSwitch is AlphaU's game on a different console. `src/core`, `src/impl`, `data/`, `tests/` and
the behaviour docs came over from AlphaU **unchanged in structure**; the work is a new platform
layer, `src/platform/switch`, written against the same core interfaces `src/platform/cafe` used
(AlphaU) and `src/platform/ctr` (3DAlpha). The old layers are not copied here. Since 2026-12-06
`src/core`, `src/impl` and `tests/` are one repository shared by all three ports, the AlphaCore
submodule at `AlphaCore/`.

## Hardware, against the Wii U

| | Wii U | Switch |
|---|---|---|
| CPU | Espresso, 3× PowerPC 750 @ 1.24 GHz, **big-endian** | 4× Cortex-A57, **little-endian** (three for the game) |
| FP | paired-single + fmadd — `-ffp-contract=off` is load-bearing | AArch64 has fmadd too — the flag stays |
| GPU | Latte, GX2, shaders compiled offline by CafeGLSL | Maxwell, OpenGL ES 3 through Mesa/nouveau, shaders compiled by the driver |
| Screens | TV + GamePad | one display: 1920×1080 docked, 1280×720 handheld, touch in the hand |
| Input | VPAD / KPAD | libnx `PadState` (handheld + player 1) and the touch screen |
| Audio | AX voices | `audout` with a software mixer |
| Net | nsysnet | `bsd` + `nifm` |
| Identity | NNID / account UUID | local `AccountUid` — see [switch-identity.md](switch-identity.md) |

## Module map: `platform/cafe` → `platform/switch`

| AlphaU | AlphaSwitch | Notes |
|---|---|---|
| `main.cpp`, `app.*` | same | `appletMainLoop` for ProcUI; one display; docked/handheld resize |
| `gpu.*` (GX2 surfaces, WHB shader groups) | `gpu.*` | GL textures, a render target, programs, vertex stores; quads are two triangles from a shared index buffer |
| `renderer.*` | same | the passes and the mesh building are untouched; state calls become `gfx::depth/cull/blend`, the alpha test is a `uAlphaRef` uniform |
| `shaders/*.vert,frag` (CafeGLSL) | GLSL ES 3.00 | same maths; embedded as strings by CMake |
| `gui_draw.*`, `hud.*`, `container.*`, `creative.*` | same | GUI batches go through `gfx::draw` |
| `menu.*` | same | rows only: no swap icon, no explanation panel, no preview screens |
| `menu_preview.*` | same | kept for the inventory's picture of the player; the diorama/skins/pack screens are switched off |
| `bottom_screen.*`, `map_screen.*` | — | second-screen only; dropped |
| `capture.*` | — | Cemu scripting tool; dropped |
| `audio.*` | `audio.*` | AX voices → mixer thread + `audout` |
| `keyboard.*` | `keyboard.*` | `nn::swkbd` → libnx's modal swkbd applet |
| `network.*`, `online.*` | same | `bsd`/`nifm`; account from `user.*` |
| `atomic64.cpp` | — | AArch64 has 64-bit atomics |
| `perf.*` | `perf.*` | CPU-side stage timing; no GX2 timestamps |
| `worker.*` | `worker.*` | libnx threads via the core's seam |
| — | `user.*` | account selection, per-user save data |
| — | `input.*`, `log.*`, `clock.*` | libnx wrappers |

## The one-display arrangement

The Wii U build has three ways to use the GamePad: as a bottom screen with a map and inventory, as a
mirror of the TV ("swapped"), and as the menu's second screen. The Switch has one display, and this
build is the **mirror** arrangement: the game is always drawn, the menus are their rows, the
inventory and the Creative palette are a1.1.2's centred windows (`containerOrigin`/`creativeOrigin`),
and `-` is no longer a swap or a focus. `Todo.txt` items about the bottom screen do not apply.

## Per-player options

`user.cpp` picks the user (`accountGetPreselectedUser`, else the system's user selector) and tries
to mount their save data at `save:/` (`fsdevMountSaveData` with the process's own program id). The
NACP sets `user_account_save_data_size`, so an installed title has one per user; run from the
Homebrew Menu there is none to mount and the same files go under
`sdmc:/alpha/users/<id>/`. `settings.ini` and `identity.key` use these paths, and the
app commits the save (`fsdevCommitDevice`) when options change, every half minute, and at exit.

## Not done / not verified

* **Nothing here has run on a console or an emulator.** The build links and the host suite passes;
  the GL path, audout, swkbd, the account/save mounting and the NSP packing are written against the
  libnx headers and the AlphaU behaviour, and want a first run on hardware (or Ryujinx/yuzu forks).
* Audio decoding needs `switch-libvorbisidec` and `switch-libogg`; without them the build is silent.
* The wide-line selection box depends on the driver honouring `glLineWidth`; otherwise it is 1 px.
* Console-to-console play (`host_play`/`guest_play`) is carried over from AlphaU as it was, over
  AlphaComputer's relay; there is no Switch local-wireless transport.
* `make nsp` needs hacBrewPack and your own keys, and is the least tested step.
