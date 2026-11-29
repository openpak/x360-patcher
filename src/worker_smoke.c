#include "xsdk/kernel.h"
#include <stddef.h>
#include "worker_status.h"

extern uint32_t XamGetCurrentTitleId(void);
extern NTSTATUS NtQueryVirtualMemory(const void *address, void *information);

static WorkerStatus worker_status __attribute__((section(".worker_status"), used)) = {
	.magic = WORKER_STATUS_MAGIC,
	.io_status = 0xFFFFFFFF,
	.stack_query_status = 0xFFFFFFFF,
	.reopen_status = 0xFFFFFFFF,
	.final_write_status = 0xFFFFFFFF
};

static uint32_t worker_entry(void *context)
{
	(void)context;
	worker_status.worker_process = KeGetCurrentProcessType();
	uint32_t stack_pointer;
	__asm__ volatile("mr %0,1" : "=r"(stack_pointer));
	worker_status.stack_pointer = stack_pointer;
	worker_status.stack_query_status = (uint32_t)NtQueryVirtualMemory(
		(const void *)(uintptr_t)stack_pointer, worker_status.stack_memory);
#ifdef OPENPAK_TRANSITION_CONTROL
	static const char path[] = "\\Device\\Harddisk0\\Partition1\\openpak-delay-v20.log";
	static const char message[] = "OpenPak transition control v20 started\r\n";
#else
	static const char path[] = "\\Device\\Harddisk0\\Partition1\\openpak-delay-v19.log";
	static const char message[] = "OpenPak long delay control v19 started\r\n";
#endif
	ANSI_STRING name = { sizeof(path) - 1, sizeof(path), path };
	OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io;
	HANDLE file = 0;
	NTSTATUS status = NtCreateFile(&file, GENERIC_WRITE | SYNCHRONIZE, &attributes,
		&io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OVERWRITE_IF,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (NT_SUCCESS(status)) {
		status = NtWriteFile(file, 0, NULL, NULL, &io, message, sizeof(message) - 1, NULL);
		if (NT_SUCCESS(status)) {
			status = io.status;
			worker_status.bytes_written = io.information;
			if (NT_SUCCESS(status) && io.information != sizeof(message) - 1)
				status = (NTSTATUS)0xC0000001;
		}
	}
	worker_status.io_status = (uint32_t)status;
	if (file) {
		(void)NtClose(file);
		file = 0;
	}
	__atomic_store_n(&worker_status.ready, 1, __ATOMIC_RELEASE);
	const int64_t interval = -150000000;
	worker_status.delay_status = (uint32_t)KeDelayExecutionThread(0, 0, &interval);
	worker_status.woke = 1;
	status = NtCreateFile(&file, GENERIC_WRITE | SYNCHRONIZE, &attributes,
		&io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	worker_status.reopen_status = (uint32_t)status;
	if (NT_SUCCESS(status)) {
		static const char finished[] = "worker resumed after sleep\r\n";
		const uint64_t offset = sizeof(message) - 1;
		status = NtWriteFile(file, 0, NULL, NULL, &io, finished, sizeof(finished) - 1, &offset);
		if (NT_SUCCESS(status)) {
			status = io.status;
			worker_status.final_bytes = io.information;
			if (NT_SUCCESS(status) && io.information != sizeof(finished) - 1)
				status = (NTSTATUS)0xC0000001;
		}
		worker_status.final_write_status = (uint32_t)status;
		(void)NtClose(file);
	}
	__atomic_store_n(&worker_status.completed, 1, __ATOMIC_RELEASE);
	ExTerminateThread(0);
	return 0;
}

uint32_t openpak_entry(void *module, uint32_t reason, void *reserved)
{
	(void)module;
	(void)reserved;
	if (reason != 1)
		return 1;
	worker_status.attach_process = KeGetCurrentProcessType();
	HANDLE thread = 0;
	uint32_t thread_id = 0;
	NTSTATUS status = ExCreateThread(&thread, 65536, &thread_id, NULL,
		(void *)worker_entry, NULL, 0x10000002);
	if (!NT_SUCCESS(status))
		return 0;
	__atomic_store_n(&worker_status.thread, thread, __ATOMIC_RELEASE);
	return 1;
}
