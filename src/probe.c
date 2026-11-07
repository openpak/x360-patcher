/* Reuse the exact kernel-only logger being diagnosed, with a separate log name.
 * This executable is a title; openpak_entry is not its entry point. */
#define OPENPAK_LOG_NAME "openpak-loader.log"
#include "plugin.c"

/* Xenia xboxkrnl_modules.cc and its ordinal table. LOAD_DLL = 8; no TITLE_PROCESS
 * bit. XeUnshackle uses a system thread to load system DLLs. */
extern NTSTATUS XexLoadImage(const char *path, uint32_t flags, uint32_t minimum_version, HANDLE *module);

static uint32_t probe_load(void *context)
{
	(void)context;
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
	return 0;
}

void probe_entry(void)
{
	open_log();
	record("OpenPak loader diagnostic started", 1);
	HANDLE thread = 0;
	uint32_t id;
	NTSTATUS status = ExCreateThread(&thread, 65536, &id, (void *)thread_start, (void *)probe_load, NULL, 2);
	if (NT_SUCCESS(status)) {
		/* Only this thread and the joined worker use the diagnostic logger. */
		(void)NtWaitForSingleObjectEx(thread, 0, 0, NULL);
		(void)NtClose(thread);
	} else {
		record("diagnostic thread failed", (uint32_t)status);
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
