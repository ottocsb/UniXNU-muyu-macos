/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Hardware hooks of GopFramebuffer that muyu does not have yet: the GPU, the DPU, the panel power and the backlight. The driver
 * imports them weakly, which a static arm64e kernel cannot leave unresolved, so each answers "nothing here". */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <IOKit/IOReturn.h>

#define ABSENT_VOID(name) void name(void); void name(void) {}
#define ABSENT(type, name, value) type name(void); type name(void) {return value;}

ABSENT_VOID(native_adreno_arm_display_watch)
ABSENT_VOID(native_adreno_disarm_display_watch)
ABSENT_VOID(native_adreno_register_display_wake)
ABSENT_VOID(native_adreno_scanout_released)
ABSENT(bool, native_adreno_both_rings_fences, false)
ABSENT(bool, native_adreno_fences, false)
ABSENT(bool, native_adreno_fences_detail, false)
ABSENT(bool, native_adreno_ring_done_lockfree, false)
ABSENT(bool, native_adreno_surface_fence, false)
ABSENT_VOID(sheng_gpu_note_display_wait)
ABSENT(int, native_gpu_trace_enabled, 0)
ABSENT_VOID(native_gpu_trace_record)
ABSENT(bool, native_gop_gpu_withdraw, true)

ABSENT_VOID(native_dpu_set_scanout_slot)
ABSENT(bool, native_dpu_ubwc_companion_matches, false)
ABSENT(bool, native_dpu_ubwc_ready, false)
ABSENT(bool, native_dpu_retain_ubwc_companion, false)
ABSENT(bool, native_dpu_query_ubwc_surface, false)
ABSENT_VOID(sheng_dpu_vblank_arm)
ABSENT(uint64_t, sheng_dpu_vblank_last_abs, 0)
ABSENT(int, sheng_dpu_vblank_register, -1)

/* The panel stays on: a wake is complete at once. */
ABSENT_VOID(sheng_display_standby_notify)
ABSENT(bool, sheng_display_standby_mmio_ready, true)
ABSENT(bool, sheng_display_standby_wait_awake, true)
volatile uint32_t sheng_system_sleeping;
ABSENT(IOReturn, qcom_dsi_backlight_set_level, kIOReturnUnsupported)
ABSENT(IOReturn, qcom_dsi_backlight_set_nits, kIOReturnUnsupported)
ABSENT(IOReturn, sheng_backlight_set_level, kIOReturnUnsupported)

/* The 26C5035r fixture has no planar IOSurface getters. */
ABSENT(uint64_t, native_legacy_surface_plane_offset, 0)
ABSENT(uint64_t, native_legacy_surface_plane_stride, 0)
ABSENT(uint64_t, native_legacy_surface_plane_width, 0)
ABSENT(uint64_t, native_legacy_surface_plane_height, 0)
ABSENT(uint64_t, native_legacy_surface_plane_element, 0)
ABSENT(uint64_t, native_legacy_surface_plane_size, 0)
ABSENT(void *, native_legacy_surface_copy_value, NULL)
