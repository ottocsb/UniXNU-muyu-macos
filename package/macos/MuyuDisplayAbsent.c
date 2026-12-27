/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Hardware hooks of GopFramebuffer that muyu does not have yet: the DPU, the panel power and the backlight. The driver
 * imports them weakly, which a static arm64e kernel cannot leave unresolved, so each answers "nothing here". */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <IOKit/IOReturn.h>

#define ABSENT_VOID(name) void name(void); void name(void) {}
#define ABSENT(type, name, value) type name(void); type name(void) {return value;}

ABSENT_VOID(sheng_gpu_note_display_wait)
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

/* Hooks of the GPU driver and GpuPowerProbe.cpp: no frame hand-off, latency trace, input counter, or export to storage (always refused). */
ABSENT(IOReturn, native_gop_handoff_call, kIOReturnUnsupported)
ABSENT(void *, native_gop_handoff_memory, NULL)
ABSENT(int, boot_log_export_put, -1)
ABSENT(int, boot_latency_enabled, 0)
ABSENT(unsigned, native_pmap_user_mappings, 0)
ABSENT_VOID(boot_latency_record)
ABSENT_VOID(boot_latency_start)
ABSENT_VOID(native_legacy_gpu_fence_irq)
ABSENT_VOID(sheng_gpu_pool_probe)   /* GPU memory is ordinary kernel memory */
ABSENT_VOID(sheng_sched_note_gpu_client_thread)
volatile uint32_t native_hid_input_events[8];
volatile uint32_t sheng_system_sleeping;
void *uke_gpu_iokit_hook;
/* Status rows of GpuPowerProbe.cpp, which also prints them. */
char boot_progress_ext[8][48], boot_progress_ext_wide[2][112];
