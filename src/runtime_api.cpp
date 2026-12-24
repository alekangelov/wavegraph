// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — finding, checking and loading the runtime library.

#include "runtime_api.h"

#include "host.h"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/core/error_macros.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <vector>

#if defined(WG_RUNTIME_STATIC)
// Linked into this library (runtime=static): nothing to load.
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

using namespace godot;

WgApi wgapi;

namespace wgb {

namespace {

wg_runtime *runtime = nullptr;

#if defined(WG_RUNTIME_STATIC)
// Every function of wavegraph/wg.h, straight from the linked runtime.
bool resolve_runtime(String &r_error) {
	(void)r_error;
#define WGB_LINK(m_ret, m_name, m_args) wgapi.m_name = &::m_name;
	WG_API_FUNCTIONS(WGB_LINK)
#undef WGB_LINK
	return true;
}
#else
void *library = nullptr;

#if defined(_WIN32)
const char *RUNTIME_FILE = "wavegraph_runtime.dll";
#elif defined(__APPLE__)
const char *RUNTIME_FILE = "libwavegraph_runtime.dylib";
#else
const char *RUNTIME_FILE = "libwavegraph_runtime.so";
#endif

// The folder this bridge library was loaded from.
std::string own_folder() {
#ifdef _WIN32
	HMODULE self = nullptr;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&own_folder), &self)) {
		return std::string();
	}
	wchar_t path[MAX_PATH * 4];
	const DWORD n = GetModuleFileNameW(self, path, DWORD(sizeof(path) / sizeof(path[0])));
	if (n == 0) {
		return std::string();
	}
	std::wstring w(path, n);
	const size_t slash = w.find_last_of(L"\\/");
	w = slash == std::wstring::npos ? std::wstring() : w.substr(0, slash);
	const int bytes = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
	std::string out(size_t(bytes), '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), out.data(), bytes, nullptr, nullptr);
	return out;
#else
	Dl_info info;
	if (!dladdr(reinterpret_cast<void *>(&own_folder), &info) || !info.dli_fname) {
		return std::string();
	}
	std::string p(info.dli_fname);
	const size_t slash = p.find_last_of('/');
	return slash == std::string::npos ? std::string() : p.substr(0, slash);
#endif
}

void *open_library(const std::string &p_path) {
#ifdef _WIN32
	const int n = MultiByteToWideChar(CP_UTF8, 0, p_path.c_str(), -1, nullptr, 0);
	std::wstring w(size_t(n), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, p_path.c_str(), -1, w.data(), n);
	return reinterpret_cast<void *>(LoadLibraryW(w.c_str()));
#else
	return dlopen(p_path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

void *symbol(void *p_library, const char *p_name) {
#ifdef _WIN32
	return reinterpret_cast<void *>(GetProcAddress(reinterpret_cast<HMODULE>(p_library), p_name));
#else
	return dlsym(p_library, p_name);
#endif
}

void close_library(void *p_library) {
#ifdef _WIN32
	FreeLibrary(reinterpret_cast<HMODULE>(p_library));
#else
	dlclose(p_library);
#endif
}

bool resolve_runtime(String &r_error);
#endif // WG_RUNTIME_STATIC

// Runtimes without a streaming thread (Web without threads, docs:
// platforms.md): streamed clips are read once per frame on the main thread.
bool pump_hooked = false;

void pump_streams() {
	if (runtime) {
		wgapi.wg_stream_pump();
	}
}

void hook_stream_pump() {
	if (pump_hooked || !runtime || wgapi.wg_runtime_threads()) {
		return;
	}
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (!tree) {
		return; // not yet: the next runtime call tries again
	}
	tree->connect("process_frame", callable_mp_static(&pump_streams));
	pump_hooked = true;
}

} // namespace

bool load_runtime(String &r_error) {
	if (runtime) {
		return true;
	}
	if (!resolve_runtime(r_error)) {
		return false;
	}
	if (wgapi.wg_api_version() != WG_API_VERSION) {
		r_error = String("WaveGraph: the runtime library has API version ") + String::num_int64(wgapi.wg_api_version()) + String(", this bridge needs ") +
				String::num_int64(WG_API_VERSION) + String(". Install matching versions of the WaveGraph bridge and runtime.");
		return false;
	}
	// The audio server doesn't exist yet at this point: the rate follows it
	// later (sync_mix_rate, before anything compiles or plays).
	const wg_host host = make_host();
	runtime = wgapi.wg_runtime_create(&host, 48000.0);
	if (!runtime) {
		r_error = "WaveGraph: the runtime refused to start (one runtime per process).";
		return false;
	}
	return true;
}

#if !defined(WG_RUNTIME_STATIC)
namespace {

// Finds the runtime library next to this one and resolves wavegraph/wg.h.
bool resolve_runtime(String &r_error) {
	const std::string folder = own_folder();
	std::vector<std::string> tries;
	if (!folder.empty()) {
		tries.push_back(folder + "/" + RUNTIME_FILE);
#ifdef __APPLE__
		// The bridge is a .framework: the runtime sits next to the bundle.
		tries.push_back(folder + "/../" + RUNTIME_FILE);
		tries.push_back(folder + "/../../" + RUNTIME_FILE);
#endif
	}
	tries.push_back(RUNTIME_FILE); // the system's search path (exported games: next to the executable)
	for (const std::string &path : tries) {
		library = open_library(path);
		if (library) {
			break;
		}
	}
	if (!library) {
		r_error = String("WaveGraph: the runtime library ") + RUNTIME_FILE + String(" wasn't found next to the WaveGraph bridge (") + String::utf8(folder.c_str()) +
				String("). Install the WaveGraph runtime into addons/wavegraph/bin/.");
		return false;
	}
	auto version = reinterpret_cast<uint32_t (*)(void)>(symbol(library, "wg_api_version"));
	if (!version) {
		r_error = String("WaveGraph: ") + RUNTIME_FILE + String(" isn't a WaveGraph runtime (no wg_api_version).");
		close_library(library);
		library = nullptr;
		return false;
	}
	if (version() != WG_API_VERSION) {
		r_error = String("WaveGraph: the runtime library has API version ") + String::num_int64(version()) + String(", this bridge needs ") +
				String::num_int64(WG_API_VERSION) + String(". Install matching versions of the WaveGraph bridge and runtime.");
		close_library(library);
		library = nullptr;
		return false;
	}
	bool missing = false;
	String missing_names;
#define WGB_RESOLVE(m_ret, m_name, m_args)                                                  \
	wgapi.m_name = reinterpret_cast<m_ret(*) m_args>(symbol(library, #m_name));             \
	if (!wgapi.m_name) {                                                                    \
		missing = true;                                                                     \
		missing_names += String(" ") + #m_name;                                             \
	}
	WG_API_FUNCTIONS(WGB_RESOLVE)
#undef WGB_RESOLVE
	if (missing) {
		r_error = String("WaveGraph: the runtime library lacks functions this bridge needs:") + missing_names;
		close_library(library);
		library = nullptr;
		wgapi = WgApi();
		return false;
	}
	return true;
}

} // namespace
#endif // !WG_RUNTIME_STATIC

void unload_runtime() {
	if (runtime) {
		if (pump_hooked) {
			SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
			const Callable cb = callable_mp_static(&pump_streams);
			if (tree && tree->is_connected("process_frame", cb)) {
				tree->disconnect("process_frame", cb);
			}
			pump_hooked = false;
		}
		wgapi.wg_runtime_destroy(runtime);
		runtime = nullptr;
		// The streaming I/O thread runs code from the runtime library: stop it
		// before the library can go away (process exit, extension unload).
		wgapi.wg_stream_shutdown();
	}
	// The library stays mapped: objects Godot frees after this point (and the
	// audio thread) may still call into it at exit.
}

bool runtime_loaded() {
	return runtime != nullptr;
}

wg_runtime *rt() {
	return runtime;
}

void sync_mix_rate() {
	hook_stream_pump();
	// The project's mix settings are applied before Godot makes its audio
	// server, and only asking for it then prints an error: the first call after
	// it exists syncs the rate.
	static bool audio = false;
	audio = audio || Engine::get_singleton()->has_singleton("AudioServer");
	AudioServer *as = audio ? AudioServer::get_singleton() : nullptr;
	if (runtime && as) {
		const double rate = as->get_mix_rate();
		if (rate > 0.0 && rate != wgapi.wg_runtime_get_mix_rate(runtime)) {
			wgapi.wg_runtime_set_mix_rate(runtime, rate);
		}
	}
}

Variant runtime_call(const char *p_method, const Array &p_args) {
	ERR_FAIL_NULL_V_MSG(runtime, Variant(), "WaveGraph: the runtime isn't loaded.");
	sync_mix_rate();
	Text out;
	const std::string a = encode(p_args);
	const int32_t err = wgapi.wg_runtime_call(runtime, p_method, a.c_str(), out.get());
	ERR_FAIL_COND_V_MSG(err != WG_OK, Variant(), String("WaveGraph runtime: ") + p_method + String(" failed (") + String::num_int64(err) + String(")."));
	return decode(out.c_str());
}

} // namespace wgb
