/* Title thread owns logging; workers only bump atomic words. */
#define OPENPAK_LOG_NAME "openpak-loader.log"
#include "plugin.c"
#include "worker_status.h"

/* Xenia xboxkrnl_modules.cc / xboxkrnl_threading.cc and ordinal tables. */
extern NTSTATUS NtResumeThread(HANDLE thread, uint32_t *previous_suspend_count);
extern NTSTATUS XexLoadImage(const char *path, uint32_t flags, uint32_t minimum_version, HANDLE *module);

/* Which ExCreateThread flags actually run title code: 0 = title thread (proven by
 * the SDK milestone-2 run), 2 = system thread (plugin path), 3 = system + suspended. */
/* Run 2 (2026-11-09): 0 ran; 2 and 3 never ran title code. Only 0 stays. */
static const uint32_t cases[] = { 0, 0x10000002 };
static uint32_t ran[2];
static uint32_t system_load_status = 0xFFFFFFFF;
static HANDLE system_module;
static uint32_t dll_worker_wait = 0xFFFFFFFF;
static uint32_t dll_worker_completed;
static uint32_t dll_worker_io_status = 0xFFFFFFFF;
static uint32_t dll_worker_bytes;
static uint32_t dll_worker_title;
static uint32_t dll_worker_title_completed;
static uint32_t dll_worker_delay_status = 0xFFFFFFFF;
static uint32_t loader_process;
static uint32_t attach_process;
static uint32_t worker_process;
static uint32_t module_base;
static uint32_t module_size;
static uint32_t module_flags;
static uint32_t module_load_flags;
static uint32_t worker_stack_pointer;
static uint32_t stack_query_status = 0xFFFFFFFF;
static uint32_t stack_memory[7];
static uint32_t worker_woke;
static uint32_t reopen_status = 0xFFFFFFFF;
static uint32_t final_write_status = 0xFFFFFFFF;
static uint32_t final_bytes;

static uint32_t probe_worker(void *context)
{
	if (context == &ran[1]) {
		loader_process = KeGetCurrentProcessType();
		NTSTATUS status = XexLoadImage("\\Device\\Harddisk0\\Partition1\\OpenPak\\openpak-worker-smoke.xex",
			8, 0, &system_module);
		__atomic_store_n(&system_load_status, (uint32_t)status, __ATOMIC_RELEASE);
		if (NT_SUCCESS(status) && system_module) {
			const uint32_t *metadata = (const uint32_t *)(uintptr_t)system_module;
			module_base = metadata[7];
			module_size = metadata[8];
			module_flags = metadata[13];
			module_load_flags = metadata[19];
			WorkerStatus *worker_status = (WorkerStatus *)(uintptr_t)WORKER_STATUS_ADDRESS;
			if (module_base == OPENPAK_DLL_BASE && worker_status->magic == WORKER_STATUS_MAGIC) {
				HANDLE thread = __atomic_load_n(&worker_status->thread, __ATOMIC_ACQUIRE);
				const int64_t timeout = -250000000;
				dll_worker_wait = (uint32_t)NtWaitForSingleObjectEx(thread, 0, 0, &timeout);
				dll_worker_completed = __atomic_load_n(&worker_status->completed, __ATOMIC_ACQUIRE);
				if (dll_worker_wait == 0) {
					worker_woke = worker_status->woke;
					reopen_status = worker_status->reopen_status;
					final_write_status = worker_status->final_write_status;
					final_bytes = worker_status->final_bytes;
					dll_worker_io_status = worker_status->io_status;
					dll_worker_bytes = worker_status->bytes_written;
					dll_worker_title = worker_status->title_id;
					dll_worker_title_completed = worker_status->title_query_completed;
					dll_worker_delay_status = worker_status->delay_status;
					attach_process = worker_status->attach_process;
					worker_process = worker_status->worker_process;
					worker_stack_pointer = worker_status->stack_pointer;
					stack_query_status = worker_status->stack_query_status;
					for (unsigned field = 0; field < 7; field++)
						stack_memory[field] = worker_status->stack_memory[field];
				}
				(void)NtClose(thread);
				__atomic_store_n(&worker_status->thread, 0, __ATOMIC_RELEASE);
			}
		}
	}
	__atomic_store_n((uint32_t *)context, 1, __ATOMIC_RELEASE);
	ExTerminateThread(0);
	return 0;
}

static void probe_start(uint32_t (*entry)(void *), void *context)
{
	ExTerminateThread(entry(context));
}

void probe_entry(void)
{
	open_log();
	record("OpenPak long delay control started", 19);
	record("title process type", KeGetCurrentProcessType());
	HANDLE module = 0;
	record("DashLaunch lookup", XexGetModuleHandle("launch.xex", &module));
	record("DashLaunch module", module);
	if (module) {
		const uint32_t *metadata = (const uint32_t *)(uintptr_t)module;
		record("DashLaunch image base", metadata[7]);
		record("DashLaunch image size", metadata[8]);
		record("DashLaunch flags", metadata[13]);
		record("DashLaunch load flags", metadata[19]);
	}
	module = 0;
	record("OpenPak lookup", XexGetModuleHandle("openpak-worker-smoke.xex", &module));
	record("OpenPak module", module);
	if (!module) {
		const char *path = "\\Device\\Harddisk0\\Partition1\\OpenPak\\openpak-worker-smoke.xex";
		uint16_t path_length = (uint16_t)length(path);
		ANSI_STRING name = { path_length, (uint16_t)(path_length + 1), path };
		OBJECT_ATTRIBUTES attributes = { .name = &name };
		IO_STATUS_BLOCK io;
		HANDLE file = 0;
		NTSTATUS access_status = NtCreateFile(&file, GENERIC_READ | SYNCHRONIZE,
			&attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
			FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
		record("module file read access", (uint32_t)access_status);
		if (NT_SUCCESS(access_status))
			(void)NtClose(file);
		if (!NT_SUCCESS(access_status)) {
			record("smoke file unavailable; returning", (uint32_t)access_status);
			(void)NtClose(log_file);
			XamLoaderTerminateTitle();
			return;
		}
	}

	unsigned stuck = 0;
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		HANDLE thread = 0;
		uint32_t id = 0;
		record("case flags", cases[i]);
		NTSTATUS status =
			ExCreateThread(&thread, 65536, &id, i ? NULL : (void *)probe_start,
				(void *)probe_worker, &ran[i], cases[i]);
		record("  ExCreateThread", (uint32_t)status);
		if (!NT_SUCCESS(status))
			continue;
		if (cases[i] & 1) {
			uint32_t previous = 0xFFFFFFFF;
			record("  NtResumeThread", (uint32_t)NtResumeThread(thread, &previous));
		}
		const int64_t second = -10000000;
		NTSTATUS wait = 0x102;
		for (unsigned s = 0; s < 30 && wait == 0x102; s++)
			wait = NtWaitForSingleObjectEx(thread, 0, 0, &second);
		record("  ran", __atomic_load_n(&ran[i], __ATOMIC_ACQUIRE));
		record("  wait", (uint32_t)wait);
		if (i) {
			if (wait == 0 && dll_worker_wait != 0)
				stuck++;
			if (wait == 0) {
				record("DLL worker woke", worker_woke);
				record("DLL reopen status", reopen_status);
				record("DLL final write status", final_write_status);
				record("DLL final bytes", final_bytes);
				record("loader process type", loader_process);
				record("DLL attach process type", attach_process);
				record("DLL worker process type", worker_process);
				record("DLL worker stack pointer", worker_stack_pointer);
				record("stack memory query status", stack_query_status);
				if (stack_query_status == 0) {
					record("stack region base", stack_memory[0]);
					record("stack allocation base", stack_memory[1]);
					record("stack allocation protection", stack_memory[2]);
					record("stack region size", stack_memory[3]);
					record("stack state", stack_memory[4]);
					record("stack protection", stack_memory[5]);
					record("stack type", stack_memory[6]);
				}
				record("DLL image base", module_base);
				record("DLL image size", module_size);
				record("DLL flags", module_flags);
				record("DLL load flags", module_load_flags);
				record("DLL worker wait", dll_worker_wait);
				record("DLL worker completed", dll_worker_completed);
				record("DLL worker file status", dll_worker_io_status);
				record("DLL worker bytes written", dll_worker_bytes);
				record("DLL worker title queries completed", dll_worker_title_completed);
				record("DLL worker delay status", dll_worker_delay_status);
				record("DLL worker title ID", dll_worker_title);
			}
			record("system thread load result", __atomic_load_n(&system_load_status, __ATOMIC_ACQUIRE));
			record("system thread module", system_module);
		}
		if (wait == 0)
			(void)NtClose(thread);
		else
			stuck++;
	}
	record("stuck workers", stuck);
	/* Never unload title code underneath a worker that may still start. */
	if (!stuck) {
		record("diagnostic finished; returning to dashboard", 0);
		(void)NtClose(log_file);
		XamLoaderTerminateTitle();
	}
	record("worker pending; cold restart the console", 0);
	if (log_file)
		(void)NtClose(log_file);
	for (;;) {
		const int64_t interval = -10000000;
		(void)KeDelayExecutionThread(0, 0, &interval);
	}
}
