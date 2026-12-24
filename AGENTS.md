# Working in AlphaSwitch

Minecraft Java Alpha 1.1.2 for the Nintendo Switch; C++17, no exceptions/RTTI. A port of **AlphaU**
(the Wii U port) and through it **3DAlpha** (the 3DS original). Preserve format/protocol compatibility. Commands in these docs are POSIX
`sh`, run from the repository root; adapt them if your shell differs.

**The core is the AlphaCore submodule at `AlphaCore/`** (`src/core`, `src/impl`, `tests/`; GitHub
`Grisu-FTP/AlphaCore`), shared with 3DAlpha and AlphaU. Its `README.md` is the contract with a port,
its `AGENTS.md` the core's rules. A fresh clone needs `git submodule update --init`.

**The related repositories are optional.** Nothing here needs them to build or test. The docs name
files in them as `3DAlpha/...`, `AlphaU/...` and `AlphaComputer/...`, relative to the root of that
repository: [3DAlpha](https://github.com/Grisu-FTP/3DAlpha) is public, AlphaU and AlphaComputer (the
online server) may not be. Use a local checkout if there is one (often beside this one), else GitHub;
if neither is available, say so rather than guess what the file holds.

## Read narrowly

- `docs/switch-port.md` -- what was copied, the cafe->switch module map, what is unverified. Read this
  first for any platform task.
- `docs/switch-identity.md` -- the `switch:` identity contract with AlphaComputer.
- `docs/current-work.md` -- the short, dated handoff for this repo.
- `docs/task-map.md`, `docs/code-map.md`, `docs/doc-index.md` -- navigation, inherited. Rows naming
  `src/platform/ctr/...` point at **`3DAlpha/src/platform/ctr/`**, rows naming
  `src/platform/cafe/...` at **`AlphaU/src/platform/cafe/`**; the Switch code is in
  `src/platform/switch/`. In every doc, `src/core/...`, `src/impl/...` and `tests/...` are in
  **`AlphaCore/`** (`AlphaCore/src/core/...`); `code-map.md` already prints the full paths.
- Behaviour docs (`physics-`, `tick-`, `mobs-`, `worldgen-`, `protocol-`, `audio-a1.1.2.md`,
  `world-format.md`, `online-play.md`, ...) are in **`AlphaCore/docs/`**, shared by the ports; a doc named
  without a path is in `docs/` or there. The version data is in `AlphaCore/data/` and the tools that
  read a client jar are in `AlphaCore/tools/`. Use `doc-index.md` ranges rather than whole files.
- `status.md`, `3ds-performance.md`, `todo-m3.md`, `map.md` and `working-guide.md` are 3DAlpha's
  and are not in this repo: a mention of one (in these docs or in `AlphaCore/` comments) means
  `3DAlpha/docs/`. Its measurements are **3DS measurements**; don't open `status.md` whole
  (~53k tokens), use 3DAlpha's `doc-index.md`.

## Essential constraints

- The core (`AlphaCore/`) stays platform-independent: no libnx/EGL/GL headers, no `__SWITCH__`
  conditionals except a newlib capability check like `posix_file_system.cpp`'s. **A core change
  reaches all three ports**: commit and push it in `AlphaCore/` (its own repository, its own
  commit), then commit the moved submodule pointer here; 3DAlpha and AlphaU take it by moving
  theirs. A value that differs per console is `extern` in core and defined in
  `src/platform/port/`.
- **One display.** The menus are rows, windows are centred; no menu previews on the television, no swap. The map and
  the second screen's tabs exist only on a paired Switch in Dual Screen (`bottom_screen.*`,
  `map_screen.*`), and nothing may be reachable only there.
- **AArch64 has FMA.** `-ffp-contract=off` stays; never add `-ffast-math`/`-Ofast`. Seed-exact
  worldgen depends on it; `core/diag/self_check` is the on-console proof.
- GL is main-thread only. Everything in a field of another original class that is not `GlVboAllocator::allocate/release`
  must run on the thread that owns the context.
- IDs and dimensions come from generated registries/config. Version differences use generated
  feature constants or slots, never version comparisons or preprocessor branches.
- No allocations in frame hot paths; no main-thread waits on workers; revision checks on worker
  results. Frames stay under 8 KB (`-Werror=stack-usage=8192`).
- Preserve unknown NBT. Test negative chunk coordinates for storage changes.
  **Copy real worlds before opening them:** storage open/close writes locks and level data.
- Derive Alpha behaviour from the original a1.1.2 client jar (your own copy; it is not in the
  repository) and the JVM tools, not memory or a wiki. Without a jar, rely on the behaviour docs and
  say what could not be checked. Never ship jar contents or require player-supplied game data
  (textures and sounds are the only optional player-supplied assets).
- New source files start with a useful summary comment. New core logic needs host coverage.
  Hardware performance claims need hardware numbers.
- **Two consoles, one tree.** Switch 2-only code goes behind `__SWITCH2__` (libounce defines it
  together with `__SWITCH__`) or in a file only the Switch 2 target compiles; never in
  `AlphaCore/`. Both targets must keep building (CI builds both).
- Commit messages carry no AI attribution trailers.

## Build and verify

```sh
make                 # NRO: build/a1.1.2/AlphaSwitch-a1.1.2.nro
git submodule update --init   # once per clone: fetches AlphaCore/
make host && make test   # host, ASan/UBSan; ./build-host/3dalpha_tests <substring>
make nsp             # needs hacBrewPack + keys
make TARGET=switch2  # Switch 2 (libounce): build/switch2-a1.1.2/AlphaSwitch2-a1.1.2.nro; also `nsp`
python3 tools/gen_index.py [--check]
```

Toolchain details: `docs/toolchain-setup.md`. Keep long build/test output in a temporary
file outside the repository, inspect failures and the final result.

After meaningful work, replace the relevant facts in `docs/current-work.md` (keep it short).
