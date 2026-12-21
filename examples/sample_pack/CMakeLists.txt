# WaveGraph SDK sample pack: one library per platform that is both a node pack
# for hosts without Godot (WaveGraph Studio, wgtool, other engines: the
# exported wavegraph_pack()) and a Godot GDExtension (godot_entry.c, no
# godot-cpp). Plain C; needs only wavegraph_sdk.h.
# SPDX-License-Identifier: Apache-2.0
#
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#
# The installable pack folder appears in build/wavegraph_sample_pack/ (or
# SAMPLE_PACK_OUT): wavegraph_pack.json, the .gdextension and bin/. Copy that
# folder into a Godot project's addons/ (Godot and Studio pick it up there) or
# into the user packs folder (Studio only). Check it with
#   wgtool pack validate build/wavegraph_sample_pack
cmake_minimum_required(VERSION 3.20)
project(wavegraph_sample_pack C)

# wavegraph_sdk.h: the public repo's include/wavegraph/, or the engine's src/sdk/.
find_path(WAVEGRAPH_SDK_INCLUDE wavegraph_sdk.h
	PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../../include/wavegraph" "${CMAKE_CURRENT_SOURCE_DIR}/../../src/sdk"
	NO_DEFAULT_PATH)
if(NOT WAVEGRAPH_SDK_INCLUDE)
	message(FATAL_ERROR "Set WAVEGRAPH_SDK_INCLUDE to the folder holding wavegraph_sdk.h")
endif()
option(SAMPLE_PACK_GODOT "Add the Godot GDExtension entry point (godot_entry.c) to the library" ON)
option(SAMPLE_PACK_TESTS "Also build the crash-test pack (tests only, never ship it)" OFF)
set(SAMPLE_PACK_OUT "${CMAKE_BINARY_DIR}/wavegraph_sample_pack" CACHE PATH "Where the installable pack folder goes")
set(SAMPLE_PACK_VERSION "1.0.0")

# The platform tag used in the manifest and the .gdextension.
if(WIN32)
	set(WG_PLATFORM "windows.x86_64")
	if(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64")
		set(WG_PLATFORM "windows.arm64")
	endif()
elseif(APPLE)
	set(WG_PLATFORM "macos.universal")
	set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
else()
	set(WG_PLATFORM "linux.x86_64")
	if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
		set(WG_PLATFORM "linux.arm64")
	endif()
endif()

function(wg_pack_library p_target p_out_name p_out_dir)
	set_target_properties(${p_target} PROPERTIES
		C_STANDARD 99
		C_VISIBILITY_PRESET hidden
		OUTPUT_NAME "${p_out_name}.${WG_PLATFORM}"
		RUNTIME_OUTPUT_DIRECTORY "${p_out_dir}/bin"
		LIBRARY_OUTPUT_DIRECTORY "${p_out_dir}/bin")
	foreach(config Debug Release RelWithDebInfo MinSizeRel)
		string(TOUPPER ${config} upper)
		set_target_properties(${p_target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${upper} "${p_out_dir}/bin" LIBRARY_OUTPUT_DIRECTORY_${upper} "${p_out_dir}/bin")
	endforeach()
	if(WIN32)
		set_target_properties(${p_target} PROPERTIES PREFIX "")
	else()
		set_target_properties(${p_target} PROPERTIES PREFIX "lib")
	endif()
	target_include_directories(${p_target} PRIVATE "${WAVEGRAPH_SDK_INCLUDE}")
	if(MSVC)
		# Same float rules as WaveGraph: no fused multiply-add, so every host
		# renders the same bits. Static CRT: one file, no redistributable.
		target_compile_options(${p_target} PRIVATE /fp:precise /W4 /wd4100)
		set_property(TARGET ${p_target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
	else()
		target_compile_options(${p_target} PRIVATE -ffp-contract=off -Wall -Wextra)
		target_link_libraries(${p_target} PRIVATE m)
	endif()
endfunction()

set(SAMPLE_SOURCES src/sample_nodes.c)
if(SAMPLE_PACK_GODOT)
	list(APPEND SAMPLE_SOURCES src/godot_entry.c)
endif()
add_library(wavegraph_sample_pack SHARED ${SAMPLE_SOURCES})
wg_pack_library(wavegraph_sample_pack wavegraph_sample_pack "${SAMPLE_PACK_OUT}")
target_compile_definitions(wavegraph_sample_pack PRIVATE "SAMPLE_PACK_VERSION=\"${SAMPLE_PACK_VERSION}\"")
target_include_directories(wavegraph_sample_pack PRIVATE third_party/gdextension)
# The manifest and the .gdextension sit next to bin/.
add_custom_command(TARGET wavegraph_sample_pack POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/pack/wavegraph_pack.json" "${SAMPLE_PACK_OUT}/wavegraph_pack.json"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/pack/wavegraph_sample_pack.gdextension" "${SAMPLE_PACK_OUT}/wavegraph_sample_pack.gdextension")

if(SAMPLE_PACK_TESTS)
	set(CRASH_PACK_OUT "${CMAKE_BINARY_DIR}/wavegraph_crash_pack")
	add_library(wavegraph_crash_pack SHARED tests/crash_pack/crash_pack.c)
	wg_pack_library(wavegraph_crash_pack wavegraph_crash_pack "${CRASH_PACK_OUT}")
	add_custom_command(TARGET wavegraph_crash_pack POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/tests/crash_pack/wavegraph_pack.json" "${CRASH_PACK_OUT}/wavegraph_pack.json")
endif()
