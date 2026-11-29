#include "xsdk/kernel.h"
#include <stddef.h>

#if !defined(__XSDK__) && !defined(OPENPAK_HOST_TEST)
#error "Build with the patched powerpc-xsdk-elf compiler; stock PowerPC ABI is incompatible"
#endif

/* Public ABI references: Xenia kernel_state.h (KernelVersion), xam_table.inc,
 * xboxkrnl_table.inc, xthread.cc; XeUnshackle Dashlaunch.cpp (system thread flag 2).
 * No title CRT, heap, TLS, graphics, hooks, credentials or network access. */
typedef struct {
	uint16_t major, minor, build, qfe;
} KernelVersion;
extern const KernelVersion *const XboxKrnlVersion;
extern uint32_t XamGetCurrentTitleId(void);

enum { PROCESS_DETACH = 0, PROCESS_ATTACH = 1, SYSTEM_THREAD = 2, MAX_EVENTS = 256 };
static HANDLE worker;
static uint32_t stopping;
static HANDLE log_file;
static unsigned events;

#ifndef OPENPAK_LOG_NAME
#define OPENPAK_LOG_NAME "openpak-plugin.log"
#endif

static const char *const paths[] = {
	"\\Device\\Harddisk0\\Partition1\\" OPENPAK_LOG_NAME,
	"\\Device\\Mass0\\" OPENPAK_LOG_NAME,
	"\\Device\\Mass1\\" OPENPAK_LOG_NAME,
	"\\Device\\Mass2\\" OPENPAK_LOG_NAME,
};

static uint32_t length(const char *s)
{
	uint32_t n = 0;
	while (s[n])
		n++;
	return n;
}

static void open_log(void)
{
	for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		uint16_t n = (uint16_t)length(paths[i]);
		ANSI_STRING name = { n, (uint16_t)(n + 1), paths[i] };
		OBJECT_ATTRIBUTES attributes = { .name = &name };
		IO_STATUS_BLOCK io;
		HANDLE file = 0;
		NTSTATUS status =
			NtCreateFile(&file, GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL,
				FILE_SHARE_READ, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
		if (NT_SUCCESS(status)) {
			log_file = file;
			return;
		}
	}
	(void)DbgPrint("OpenPak: no writable log device; debugger logging only\n");
}

/* Each record is bounded and contains only a static label plus a 32-bit value. */
static void record(const char *label, uint32_t value)
{
	if (events >= MAX_EVENTS)
		return;
	events++;
	char line[96];
	unsigned n = 0;
	while (*label && n < 80)
		line[n++] = *label++;
	line[n++] = ' ';
	for (int shift = 28; shift >= 0; shift -= 4)
		line[n++] = "0123456789abcdef"[(value >> shift) & 15];
	line[n++] = '\n';
	line[n] = 0;
	(void)DbgPrint("%s", line);
	if (log_file) {
		IO_STATUS_BLOCK io;
		NTSTATUS status = NtWriteFile(log_file, 0, NULL, NULL, &io, line, n, NULL);
		if (!NT_SUCCESS(status) || !NT_SUCCESS(io.status) || io.information != n) {
			(void)NtClose(log_file);
			log_file = 0;
			(void)DbgPrint("OpenPak: log write failed; debugger logging only\n");
		}
	}
}

static uint32_t monitor(void *context)
{
	(void)context;
	if (!log_file)
		open_log();
	record("OpenPak plugin worker running", 0x00000100);
	const KernelVersion *v = XboxKrnlVersion;
	if (!v) {
		record("kernel version unavailable", 0);
	} else {
		record("kernel major/minor", (uint32_t)v->major << 16 | v->minor);
		record("kernel build/qfe", (uint32_t)v->build << 16 | v->qfe);
		if (v->major == 2 && v->minor == 0 && v->build == 17559 && v->qfe == 0) {
			uint32_t previous = XamGetCurrentTitleId();
			record("initial title", previous);
			while (!__atomic_load_n(&stopping, __ATOMIC_ACQUIRE) && events < MAX_EVENTS - 1) {
				const int64_t interval = -10000000; /* one second, relative 100 ns units */
				NTSTATUS status = KeDelayExecutionThread(0, 0, &interval);
				if (!NT_SUCCESS(status)) {
					record("delay failed", (uint32_t)status);
					break;
				}
				if (__atomic_load_n(&stopping, __ATOMIC_ACQUIRE))
					break;
				uint32_t title = XamGetCurrentTitleId();
				if (title != previous) {
					record("title transition", title);
					previous = title;
				}
			}
		} else {
			record("unsupported kernel; monitor disabled", 0);
		}
	}
	record("monitor stopped", events);
	if (log_file) {
		(void)NtClose(log_file);
		log_file = 0;
	}
	return 0;
}

static void thread_start(uint32_t (*entry)(void *), void *context)
{
	ExTerminateThread(entry(context));
}

uint32_t openpak_entry(void *module, uint32_t reason, void *reserved)
{
	(void)module;
	(void)reserved;
	if (reason == PROCESS_ATTACH && !worker) {
		uint32_t id;
		events = 0;
		/* Log at load, before the worker, so "loaded" and "worker never ran" differ. */
		open_log();
		record("OpenPak plugin attached", 0x00000100);
		__atomic_store_n(&stopping, 0, __ATOMIC_RELEASE);
		NTSTATUS status =
			ExCreateThread(&worker, 65536, &id, (void *)thread_start, (void *)monitor, NULL, SYSTEM_THREAD);
		if (!NT_SUCCESS(status)) {
			worker = 0;
			record("worker creation failed", (uint32_t)status);
			return 0;
		}
	} else if (reason == PROCESS_DETACH && worker) {
		__atomic_store_n(&stopping, 1, __ATOMIC_RELEASE);
		/* Worker calls no loader APIs. Join before its code can be unmapped.
		 * Hot unload is not a supported user flow until tested on hardware. */
		(void)NtWaitForSingleObjectEx(worker, 0, 0, NULL);
		(void)NtClose(worker);
		worker = 0;
	}
	return 1;
}
