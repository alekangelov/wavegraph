#!/usr/bin/env python
# SPDX-License-Identifier: Apache-2.0
# WaveGraph Godot bridge: the GDExtension that connects Godot to the WaveGraph
# runtime library. It contains no engine code; it calls the runtime's C API.
#
#   scons platform=windows target=template_debug
#   scons platform=linux target=template_release
#
# Inputs (environment variables or scons arguments):
#   GODOT_CPP   path to godot-cpp (default: ./godot-cpp, or
#               ../wavegraph-pro/core/godot-cpp next to a WaveGraph Pro checkout)
#   WG_SDK      folder holding wavegraph/wg.h (default: ./include)
#   audit=yes   counts allocations in the bridge's audio callbacks too (tests;
#               needs a runtime built with -DWG_AUDIT=ON)
#   bin_dir=D   where the library goes (default: demo/addons/wavegraph/bin)
# The library lands in demo/addons/wavegraph/bin/ (the addon) next to the
# runtime library.
import os


def pick(name, candidates):
    value = ARGUMENTS.get(name, os.environ.get(name, ""))
    if value:
        return value
    for c in candidates:
        if os.path.exists(c):
            return c
    return candidates[0]


godot_cpp = pick("GODOT_CPP", ["godot-cpp", "../wavegraph-pro/core/godot-cpp"])
wg_sdk = pick("WG_SDK", ["include"])

env = SConscript(os.path.join(godot_cpp, "SConstruct"), {"api_version": "4.7"}).Clone()
env.Append(CPPPATH=[Dir("src").abspath, Dir(wg_sdk).abspath])

if ARGUMENTS.get("audit", "no") == "yes":
    env.Append(CPPDEFINES=["WG_BRIDGE_AUDIT"])
if env["platform"] in ("linux", "android", "macos", "ios"):
    env.Append(LIBS=["dl"])

sources = Glob("src/*.cpp")
bin_dir = ARGUMENTS.get("bin_dir", "demo/addons/wavegraph/bin")

if env["platform"] == "macos":
    library = env.SharedLibrary(
        "{}/libwavegraph.{}.{}.framework/libwavegraph.{}.{}".format(bin_dir, env["platform"], env["target"], env["platform"], env["target"]),
        source=sources,
    )
else:
    library = env.SharedLibrary(
        "{}/libwavegraph{}{}".format(bin_dir, env["suffix"], env["SHLIBSUFFIX"]),
        source=sources,
    )

env.NoCache(library)
Default(library)

# testpack=yes also builds the test node pack (tools/test_pack) that
# step25_node_pack uses to check pack loading through the runtime. Tests only.
if ARGUMENTS.get("testpack", "no") == "yes":
    SConscript("tools/test_pack/SConscript", exports="env")
