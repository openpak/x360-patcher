/* Title thread owns logging; the system worker reports through atomic words. */
#define OPENPAK_LOG_NAME "openpak-loader.log"
#include "plugin.c"

/* Xenia xboxkrnl_modules.cc / xboxkrnl_threading.cc and ordinal tables. */
extern NTSTATUS XexLoadImage(const char *path, uint32_t flags, uint32_t minimum_version, HANDLE *module);
extern NTSTATUS NtResumeThread(HANDLE thread, uint32_t *previous_suspend_count);

static uint32_t stage;
static uint32_t launch_status, launch_module, lookup_status, lookup_module, load_status, load_module;

static uint32_t probe_load(void *context)
{
	(void)context;
	__atomic_store_n(&stage, 2, __ATOMIC_RELEASE);
	HANDLE module = 0;
	launch_status = XexGetModuleHandle("launch.xex", &module);
	launch_module = module;
	__atomic_store_n(&stage, 3, __ATOMIC_RELEASE);
	module = 0;
	lookup_status = XexGetModuleHandle("openpak.xex", &module);
	lookup_module = module;
	__atomic_store_n(&stage, 4, __ATOMIC_RELEASE);
	if (lookup_status != 0 || !module) {
		load_status = (uint32_t)XexLoadImage("\\Device\\Mass0\\OpenPak\\openpak.xex", 8, 0, &module);
		load_module = module;
	}
	__atomic_store_n(&stage, 5, __ATOMIC_RELEASE);
	return 0;
}

static void probe_start(uint32_t (*entry)(void *), void *context)
{
	__atomic_store_n(&stage, 1, __ATOMIC_RELEASE);
	ExTerminateThread(entry(context));
}

void probe_entry(void)
{
	open_log();
	record("OpenPak loader diagnostic started", 3);
	HANDLE thread = 0;
	uint32_t id = 0;
	NTSTATUS status = ExCreateThread(&thread, 65536, &id, (void *)probe_start, (void *)probe_load, NULL, 3);
	record("ExCreateThread result", (uint32_t)status);
	record("created worker handle", thread);
	if (NT_SUCCESS(status)) {
		uint32_t previous_suspend = 0xFFFFFFFF;
		status = NtResumeThread(thread, &previous_suspend);
		record("NtResumeThread result", (uint32_t)status);
		record("previous suspend count", previous_suspend);
		uint32_t previous_stage = 0xFFFFFFFF;
		unsigned seconds = 0;
		for (;;) {
			const int64_t interval = -10000000;
			NTSTATUS wait = NtWaitForSingleObjectEx(thread, 0, 0, &interval);
			uint32_t current = __atomic_load_n(&stage, __ATOMIC_ACQUIRE);
			if (current != previous_stage) {
				record("worker stage", current);
				previous_stage = current;
			}
			if (wait == 0) {
				record("worker joined", 0);
				break;
			}
			if (++seconds == 10) {
				record("worker still pending; restart console if stuck", (uint32_t)wait);
			}
			/* Never unload title code underneath an outstanding system worker. */
			if (wait != 0x102)
				(void)KeDelayExecutionThread(0, 0, &interval);
		}
		record("DashLaunch lookup", launch_status);
		record("DashLaunch module", launch_module);
		record("OpenPak lookup", lookup_status);
		record("OpenPak module", lookup_module);
		record("XexLoadImage result (zero also when skipped)", load_status);
		record("loaded module", load_module);
		(void)NtClose(thread);
	}
	record("diagnostic finished; returning to dashboard", 0);
	if (log_file)
		(void)NtClose(log_file);
	XamLoaderTerminateTitle();
	for (;;) {
		const int64_t interval = -10000000;
		(void)KeDelayExecutionThread(0, 0, &interval);
	}
}
