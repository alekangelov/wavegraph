/* WaveGraph SDK test: a pack that crashes as soon as a host scans it.
 * SPDX-License-Identifier: Apache-2.0
 *
 * Never ship this. WaveGraph Studio scans packs in a child process, so this
 * pack must show up as "crashed during scan" while Studio keeps running
 * (docs/sdk.md, "Testing a pack"). */

#include "wavegraph_sdk.h"

#include <stddef.h>

WG_PACK_EXPORT const WGPack *wavegraph_pack(void) {
	volatile int *nowhere = NULL;
	*nowhere = 42; /* access violation / SIGSEGV */
	return NULL;
}
