/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * log=1: keeps the kernel message buffer on storage, for scripts/read-muyu-log.py. Every 250 ms the new text is appended to the
 * log window of NativeUfs, the last 32 MiB of the root partition (native_ufs_log_open refuses any other place).
 * autoreset=<seconds>: restarts the tablet that long after the root is mounted, so that a test run ends by itself.
 * The hypervisor's watchdog restarts it 60 s later at the latest, also from a hang; a panic stays on the screen for 90 s. The pictures
 * below are kept in such a run only. An installed system must not have it, it would restart for ever.
 * Window: block 0 the header {magic, text bytes, uptime in seconds}, then the text from the start of the boot. The last eight blocks
 * belong to a panic: its text as drawn on the screen (scripts/xnu-panic-screen.c), then the end of the message buffer. Below them are
 * the last twelve pictures of the screen at a quarter of its size, one every 30 s: a header block, then the pixels. */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_time.h>
#include <mach/thread_act.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include <sys/msgbuf.h>
#include <sys/systm.h>
#include <vm/vm_compressor_xnu.h>
#include <vm/vm_page.h>

#define BLOCK 4096u
#define BATCH (16 * BLOCK)

extern int native_ufs_log_open(uint64_t *first, uint64_t *blocks, const char **why);
extern int native_ufs_log_write(uint64_t block, uint32_t count, const void *from);
extern int native_ufs_log_panic(void);
extern void bsd_log_lock_safe(void);
extern void bsd_log_unlock(void);
extern void IOSleep(unsigned milliseconds);
void muyu_log_start(void);
extern void muyu_report_gpu_trace(void);
void uke_panic_flush(const char *message);
void muyu_watchdog_start(void);
unsigned muyu_test_seconds(void);
void muyu_log_screen(const volatile uint32_t *pixels, unsigned width, unsigned height, unsigned stride);

struct log_header {
	char magic[8];
	uint64_t bytes, seconds;
};

/* The block being filled, then room for one batch of new text. */
static char text[BLOCK + BATCH] __attribute__((aligned(4096)));
static char header[BLOCK] __attribute__((aligned(4096)));

#define PANIC_BLOCKS 8u
static char panic_blocks[PANIC_BLOCKS * BLOCK] __attribute__((aligned(4096)));
static uint64_t panic_at;
char uke_panic_shadow[BLOCK];   /* the panic screen copies its text here (patch-xnu-entry-probe.py finds both names) */

unsigned
muyu_test_seconds(void)
{
	unsigned seconds = 0;
	return PE_parse_boot_argn("autoreset", &seconds, sizeof seconds) ? seconds : 0;
}

static long long
system_reset(void)
{
	register uint64_t x0 __asm__("x0") = 0x84000009;   /* PSCI SYSTEM_RESET */
	__asm__ volatile("smc #0" : "+r"(x0) :: "x1", "x2", "x3", "memory");
	return (long long)x0;
}

static void
save_panic(const char *message)
{
	if (!panic_at || !native_ufs_log_panic()) {
		return;
	}
	strlcpy(panic_blocks, message, BLOCK);
	const unsigned size = (unsigned)msgbufp->msg_size, room = sizeof panic_blocks - BLOCK;
	unsigned at = ((unsigned)msgbufp->msg_bufx + size - room) % size;
	for (unsigned i = 0; i < room; ++i, at = (at + 1) % size) {
		panic_blocks[BLOCK + i] = msgbufp->msg_bufc[at];
	}
	native_ufs_log_write(panic_at, PANIC_BLOCKS, panic_blocks);
}

/* Called by the panic screen with interrupts masked: takes no lock, and the UFS driver only polls from here on. */
void
uke_panic_flush(const char *message)
{
	save_panic(message);
	if (muyu_test_seconds()) {
		const uint64_t start = mach_absolute_time();
		uint64_t ns = 0;
		do {
			absolutetime_to_nanoseconds(mach_absolute_time() - start, &ns);
		} while (ns < 90000000000ull);
		system_reset();
	}
}

#define SHOTS 12u
#define SHOT_BLOCKS 419u   /* 3200 x 2136 */
struct shot_header {
	char magic[8];
	uint64_t number, seconds;
	uint32_t width, height;
};
static const volatile uint32_t *screen;
static unsigned screen_width, screen_height, screen_stride;   /* in pixels */

void
muyu_log_screen(const volatile uint32_t *pixels, unsigned width, unsigned height, unsigned stride)
{
	screen_width = width / 4;
	screen_height = height / 4;
	screen_stride = stride;
	if (muyu_test_seconds() && (uint64_t)screen_width * screen_height * 4 <= (SHOT_BLOCKS - 1) * BLOCK) {
		screen = pixels;
	}
}

static void
take_shot(uint64_t seconds)
{
	static uint32_t piece[BATCH / 4] __attribute__((aligned(4096)));
	static uint64_t number;
	const uint64_t first = panic_at - SHOTS * SHOT_BLOCKS + number % SHOTS * SHOT_BLOCKS;
	unsigned used = 0;
	uint64_t at = first + 1;
	for (unsigned y = 0; y < screen_height; ++y) {
		for (unsigned x = 0; x < screen_width; ++x) {
			piece[used++] = screen[(uint64_t)y * 4 * screen_stride + x * 4];
			if (used == BATCH / 4) {
				native_ufs_log_write(at, BATCH / BLOCK, piece);
				at += BATCH / BLOCK;
				used = 0;
			}
		}
	}
	if (used) {
		native_ufs_log_write(at, (used * 4 + BLOCK - 1) / BLOCK, piece);
	}
	const struct shot_header h = {"MUYUSHO", ++number, seconds, screen_width, screen_height};
	bzero(piece, BLOCK);
	memcpy(piece, &h, sizeof h);
	native_ufs_log_write(first, 1, piece);
}

static unsigned
take_new_text(char *to, unsigned room)
{
	static int at;
	unsigned n = 0;
	bsd_log_lock_safe();
	while (n < room && at != msgbufp->msg_bufx) {
		const char c = msgbufp->msg_bufc[at];
		at = at + 1 < msgbufp->msg_size ? at + 1 : 0;
		if (c) {
			to[n++] = c;
		}
	}
	bsd_log_unlock();
	return n;
}

/* GopFramebuffer times successful CPU copies through the final store barrier
 * with CNTPCT. Never block or print on the display path. */
static struct copy_stats {
	uint64_t ticks, peak, bytes, map_us, flush_us, release_us;
	unsigned mappings;
	unsigned frames;
} copies;
static unsigned missed;
static bool sampling, busy;

void native_legacy_copy_timing_observed(uint64_t ticks, uint64_t bytes);
void
native_legacy_copy_timing_observed(uint64_t ticks, uint64_t bytes)
{
	if (!__atomic_load_n(&sampling, __ATOMIC_RELAXED)) {
		return;
	}
	if (__atomic_test_and_set(&busy, __ATOMIC_ACQUIRE)) {
		__atomic_fetch_add(&missed, 1, __ATOMIC_RELAXED);
		return;
	}
	copies.frames++;
	copies.bytes += bytes;
	copies.ticks += ticks;
	if (ticks > copies.peak) {
		copies.peak = ticks;
	}
	__atomic_clear(&busy, __ATOMIC_RELEASE);
}

void muyu_mapping_us(uint64_t map, uint64_t flush, uint64_t release);
void
muyu_mapping_us(uint64_t map, uint64_t flush, uint64_t release)
{
	if (!__atomic_load_n(&sampling, __ATOMIC_RELAXED) || __atomic_test_and_set(&busy, __ATOMIC_ACQUIRE)) {
		return;
	}
	copies.mappings++;
	copies.map_us += map;
	copies.flush_us += flush;
	copies.release_us += release;
	__atomic_clear(&busy, __ATOMIC_RELEASE);
}

static void
report_copies(uint64_t ns, uint64_t hz)
{
	static uint64_t start;
	if (!start) {
		start = ns;
		__atomic_store_n(&sampling, true, __ATOMIC_RELAXED);
		return;
	}
	if (ns - start < 1000000000ull || __atomic_test_and_set(&busy, __ATOMIC_ACQUIRE)) {
		return;
	}
	struct copy_stats s = copies;
	copies = (struct copy_stats){0};
	__atomic_clear(&busy, __ATOMIC_RELEASE);
	unsigned lost = __atomic_exchange_n(&missed, 0, __ATOMIC_RELAXED);
	muyu_report_gpu_trace();
	uint64_t ms = (ns - start) / 1000000;
	start = ns;
	printf("muyu perf: ms=%llu copies=%u cps_x100=%llu avg_us=%llu max_us=%llu bytes=%llu missed=%u free_pages=%u compressed_pages=%u mappings=%u map_us=%llu flush_us=%llu release_us=%llu\n",
	    ms, s.frames, s.frames * 100000ull / ms, s.frames ? s.ticks * 1000000 / hz / s.frames : 0,
	    s.peak * 1000000 / hz, s.bytes, lost, vm_page_free_count, vm_compressor_pages_compressed(),
	    s.mappings, s.map_us, s.flush_us, s.release_us);
}

static void
log_thread(void *parameter, wait_result_t result)
{
	(void)parameter;
	(void)result;
	uint64_t first = 0, blocks = 0, total = 0;
	const char *why = "";
	for (unsigned tries = 0; !native_ufs_log_open(&first, &blocks, &why); ++tries) {
		if (tries == 120) {
			printf("muyu log: not opened: %s\n", why);
			thread_terminate(current_thread());
		}
		IOSleep(250);
	}
	blocks -= PANIC_BLOCKS;
	native_ufs_log_write(blocks, PANIC_BLOCKS, panic_blocks);   /* clear the previous run's */
	panic_at = blocks;
	blocks -= SHOTS * SHOT_BLOCKS;
	for (unsigned i = 0; i < SHOTS; ++i) {
		native_ufs_log_write(blocks + i * SHOT_BLOCKS, 1, panic_blocks);
	}
	uint64_t ns = 0, next_shot = 0, hz = 0;
	if (muyu_test_seconds()) {
		__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
	}
	printf("muyu log: %llu blocks at LBA %llu\n", blocks, first);
	for (;;) {
		absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
		if (hz) {
			report_copies(ns, hz);
		}
		if (screen && ns >= next_shot) {
			next_shot = ns + 30000000000ull;
			take_shot(ns / 1000000000ull);
		}
		const unsigned kept = (unsigned)(total % BLOCK);
		const uint64_t block = 1 + total / BLOCK;
		if (block + 1 + BATCH / BLOCK > blocks) {
			break;
		}
		const unsigned added = take_new_text(text + kept, BATCH);
		if (!added) {
			IOSleep(250);
			continue;
		}
		const unsigned used = kept + added, count = (used + BLOCK - 1) / BLOCK;
		bzero(text + used, count * BLOCK - used);
		total += added;
		absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
		const struct log_header h = {"MUYULOG", total, ns / 1000000000ull};
		memcpy(header, &h, sizeof h);
		/* The header last, so it never counts text that is not on the medium. */
		if (!native_ufs_log_write(block, count, text) || !native_ufs_log_write(0, 1, header)) {
			printf("muyu log: write failed\n");
			break;
		}
		memmove(text, text + used / BLOCK * BLOCK, used % BLOCK);
	}
	thread_terminate(current_thread());
}

static void
reset_thread(void *seconds, wait_result_t result)
{
	(void)result;
	for (uintptr_t left = (uintptr_t)seconds; left; --left) {
		IOSleep(1000);
	}
	printf("muyu log: autoreset\n");
	IOSleep(1000);   /* the line above reaches the log */
	printf("muyu log: autoreset refused: %lld\n", system_reset());
	thread_terminate(current_thread());
}

void
muyu_log_start(void)
{
	unsigned enabled = 0;
	const unsigned seconds = muyu_test_seconds();
	thread_t thread = NULL;
	if (seconds &&
	    kernel_thread_start(reset_thread, (void *)(uintptr_t)seconds, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
	if (PE_parse_boot_argn("log", &enabled, sizeof enabled) && enabled == 1 &&
	    kernel_thread_start(log_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}

/* Gunyah, as Linux gunyah_wdt: 5 control (2 off, 3 on), 6 status, 7 ping, 8 set bark and bite time in ms (15 bits: 32.7 s at most). */
static int
watchdog_call(uint64_t function, uint64_t a, uint64_t b)
{
	register uint64_t x0 __asm__("x0") = 0x86000000 + function, x1 __asm__("x1") = a, x2 __asm__("x2") = b, x3 __asm__("x3") = 0;
	__asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) :: "memory", "x4", "x5", "x6", "x7", "x8", "x9", "x10",
	    "x11", "x12", "x13", "x14", "x15", "x16", "x17");
	return (int)x0;
}

/* Pinged until a minute after the reset is due, so a kernel that stops, or a reset that does not come, ends in a bite. */
static void
watchdog_thread(void *seconds, wait_result_t result)
{
	(void)result;
	for (uintptr_t left = ((uintptr_t)seconds + 60) / 5; left; --left) {
		watchdog_call(7, 0, 0);
		IOSleep(5000);
	}
	thread_terminate(current_thread());
}

void
muyu_watchdog_start(void)
{
	const unsigned seconds = muyu_test_seconds();
	thread_t thread = NULL;
	if (!seconds || watchdog_call(6, 0, 0)) {
		return;
	}
	watchdog_call(5, 2, 0);
	if (watchdog_call(8, 32000, 32000) ||
	    kernel_thread_start(watchdog_thread, (void *)(uintptr_t)seconds, &thread) != KERN_SUCCESS) {
		return;
	}
	thread_deallocate(thread);
	printf("muyu log: watchdog on %d\n", watchdog_call(5, 3, 0));
}
