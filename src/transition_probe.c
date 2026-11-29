/* V20: manual-only transition experiment. Never install as a boot plugin. */
#define OPENPAK_LOG_NAME "openpak-loader-v20.log"
#include "plugin.c"
#include "worker_status.h"

extern NTSTATUS XexLoadImage(const char *, uint32_t, uint32_t, HANDLE *);

static uint32_t load_status = 0xFFFFFFFF;
static uint32_t ready;
static uint32_t initial_io = 0xFFFFFFFF;
static uint32_t initial_bytes;
static uint32_t process;
static uint32_t loader_finished;

static uint32_t load_worker(void *context)
{
	(void)context;
	HANDLE module = 0;
	load_status = (uint32_t)XexLoadImage(
		"\\Device\\Harddisk0\\Partition1\\OpenPak\\openpak-transition-worker.xex",
		8, 0, &module);
	if (load_status == 0 && module) {
		WorkerStatus *state = (WorkerStatus *)(uintptr_t)WORKER_STATUS_ADDRESS;
		if (state->magic == WORKER_STATUS_MAGIC) {
			const int64_t tenth = -1000000;
			for (unsigned i = 0; i < 50; i++) {
				if (__atomic_load_n(&state->ready, __ATOMIC_ACQUIRE)) {
					initial_io = state->io_status;
					initial_bytes = state->bytes_written;
					process = state->worker_process;
					ready = 1;
					break;
				}
				(void)KeDelayExecutionThread(0, 0, &tenth);
			}
			HANDLE thread = __atomic_load_n(&state->thread, __ATOMIC_ACQUIRE);
			if (thread)
				(void)NtClose(thread);
		}
	}
	__atomic_store_n(&loader_finished, 1, __ATOMIC_RELEASE);
	ExTerminateThread(0);
	return 0;
}

void probe_entry(void)
{
	open_log();
	record("OpenPak no-SystemFlags transition control", 20);
	/* Both variants occupy the same fixed address. A reboot is mandatory. */
	HANDLE existing = 0;
	(void)XexGetModuleHandle("openpak-worker-smoke.xex", &existing);
	if (!existing)
		(void)XexGetModuleHandle("openpak-transition-worker.xex", &existing);
	if (existing) {
		record("previous control is loaded; cold restart required", existing);
	} else {
		HANDLE thread = 0;
		uint32_t id = 0;
		NTSTATUS status = ExCreateThread(&thread, 65536, &id, NULL,
			(void *)load_worker, NULL, 0x10000002);
		record("loader creation", (uint32_t)status);
		if (NT_SUCCESS(status)) {
			const int64_t timeout = -100000000;
			status = NtWaitForSingleObjectEx(thread, 0, 0, &timeout);
			record("loader join", (uint32_t)status);
			if (status == 0 && __atomic_load_n(&loader_finished, __ATOMIC_ACQUIRE)) {
				(void)NtClose(thread);
				record("DLL load", load_status);
				record("DLL ready", ready);
				record("DLL initial file status", initial_io);
				record("DLL initial bytes", initial_bytes);
				record("DLL worker process", process);
				if (load_status == 0 && ready && initial_io == 0 &&
				    initial_bytes == sizeof("OpenPak transition control v20 started\r\n") - 1 &&
				    process == 2) {
					/* Title-owned loader is joined; the only remaining worker
					 * executes DLL code with DLL-owned data. This is the
					 * intentional, still-unproven part of the experiment. */
					record("transition requested; resident result NOT YET KNOWN", 0);
					(void)NtClose(log_file);
					log_file = 0;
					XamLoaderTerminateTitle();
				}
			}
		}
	}
	record("control stopped; cold restart required", 0);
	if (log_file) {
		(void)NtClose(log_file);
		log_file = 0;
	}
	for (;;) {
		const int64_t second = -10000000;
		(void)KeDelayExecutionThread(0, 0, &second);
	}
}
