// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — the allocation audit through the bridge.
//
// The runtime counts allocations made while it renders a voice. Built with
// `scons audit=yes`, the bridge also opens an audit scope around its own
// audio callbacks (_mix of every playback) and reports any allocation the
// bridge makes inside one, so tests prove the whole callback path, Godot
// glue included, never allocates.

#pragma once

#include "runtime_api.h"

namespace wgb {

constexpr bool bridge_audit_enabled() {
#ifdef WG_BRIDGE_AUDIT
	return true;
#else
	return false;
#endif
}

// Positive control (WaveGraph.set_audit_force_allocation): the bridge's own
// callbacks allocate once too, so tests see the audit catch bridge glue.
void set_bridge_force_allocation(bool p_enabled);
bool bridge_force_allocation();

class AuditScope {
public:
#ifdef WG_BRIDGE_AUDIT
	AuditScope() {
		if (wgapi.wg_audit_scope_begin) {
			wgapi.wg_audit_scope_begin();
		}
		if (bridge_force_allocation()) {
			::operator delete(::operator new(16));
		}
	}
	~AuditScope() {
		if (wgapi.wg_audit_scope_end) {
			wgapi.wg_audit_scope_end();
		}
	}
#endif
};

} // namespace wgb
