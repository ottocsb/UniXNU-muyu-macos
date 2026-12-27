/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * log=1: keeps the kernel message buffer on storage, for scripts/read-muyu-log.py. Every 250 ms the new text is appended to the
 * log window of NativeUfs, the last 32 MiB of the root partition (native_ufs_log_open refuses any other place).
 * autoreset=<seconds>: restarts the tablet that long after the root is mounted, so that a test run ends by itself.
 * Window: block 0 the header {magic, text bytes, uptime in seconds}, then the text from the start of the boot. */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_time.h>
#include <mach/thread_act.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include <sys/msgbuf.h>
#include <sys/systm.h>

#define BLOCK 4096u
#define BATCH (16 * BLOCK)

extern int native_ufs_log_open(uint64_t *first, uint64_t *blocks, const char **why);
extern int native_ufs_log_write(uint64_t block, uint32_t count, const void *from);
extern void bsd_log_lock_safe(void);
extern void bsd_log_unlock(void);
extern void IOSleep(unsigned milliseconds);
void muyu_log_start(void);

struct log_header {
	char magic[8];
	uint64_t bytes, seconds;
};

/* The block being filled, then room for one batch of new text. */
static char text[BLOCK + BATCH] __attribute__((aligned(4096)));
static char header[BLOCK] __attribute__((aligned(4096)));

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
	printf("muyu log: %llu blocks at LBA %llu\n", blocks, first);
	for (;;) {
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
		uint64_t ns = 0;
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
	register uint64_t x0 __asm__("x0") = 0x84000009;   /* PSCI SYSTEM_RESET */
	__asm__ volatile("smc #0" : "+r"(x0) :: "x1", "x2", "x3", "memory");
	printf("muyu log: autoreset refused: %lld\n", (long long)x0);
	thread_terminate(current_thread());
}

void
muyu_log_start(void)
{
	unsigned enabled = 0, seconds = 0;
	thread_t thread = NULL;
	if (PE_parse_boot_argn("autoreset", &seconds, sizeof seconds) && seconds &&
	    kernel_thread_start(reset_thread, (void *)(uintptr_t)seconds, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
	if (PE_parse_boot_argn("log", &enabled, sizeof enabled) && enabled == 1 &&
	    kernel_thread_start(log_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}
