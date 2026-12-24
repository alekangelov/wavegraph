// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — Live Link TCP endpoint for debug game builds.
//
// A debug game (DEBUG_ENABLED, not the editor, never a release export)
// listens on 127.0.0.1:9871 (ProjectSettings wavegraph/live_link/port, 0 =
// off; wavegraph/live_link/lan = true listens on every interface). When the
// port is busy (another game is running) it tries the next nine ports.
// WaveGraph Studio connects to it to edit graphs live, read mixer and voice
// stats for its profiler and record gameplay. The protocol is newline-
// delimited JSON, documented in docs/workflow.md ("Live Link over TCP").
//
// With lan on, a client on another machine has to send the pairing code (in
// the game's output) as the hello op's "token" before anything else is
// answered. Clients on this machine need none.
//
// Everything runs on the main thread: the server is polled once per frame by
// the extension's frame callback. Nothing here touches the audio thread; it
// reads the same atomics the mixer and the editor read.

#pragma once

#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>

#include <string>

namespace godot {
namespace live_server {

constexpr int32_t PROTOCOL_VERSION = 1;
constexpr int32_t DEFAULT_PORT = 9871;
constexpr int32_t PORT_TRIES = 10;

// Scene level: adds the project settings (port, lan) with their defaults.
void register_settings();
// Main-loop startup: listens when this is a debug game and the port isn't 0.
void startup();
// Every frame (main thread): accepts clients, reads requests, sends replies.
void frame();
// Main-loop shutdown: closes every connection and the listener.
void shutdown();

// Listens on p_port (0 closes). False in release exports and in the editor.
bool listen(int32_t p_port, bool p_lan);
int32_t port(); // the bound port, 0 when not listening
int32_t client_count();
// The code clients on other machines pair with: the one set here (before
// listen), else the WAVEGRAPH_LIVE_CODE environment variable, else a new one
// per listen(). pairing_code() is the one in use, "" when none is needed.
void set_pairing_code(const String &p_code);
String pairing_code();

// Handles one request object (also used by tests through WaveGraph.live_request).
Dictionary handle_request(const Dictionary &p_request);
Dictionary hello_info();

// Sends a flagged moment (live_flag.h) to every client that asked for them
// with the flag_watch op. False when there is none.
// p_line: its message as message_line() writes it.
bool send_flag(const std::string &p_line);
// A message as it goes over the wire. Any thread.
std::string message_line(const Dictionary &p_message);

} // namespace live_server
} // namespace godot
