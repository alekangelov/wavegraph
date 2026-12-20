// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — counting allocator for audit builds (tests only).
// Only the bridge's own allocations go through it (symbols stay inside this
// library); inside an audit scope they are reported to the runtime.

#include "audit.h"

#include <atomic>

namespace wgb {

static std::atomic<bool> force_allocation{ false };

void set_bridge_force_allocation(bool p_enabled) {
	force_allocation.store(p_enabled);
}

bool bridge_force_allocation() {
	return force_allocation.load(std::memory_order_relaxed);
}

} // namespace wgb

#ifdef WG_BRIDGE_AUDIT

#include <cstdlib>
#include <new>

static void *wgb_alloc(std::size_t p_size) {
	if (wgapi.wg_audit_scope_active && wgapi.wg_audit_scope_active()) {
		wgapi.wg_audit_note_allocation();
	}
	void *p = std::malloc(p_size ? p_size : 1);
	if (!p) {
		std::abort();
	}
	return p;
}

void *operator new(std::size_t p_size) {
	return wgb_alloc(p_size);
}
void *operator new[](std::size_t p_size) {
	return wgb_alloc(p_size);
}
void *operator new(std::size_t p_size, const std::nothrow_t &) noexcept {
	return wgb_alloc(p_size);
}
void *operator new[](std::size_t p_size, const std::nothrow_t &) noexcept {
	return wgb_alloc(p_size);
}
void operator delete(void *p) noexcept {
	std::free(p);
}
void operator delete[](void *p) noexcept {
	std::free(p);
}
void operator delete(void *p, std::size_t) noexcept {
	std::free(p);
}
void operator delete[](void *p, std::size_t) noexcept {
	std::free(p);
}

#endif
