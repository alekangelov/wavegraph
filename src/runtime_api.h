// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — the WaveGraph runtime library, loaded at run time.
//
// By default the bridge never links the runtime: it finds wavegraph_runtime
// next to its own library, checks WG_API_VERSION and resolves every function
// of wavegraph/wg.h into one table (wgapi). Built with runtime=static (iOS,
// Web, consoles) the runtime is linked in and the table points at it
// directly. Every Godot class here calls the engine only through that table.

#pragma once

#include <wavegraph/wg.h>

#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/core/error_macros.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <string>

struct WgApi {
#define WGB_FIELD(m_ret, m_name, m_args) m_ret(*m_name) m_args = nullptr;
	WG_API_FUNCTIONS(WGB_FIELD)
#undef WGB_FIELD
};

extern WgApi wgapi;

namespace wgb {

// Loads the runtime library and creates the runtime. False (with r_error)
// when it is missing or was built for another API version.
bool load_runtime(godot::String &r_error);
void unload_runtime();
bool runtime_loaded();
wg_runtime *rt();
// The runtime follows the audio server's output rate (main thread).
void sync_mix_rate();

// Text from the runtime.
class Text {
	wg_text *t;

public:
	Text() :
			t(wgapi.wg_text_new()) {}
	~Text() { wgapi.wg_text_free(t); }
	Text(const Text &) = delete;
	Text &operator=(const Text &) = delete;
	wg_text *get() const { return t; }
	const char *c_str() const { return wgapi.wg_text_data(t); }
	godot::String string() const { return godot::String::utf8(wgapi.wg_text_data(t), int64_t(wgapi.wg_text_size(t))); }
};

// Typed JSON (see wavegraph/wg.h) for wg_*_call.
std::string encode(const godot::Variant &p_value);
godot::Variant decode(const char *p_text);

// A WG_* result code as Godot's Error.
inline godot::Error to_error(int64_t p_code) {
	switch (p_code) {
		case WG_OK: return godot::OK;
		case WG_ERR_PARSE: return godot::ERR_PARSE_ERROR;
		case WG_ERR_INVALID: return godot::ERR_INVALID_DATA;
		case WG_ERR_UNRECOGNIZED: return godot::ERR_FILE_UNRECOGNIZED;
		case WG_ERR_NOT_FOUND: return godot::ERR_FILE_NOT_FOUND;
		case WG_ERR_UNAVAILABLE: return godot::ERR_UNAVAILABLE;
		default: return godot::FAILED;
	}
}

// A process-wide runtime call: wg_runtime_call(method, args) -> result.
godot::Variant runtime_call(const char *p_method, const godot::Array &p_args = godot::Array());

template <typename... Args>
godot::Array args(const Args &...p_args) {
	godot::Array a;
	(a.push_back(godot::Variant(p_args)), ...);
	return a;
}

} // namespace wgb
