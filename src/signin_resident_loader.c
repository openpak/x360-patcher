#define OPENPAK_LOG_NAME "openpak-signin-v19-loader.log"
#include "plugin.c"
#include "signin_resident.h"

extern NTSTATUS XexLoadImage(const char *, uint32_t, uint32_t, HANDLE *);

static uint32_t finished;
static uint32_t load_result = 0xffffffffu;
static uint32_t initialization = 0xffffffffu;
static uint32_t worker_process;

static uint32_t load_resident(void *context)
{
	(void)context;
	HANDLE module = 0;
	load_result = (uint32_t)XexLoadImage(
		"\\Device\\Harddisk0\\Partition1\\OpenPak\\openpak-signin-resident.xex", 8, 0, &module);
	if (!load_result && module) {
		const uint32_t *metadata = (const uint32_t *)(uintptr_t)module;
		if (metadata[7] == OPENPAK_DLL_BASE && metadata[8] >= 0x20000u + sizeof(SigninResidentState)) {
			SigninResidentState *state = (SigninResidentState *)(uintptr_t)WORKER_STATUS_ADDRESS;
			if (state->magic == SIGNIN_RESIDENT_MAGIC) {
				for (unsigned i = 0; i < 50; i++) {
					if (__atomic_load_n(&state->ready, __ATOMIC_ACQUIRE)) {
						initialization = state->initialization_status;
						worker_process = state->process;
						break;
					}
					const int64_t tenth = -1000000;
					(void)KeDelayExecutionThread(0, 0, &tenth);
				}
			}
		}
	}
	__atomic_store_n(&finished, 1, __ATOMIC_RELEASE);
	ExTerminateThread(0);
	return 0;
}

void probe_entry(void)
{
	open_log();
	record("OpenPak resident hook test loader", 19);
	static const char *const conflicts[] = {
		"openpak-worker-smoke.xex", "openpak-transition-worker.xex",
		"openpak-signin-resident.xex", "openpak.xex", "openpak-smoke.xex"
	};
	int clear = 1;
	for (unsigned i = 0; i < sizeof(conflicts)/sizeof(conflicts[0]); i++) {
		HANDLE existing = 0;
		uint32_t status = XexGetModuleHandle(conflicts[i], &existing);
		if (status == 0 || existing || status != 0xc0000225u) {
			record(conflicts[i], status);
			record("module conflict or lookup error; cold restart required", existing);
			clear = 0;
		}
	}
	if (!clear) {
		/* nothing was started; leave instead of parking on a blank screen */
		if (log_file) { (void)NtClose(log_file); log_file = 0; }
		XamLoaderTerminateTitle();
	}
	if (clear) {
		HANDLE thread = 0;
		uint32_t id = 0;
		NTSTATUS status = ExCreateThread(&thread, 65536, &id, NULL,
			(void *)load_resident, NULL, 0x10000002);
		record("loader creation", (uint32_t)status);
		if (NT_SUCCESS(status)) {
			const int64_t timeout = -100000000;
			status = NtWaitForSingleObjectEx(thread, 0, 0, &timeout);
			record("loader join", (uint32_t)status);
			(void)NtClose(thread);
			if (status == 0 && __atomic_load_n(&finished, __ATOMIC_ACQUIRE)) {
				record("DLL load", load_result);
				record("handler initialization", initialization);
				record("DLL worker process", worker_process);
				if (!load_result && !initialization && worker_process == 2) {
					record("returning to dashboard; wait 90 seconds", 0);
					if (log_file) { (void)NtClose(log_file); log_file = 0; }
					XamLoaderTerminateTitle();
				}
			}
		}
	}
	record("test stopped; cold restart required", 0);
	if (log_file) { (void)NtClose(log_file); log_file = 0; }
	for (;;) {
		const int64_t second = -10000000;
		(void)KeDelayExecutionThread(0, 0, &second);
	}
}
