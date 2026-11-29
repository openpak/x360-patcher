#define OPENPAK_HOST_TEST 1
#include "../src/plugin.c"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static KernelVersion version = { 2, 0, 17559, 0 };
const KernelVersion *const XboxKrnlVersion = &version;
static int create_failure, disk_failure, write_failure, waits, closes, sleeps, opens;
static unsigned title_calls, writes;
static char output[40000];

NTSTATUS DbgPrint(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	vsnprintf(output + strlen(output), sizeof(output) - strlen(output), format, args);
	va_end(args);
	return 0;
}
NTSTATUS ExCreateThread(
	HANDLE *handle, uint32_t stack, uint32_t *id, void *startup, void *entry, void *context, uint32_t flags)
{
	assert(flags == 2 && stack == 65536 && startup && entry && !context);
	if (create_failure)
		return -1;
	*handle = 123;
	return 0;
}
void ExTerminateThread(uint32_t code)
{
	assert(code == 0);
}
NTSTATUS NtClose(HANDLE handle)
{
	closes++;
	return 0;
}
NTSTATUS NtWaitForSingleObjectEx(HANDLE handle, uint32_t mode, uint32_t alertable, const int64_t *timeout)
{
	assert(__atomic_load_n(&stopping, __ATOMIC_ACQUIRE) == 1);
	waits++;
	return 0;
}
NTSTATUS NtCreateFile(HANDLE *file, uint32_t access, const OBJECT_ATTRIBUTES *attributes, IO_STATUS_BLOCK *io,
	const uint64_t *size, uint32_t attrs, uint32_t share, uint32_t disposition, uint32_t options)
{
	opens++;
	assert(attributes->root_directory == 0);
	assert(strstr(attributes->name->pointer, "\\Device\\") == attributes->name->pointer);
	assert(disposition == FILE_OVERWRITE_IF && share == FILE_SHARE_READ);
	if (disk_failure)
		return -1;
	*file = 456;
	return 0;
}
NTSTATUS NtWriteFile(HANDLE file, HANDLE event, void *apc, void *context, IO_STATUS_BLOCK *io, const void *buffer,
	uint32_t bytes, const uint64_t *offset)
{
	writes++;
	assert(bytes < 96);
	io->status = 0;
	io->information = write_failure ? bytes - 1 : bytes;
	return 0;
}
uint32_t XamGetCurrentTitleId(void)
{
	static const uint32_t titles[] = { 0xFFFE07D1, 0xFFFE07D1, 0x12345678, 0xFFFE07D1 };
	return titles[title_calls++ % 4];
}
NTSTATUS KeDelayExecutionThread(uint32_t mode, uint32_t alertable, const int64_t *interval)
{
	assert(*interval == -10000000);
	if (++sleeps == 4)
		__atomic_store_n(&stopping, 1, __ATOMIC_RELEASE);
	return 0;
}
static void reset(void)
{
	worker = log_file = stopping = events = 0;
	create_failure = disk_failure = write_failure = waits = closes = sleeps = opens = 0;
	title_calls = writes = 0;
	output[0] = 0;
	version.build = 17559;
}
int main(void)
{
	reset();
	assert(openpak_entry(NULL, PROCESS_ATTACH, NULL) == 1 && worker == 123);
	monitor(NULL);
	assert(strstr(output, "initial title fffe07d1"));
	assert(strstr(output, "title transition 12345678"));
	assert(strstr(output, "title transition fffe07d1"));
	assert(writes == 8 && title_calls == 4);
	assert(openpak_entry(NULL, PROCESS_DETACH, NULL) == 1 && waits == 1 && worker == 0);
	reset();
	create_failure = 1;
	assert(openpak_entry(NULL, PROCESS_ATTACH, NULL) == 0 && worker == 0);
	reset();
	version.build = 17489;
	monitor(NULL);
	assert(title_calls == 0 && strstr(output, "unsupported kernel"));
	reset();
	disk_failure = 1;
	monitor(NULL);
	assert(opens == 4 && writes == 0 && strstr(output, "title transition"));
	reset();
	write_failure = 1;
	monitor(NULL);
	assert(writes == 1 && closes == 1 && strstr(output, "log write failed"));
	reset();
	for (unsigned i = 0; i < MAX_EVENTS + 10; i++)
		record("bounded", i);
	assert(events == MAX_EVENTS);
	puts("plugin lifecycle, transitions, unsupported kernel, I/O failures and log cap: PASS");
	return 0;
}
