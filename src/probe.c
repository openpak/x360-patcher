/* Reuse the exact kernel-only logger being diagnosed, with a separate log name.
 * This executable is a title; openpak_entry is not its entry point. */
#define OPENPAK_LOG_NAME "openpak-loader.log"
#include "plugin.c"

/* Xenia xboxkrnl_modules.cc and its ordinal table. LOAD_DLL = 8; no TITLE_PROCESS
 * bit. XeUnshackle uses a system thread to load system DLLs. */
extern NTSTATUS XexLoadImage(const char *path, uint32_t flags, uint32_t minimum_version, HANDLE *module);

extern NTSTATUS NtResumeThread(HANDLE thread, uint32_t *previous_suspend_count);

static uint32_t probe_load(void *context)
{
	(void)context;
	open_log();
	record("system worker entered; before module lookup", 2);
	HANDLE module = 0;
	NTSTATUS status = XexGetModuleHandle("launch.xex", &module);
	record("DashLaunch lookup", (uint32_t)status);
	record("DashLaunch module", module);
	module = 0;
	status = XexGetModuleHandle("openpak.xex", &module);
	record("OpenPak lookup", (uint32_t)status);
	record("OpenPak module", module);
	if (!NT_SUCCESS(status) || !module) {
		record("loading USB module; flags", 8);
		status = XexLoadImage("\\Device\\Mass0\\OpenPak\\openpak.xex", 8, 0, &module);
		record("XexLoadImage result", (uint32_t)status);
		record("loaded module", module);
	}
	record("worker finished", 0);
	if (log_file) {
		(void)NtClose(log_file);
		log_file = 0;
	}
	return 0;
}

void probe_entry(void)
{
	open_log();
	record("OpenPak loader diagnostic started", 2);
	HANDLE thread = 0;
	uint32_t id;
	NTSTATUS status = ExCreateThread(&thread, 65536, &id, (void *)thread_start, (void *)probe_load, NULL, 3);
	record("ExCreateThread result", (uint32_t)status);
	record("created worker handle", thread);
	/* No file handle crosses the title/system process boundary. Create suspended
	 * so these records are closed before the worker opens its own log. */
	if (log_file) {
		(void)NtClose(log_file);
		log_file = 0;
	}
	if (NT_SUCCESS(status)) {
		status = NtResumeThread(thread, NULL);
		if (NT_SUCCESS(status))
			(void)NtWaitForSingleObjectEx(thread, 0, 0, NULL);
		(void)NtClose(thread);
	}
	XamLoaderTerminateTitle();
	for (;;) {
		const int64_t interval = -10000000;
		(void)KeDelayExecutionThread(0, 0, &interval);
	}
}
