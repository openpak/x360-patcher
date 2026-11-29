/* V21: observe either control DLL from a fresh title, without loading it. */
#define OPENPAK_LOG_NAME "openpak-inspect-v21.log"
#include "plugin.c"
#include "worker_status.h"

static void inspect_module(const char *name)
{
	HANDLE module = 0;
	uint32_t status = XexGetModuleHandle(name, &module);
	record(name, status);
	record("module handle", module);
	if (status == 0 && module) {
		const uint32_t *metadata = (const uint32_t *)(uintptr_t)module;
		uint32_t base = metadata[7], size = metadata[8];
		record("DLL image base", base);
		record("DLL image size", size);
		record("DLL flags", metadata[13]);
		record("DLL load flags", metadata[19]);
		/* Read only within the image the loader says is present. The V19
		 * mailbox ends at final_bytes; V21 doesn't require the newer ready. */
		if (base == OPENPAK_DLL_BASE && size >= 0x20000 + offsetof(WorkerStatus, ready)) {
			const volatile WorkerStatus *state =
				(const volatile WorkerStatus *)(uintptr_t)WORKER_STATUS_ADDRESS;
			record("DLL mailbox magic", state->magic);
			if (state->magic == WORKER_STATUS_MAGIC) {
				record("DLL completed", state->completed);
				record("DLL woke", state->woke);
				record("DLL delay status", state->delay_status);
				record("DLL reopen status", state->reopen_status);
				record("DLL final write status", state->final_write_status);
				record("DLL final bytes", state->final_bytes);
			}
		} else {
			record("unexpected image layout; mailbox not read", 0);
		}
	}
}

void probe_entry(void)
{
	open_log();
	record("OpenPak post-transition inspection", 21);
	inspect_module("openpak-worker-smoke.xex");
	inspect_module("openpak-transition-worker.xex");
	record("inspection finished; returning to dashboard", 0);
	if (log_file) {
		(void)NtClose(log_file);
		log_file = 0;
	}
	XamLoaderTerminateTitle();
	for (;;) {
		const int64_t second = -10000000;
		(void)KeDelayExecutionThread(0, 0, &second);
	}
}
