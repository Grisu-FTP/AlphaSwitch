# Thin wrapper over CMake so the documented commands stay short.
#
#   make                      build a1.1.2 for the Switch -> build/a1.1.2/AlphaSwitch-a1.1.2.nro
#   make TARGET=switch2       build it for the Switch 2 (libounce) -> build/switch2-a1.1.2/AlphaSwitch2-a1.1.2.nro
#   make TARGET=switch2 nsp  pack the Switch 2 title (also: run, clean, ...)
#   make VERSION=a1.2.6       build another version
#   make nsp                  pack the installable title (needs hacBrewPack and your keys)
#   make host                 build for Linux (tests + CLI harness, sanitized)
#   make test                 run the host test suite
#   make run                  send the NRO to a console running the Homebrew Menu (nxlink)
#   make index                regenerate docs/code-map.md and docs/doc-index.md
#   make clean

VERSION    ?= a1.1.2
BUILD_TYPE ?= Release
# switch (libnx, Switch 1) or switch2 (libounce, Switch 2). Same source tree;
# the Switch 2 build is its own title and its files are named AlphaSwitch2-*.
TARGET     ?= switch

HOST_DIR   := build-host

# devkitPro's own install path, defaulted so a shell that has not sourced the
# devkit environment (CI, editors) still builds.
DEVKITPRO  ?= /opt/devkitpro
DEVKITA64  ?= $(DEVKITPRO)/devkitA64
export DEVKITPRO
export DEVKITA64
ifeq ($(TARGET),switch)
BIN_NAME   := AlphaSwitch
BUILD_DIR  := build/$(VERSION)
CMAKE_NX   := $(DEVKITPRO)/portlibs/switch/bin/aarch64-none-elf-cmake
else ifeq ($(TARGET),switch2)
# The Switch 2 wrapper from the ounce devkit (libounce): CMake with libounce's
# Switch2.cmake toolchain, which defines __SWITCH2__. See docs/toolchain-setup.md.
BIN_NAME   := AlphaSwitch2
BUILD_DIR  := build/switch2-$(VERSION)
CMAKE_NX   := $(DEVKITPRO)/portlibs/switch2/bin/aarch64-none-elf-cmake
else
$(error TARGET must be switch or switch2, not '$(TARGET)')
endif
NRO        := $(BUILD_DIR)/$(BIN_NAME)-$(VERSION).nro

.PHONY: all nsp host test run index clean


all: $(BUILD_DIR)/CMakeCache.txt
	@cmake --build $(BUILD_DIR) -j

$(BUILD_DIR)/CMakeCache.txt:
	@$(CMAKE_NX) -S . -B $(BUILD_DIR) -DMCVER=$(VERSION) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE)

# The title: the NRO's code as an ExeFS, packed into NCAs by hacBrewPack with
# your own prod.keys (~/.switch/prod.keys). See docs/switch-port.md.
nsp: all
	@tools/make_nsp.sh $(BUILD_DIR) $(VERSION) $(BIN_NAME)

host: $(HOST_DIR)/CMakeCache.txt
	@cmake --build $(HOST_DIR) -j

$(HOST_DIR)/CMakeCache.txt:
	@cmake -S . -B $(HOST_DIR) -DMCVER=$(VERSION) -DCMAKE_BUILD_TYPE=Debug -DSANITIZE=ON \
		-DCMAKE_EXPORT_COMPILE_COMMANDS=ON
	@ln -sf $(HOST_DIR)/compile_commands.json compile_commands.json

test: host
	@./$(HOST_DIR)/3dalpha_tests

# The console runs the Homebrew Menu's netloader (Y on the menu); this finds it
# on the network and streams the NRO over. Stdout comes back too (`-s`).
run: all
	@nxlink -s $(NRO)

index:
	@python3 tools/gen_index.py

clean:
	@rm -rf build build-host
