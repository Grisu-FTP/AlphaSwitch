cmake_minimum_required(VERSION 3.13)

# AlphaSwitch: Minecraft Alpha 1.1.2 for the Nintendo Switch.
#
# Two targets from one tree, the same split 3DAlpha and AlphaU use:
#
#   host    (plain cmake)                      core + tests + the CLI harness, under sanitizers
#   Switch  (aarch64-none-elf-cmake/libnx)     core + src/platform/switch -> .nro, and the
#                                              ExeFS an .nsp is packed from
#
# The core -- `src/core`, `src/impl` and `tests` -- is the AlphaCore submodule
# at AlphaCore/, shared with 3DAlpha and AlphaU, and must stay
# platform-independent -- see AlphaCore/README.md and AlphaCore/docs/architecture.md.

# ---------------------------------------------------------------------------
# Version selection happens here, before anything is compiled.
# tools/configure.py turns versions/${MCVER}.json into build inputs.
# See docs/build-versions.md.
# ---------------------------------------------------------------------------
set(MCVER "a1.1.2" CACHE STRING "Minecraft version to build")

find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Which console. libounce's Switch2.cmake toolchain defines __SWITCH2__ and
# sets NINTENDO_SWITCH2, but only in its Platform file, which loads at
# project() -- after this point -- so the toolchain itself is recognised here
# (it sets OUNCE_PORTLIBS and is named Switch2.cmake). The libnx toolchain sets
# neither. The Switch 2 build is its own title (versions/*.json "switch2") and
# its files are named AlphaSwitch2-<version>.*.
if(NINTENDO_SWITCH2 OR DEFINED OUNCE_PORTLIBS OR CMAKE_TOOLCHAIN_FILE MATCHES "Switch2\\.cmake$")
	set(MC_TARGET "switch2")
	set(MC_BIN_NAME "AlphaSwitch2")
else()
	set(MC_TARGET "switch")
	set(MC_BIN_NAME "AlphaSwitch")
endif()

set(GEN_DIR "${CMAKE_BINARY_DIR}/gen")
execute_process(
	COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/configure.py" "${MCVER}" "${GEN_DIR}" "${MC_TARGET}"
	RESULT_VARIABLE configure_result
	OUTPUT_VARIABLE configure_output
	ERROR_VARIABLE  configure_output
)
message(STATUS "${configure_output}")
if(NOT configure_result EQUAL 0)
	message(FATAL_ERROR "configure.py failed for version '${MCVER}'")
endif()

# Re-run CMake when a manifest changes, so slot/feature edits can't go stale.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
	"${CMAKE_SOURCE_DIR}/versions/${MCVER}.json"
	"${CMAKE_SOURCE_DIR}/tools/configure.py"
)

include("${GEN_DIR}/version.cmake")

# **Every file configure.py reads, not just blocks.json** -- a stale generated
# table reads as a broken table rather than a stale build.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
	"${CMAKE_SOURCE_DIR}/${MCVER_DATA_DIR}/blocks.json"
	"${CMAKE_SOURCE_DIR}/${MCVER_DATA_DIR}/drops.json"
	"${CMAKE_SOURCE_DIR}/${MCVER_DATA_DIR}/items.json"
	"${CMAKE_SOURCE_DIR}/${MCVER_DATA_DIR}/paintings.json"
	"${CMAKE_SOURCE_DIR}/${MCVER_DATA_DIR}/placement.json"
	"${CMAKE_SOURCE_DIR}/${MCVER_DATA_DIR}/selection.json"
	"${CMAKE_SOURCE_DIR}/${MCVER_DATA_DIR}/harvest.json"
	"${CMAKE_SOURCE_DIR}/${MCVER_DATA_DIR}/recipes.json"
)

project(AlphaSwitch VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# Sources: core is version- and platform-independent; only the slot
# implementations this version selected are compiled at all.
# ---------------------------------------------------------------------------
# AlphaCore is a submodule; a clone without --recursive has an empty folder.
set(CORE_DIR "${CMAKE_SOURCE_DIR}/AlphaCore")
if(NOT EXISTS "${CORE_DIR}/src/core")
	message(FATAL_ERROR "AlphaCore/ is empty: run `git submodule update --init`.")
endif()
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS "${CORE_DIR}/src/core/*.cpp")
# src/platform/port: what core asks each port to name (the settings path, the
# game tag, the About screen's notices). Compiled into the core library on every
# build, the host's and the tests' included, because core is shared between the
# ports and these are the words that differ.
file(GLOB_RECURSE PORT_SOURCES CONFIGURE_DEPENDS "src/platform/port/*.cpp")

set(SLOT_SOURCES "")
foreach(dir IN LISTS MCVER_SLOT_DIRS)
	file(GLOB_RECURSE found CONFIGURE_DEPENDS "${CORE_DIR}/${dir}/*.cpp")
	list(APPEND SLOT_SOURCES ${found})
endforeach()

if(NINTENDO_SWITCH)
	file(GLOB_RECURSE PLATFORM_SOURCES CONFIGURE_DEPENDS "src/platform/switch/*.cpp")
else()
	# The host harness is the core's own (AlphaCore/src/host): a desktop CLI over it.
	file(GLOB_RECURSE PLATFORM_SOURCES CONFIGURE_DEPENDS "${CORE_DIR}/src/host/*.cpp")
endif()

# zlib decodes chunk files (gzip) and Map Chunk payloads (zlib). On the Switch it
# comes from the switch portlibs.
if(NINTENDO_SWITCH)
	find_package(ZLIB)
	if(NOT ZLIB_FOUND)
		message(FATAL_ERROR
			"zlib not found for the Switch target. Install it with:\n"
			"    sudo dkp-pacman -S switch-zlib")
	endif()
else()
	find_package(ZLIB REQUIRED)
endif()

# Ogg Vorbis, for the sounds and music the player supplies. The Switch links
# Tremor like the 3DS did: the A57 has an FPU, but Tremor is what the core's
# fixed-point path (core/audio/vorbis_stream) was written and tested against.
#
# **Optional on purpose.** A missing decoder is a silent build, never a failed
# one -- audio is not allowed to stand between someone and a working binary.
set(MC_HAVE_VORBIS 0)
set(MC_VORBIS_TREMOR 0)
if(NINTENDO_SWITCH)
	# A cached NOTFOUND is never retried, so a tree configured before the
	# package was installed would stay silent forever. Clear it on the way in.
	if(NOT VORBISIDEC_LIB)
		unset(VORBISIDEC_LIB CACHE)
	endif()
	if(NOT OGG_LIB)
		unset(OGG_LIB CACHE)
	endif()
	find_library(VORBISIDEC_LIB vorbisidec HINTS "$ENV{DEVKITPRO}/portlibs/switch/lib")
	find_library(OGG_LIB ogg HINTS "$ENV{DEVKITPRO}/portlibs/switch/lib")
	if(VORBISIDEC_LIB AND OGG_LIB)
		set(MC_HAVE_VORBIS 1)
		set(MC_VORBIS_TREMOR 1)
	else()
		message(WARNING
			"libvorbisidec not found -- this build will have no audio. Install it with:\n"
			"    sudo dkp-pacman -S switch-libvorbisidec switch-libogg")
	endif()
else()
	find_package(PkgConfig QUIET)
	if(PkgConfig_FOUND)
		if(NOT VORBISFILE_FOUND)
			unset(__pkg_config_checked_VORBISFILE CACHE)
		endif()
		pkg_check_modules(VORBISFILE QUIET vorbisfile)
		if(VORBISFILE_FOUND)
			set(MC_HAVE_VORBIS 1)
		endif()
	endif()
	if(NOT MC_HAVE_VORBIS)
		message(WARNING "libvorbisfile not found -- host audio and its tests will be skipped.")
	endif()
endif()

# libjpeg-turbo, for one thing: the picture of a Switch user, which the system
# hands out as a JPEG (platform/switch/profile_picture). Its own decoder service
# has a single session, and the system holds it.
#
# **Optional too**: without it the Controllers screen draws a placeholder. Only
# the console's build has any use for it.
set(MC_HAVE_JPEG 0)
if(NINTENDO_SWITCH)
	if(NOT TURBOJPEG_LIB)
		unset(TURBOJPEG_LIB CACHE)
	endif()
	find_library(TURBOJPEG_LIB turbojpeg HINTS "$ENV{DEVKITPRO}/portlibs/switch/lib")
	if(TURBOJPEG_LIB)
		set(MC_HAVE_JPEG 1)
	else()
		message(WARNING
			"libturbojpeg not found -- profile pictures will be placeholders. Install it with:\n"
			"    sudo dkp-pacman -S switch-libjpeg-turbo")
	endif()
endif()

# Core is a library so the host test binary can link it without dragging in a
# platform layer or a main(). The target keeps 3DAlpha's name on purpose: the
# shared sources and docs refer to it, and a rename would make every future
# sync from 3DAlpha noisier than it has to be.
add_library(3dalpha_core STATIC ${CORE_SOURCES} ${PORT_SOURCES} ${SLOT_SOURCES})

target_include_directories(3dalpha_core PUBLIC "${GEN_DIR}" "${CORE_DIR}/src" "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(3dalpha_core PUBLIC ZLIB::ZLIB)

# Per-section CPU timing and per-pass GPU marks (src/core/diag/section_timer.hpp).
# Off by default so a normal build carries none of it; `make profile` turns it on.
option(PROFILE "Compile in the section timer and GPU pass marks" OFF)
if(PROFILE)
	target_compile_definitions(3dalpha_core PUBLIC MC_PROFILE=1)
endif()

target_compile_definitions(3dalpha_core PUBLIC
	MC_APP_VERSION="${PROJECT_VERSION}"
	MC_HAVE_VORBIS=${MC_HAVE_VORBIS}
	MC_VORBIS_TREMOR=${MC_VORBIS_TREMOR}
	MC_HAVE_JPEG=${MC_HAVE_JPEG})
if(MC_HAVE_JPEG)
	target_include_directories(3dalpha_core PUBLIC "$ENV{DEVKITPRO}/portlibs/switch/include")
	target_link_libraries(3dalpha_core PUBLIC ${TURBOJPEG_LIB})
endif()
if(MC_HAVE_VORBIS)
	if(NINTENDO_SWITCH)
		target_include_directories(3dalpha_core PUBLIC "$ENV{DEVKITPRO}/portlibs/switch/include")
		target_link_libraries(3dalpha_core PUBLIC ${VORBISIDEC_LIB} ${OGG_LIB})
	else()
		target_include_directories(3dalpha_core PUBLIC ${VORBISFILE_INCLUDE_DIRS})
		target_link_libraries(3dalpha_core PUBLIC ${VORBISFILE_LINK_LIBRARIES})
	endif()
endif()

# The core was written under the 3DS's 32 KB main-thread stack and kept every
# frame under 8 KB. The Switch is far roomier, but keeping the same ceiling keeps
# the shared code shareable -- a frame that grows past it here would break the
# 3DS build the day it is synced back.
if(NINTENDO_SWITCH)
	set(STACK_FLAGS -Werror=stack-usage=8192)
else()
	set(STACK_FLAGS "")
endif()
set(ABI_FLAGS "")

# Seed-exact worldgen means our double arithmetic has to agree with a 2010 JVM's
# bit for bit. -ffp-contract=fast would fuse a*b+c into one FMA -- and AArch64
# **has** fused multiply-add (fmadd), so on this target the flag is not
# theoretical: without it the terrain drifts in the low bits. Keep -ffast-math
# and -Ofast out for the same reason.
set(FP_FLAGS -ffp-contract=off)

# **Switch-only speed, none of which changes a result.** `-fno-math-errno` lets
# `sqrt` and friends compile to the instruction instead of a call that sets errno
# (the value is identical either way); the A57's NEON is baseline AArch64, so
# -O3's vectoriser needs no flag. Whole-program optimisation is below.
set(SWITCH_FLAGS "")
if(NINTENDO_SWITCH)
	set(SWITCH_FLAGS -fno-math-errno)
endif()

set(COMMON_FLAGS
	-Wall -Wextra
	${STACK_FLAGS}
	${ABI_FLAGS}
	${FP_FLAGS}
	${SWITCH_FLAGS}
	-fno-exceptions -fno-rtti -fno-threadsafe-statics
	-ffunction-sections -fdata-sections
	$<$<CONFIG:Release>:-O3 -fomit-frame-pointer>
)
target_compile_options(3dalpha_core PUBLIC ${COMMON_FLAGS})

# **Link-time optimisation on the Switch.** Core is a static library of a few
# hundred small translation units -- the mesher, the tick, the block tables -- and
# the hot calls between them (`blockAt`, the light lookups) were opaque to the
# optimiser. LTO lets them inline across files. Release only, and only if the
# toolchain's archiver can carry LTO objects.
if(NINTENDO_SWITCH AND CMAKE_BUILD_TYPE STREQUAL "Release")
	include(CheckIPOSupported)
	check_ipo_supported(RESULT MC_IPO OUTPUT MC_IPO_LOG LANGUAGES CXX)
	if(MC_IPO)
		set_property(TARGET 3dalpha_core PROPERTY INTERPROCEDURAL_OPTIMIZATION ON)
	else()
		message(STATUS "LTO not available: ${MC_IPO_LOG}")
	endif()
endif()

# ---------------------------------------------------------------------------
# Host-only: the CLI harness and the unit tests.
# ---------------------------------------------------------------------------
if(NOT NINTENDO_SWITCH)
	add_executable(3dalpha ${PLATFORM_SOURCES})
	target_link_libraries(3dalpha PRIVATE 3dalpha_core)
	target_link_options(3dalpha PRIVATE -Wl,--gc-sections)

	enable_testing()

	file(GLOB TEST_SOURCES CONFIGURE_DEPENDS "${CORE_DIR}/tests/*.cpp")
	add_executable(3dalpha_tests ${TEST_SOURCES})
	target_link_libraries(3dalpha_tests PRIVATE 3dalpha_core)
	target_include_directories(3dalpha_tests PRIVATE "${CORE_DIR}/tests")

	# Sanitizers are PUBLIC on core so the code under test is instrumented, not
	# only the test files. float-cast-overflow is named separately because GCC
	# leaves it out of `undefined`, and the Far Lands are exactly that overflow.
	# Off for the big-endian (s390x/qemu) run, where they only cost time.
	option(SANITIZE "Build host tests with ASan/UBSan" ON)
	if(SANITIZE)
		set(SANITIZERS -fsanitize=address,undefined,float-cast-overflow)
		target_compile_options(3dalpha_core PUBLIC ${SANITIZERS} -g)
		target_link_options(3dalpha_core PUBLIC ${SANITIZERS})
	endif()

	add_test(NAME unit COMMAND 3dalpha_tests)
endif()

# ---------------------------------------------------------------------------
# Switch: shaders, the NRO and the ExeFS.
# ---------------------------------------------------------------------------
if(NINTENDO_SWITCH)
	# The GLSL ES sources are compiled by the driver at startup, so they are
	# embedded as raw string literals in a generated header rather than shipped
	# as files: nothing on the SD card to lose, and a build that links is a build
	# that has every shader. Re-run when a shader changes.
	file(GLOB SHADER_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/shaders/*.vert"
	     "${CMAKE_SOURCE_DIR}/shaders/*.frag")
	set(SHADER_HEADER "${GEN_DIR}/platform/switch/shader_sources.hpp")
	set(SHADER_TEXT "#pragma once\n// Generated by CMakeLists.txt from shaders/*.vert and *.frag. Do not edit.\n\nnamespace mc::nx::shaders {\n\n")
	foreach(shader IN LISTS SHADER_FILES)
		get_filename_component(file_name "${shader}" NAME)
		get_filename_component(stem "${shader}" NAME_WE)
		get_filename_component(ext "${shader}" EXT)
		string(SUBSTRING "${stem}" 0 1 first)
		string(TOUPPER "${first}" first)
		string(SUBSTRING "${stem}" 1 -1 rest)
		if(ext STREQUAL ".vert")
			set(kind "Vert")
		else()
			set(kind "Frag")
		endif()
		file(READ "${shader}" shader_source)
		string(APPEND SHADER_TEXT "inline constexpr char k${first}${rest}${kind}[] = R\"GLSL(${shader_source})GLSL\";\n\n")
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${shader}")
	endforeach()
	string(APPEND SHADER_TEXT "}  // namespace mc::nx::shaders\n")
	file(WRITE "${SHADER_HEADER}" "${SHADER_TEXT}")

	# libctru's console font, the text drawn without a pack -- data/fonts/README.md.
	dkp_add_embedded_binary_library(fonts "${CMAKE_SOURCE_DIR}/data/fonts/libctru_console_8x8.bin")

	add_executable(alphaswitch ${PLATFORM_SOURCES})
	target_link_libraries(alphaswitch PRIVATE 3dalpha_core fonts
		EGL GLESv2 glapi drm_nouveau nx m)
	target_link_options(alphaswitch PRIVATE -Wl,--gc-sections)
	set_target_properties(alphaswitch PROPERTIES OUTPUT_NAME "${MC_BIN_NAME}-${MCVER}")
	if(MC_IPO)
		set_property(TARGET alphaswitch PROPERTY INTERPROCEDURAL_OPTIMIZATION ON)
	endif()

	# The homebrew launcher build: AlphaSwitch-<ver>.nro, with the icon and the
	# NACP the Homebrew Menu shows. `user_account_save_data_size` in the NACP is
	# what lets the same binary mount a per-user save when it is installed as a
	# title -- see platform/switch/user.hpp. No `0x` on the title ID: nacptool
	# keeps only the first 16 characters, so a prefix costs the last two digits.
	set(NACP_FILE "${CMAKE_BINARY_DIR}/${MC_BIN_NAME}-${MCVER}.nacp")
	add_custom_command(
		OUTPUT "${NACP_FILE}"
		COMMAND "${NX_NACPTOOL_EXE}" --create "${MCVER_APP_TITLE}" "${MCVER_AUTHOR}"
			"${PROJECT_VERSION}" "${NACP_FILE}" --titleid=${MCVER_TITLE_ID}
		COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/patch_nacp.py" "${NACP_FILE}"
			--local-communication-id 0x${MCVER_LOCAL_COMMUNICATION_ID}
		DEPENDS "${CMAKE_SOURCE_DIR}/tools/patch_nacp.py"
			"${CMAKE_SOURCE_DIR}/versions/${MCVER}.json"
		VERBATIM)
	nx_create_nro(alphaswitch
		ICON "${CMAKE_SOURCE_DIR}/packaging/icon.jpg"
		NACP "${NACP_FILE}")

	# The title build: the ExeFS an installable .nsp is packed from. Packing the
	# NCAs needs the console's own keys, which this repository cannot hold, so
	# the last step is `tools/make_nsp.sh` (hacBrewPack) -- `make nsp` runs it.
	# The NPDM's title ID is the manifest's, so each version is its own title.
	string(TOLOWER "${MCVER_TITLE_ID}" NPDM_TITLE_ID)
	configure_file("${CMAKE_SOURCE_DIR}/packaging/switch/application.json"
		"${CMAKE_BINARY_DIR}/application.json" @ONLY)
	nx_create_exefs(alphaswitch_exefs TARGET alphaswitch
		OUTPUT "${CMAKE_BINARY_DIR}/${MC_BIN_NAME}-${MCVER}.exefs.pfs0"
		CONFIG "${CMAKE_BINARY_DIR}/application.json")
endif()
