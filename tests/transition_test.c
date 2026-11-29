#define OPENPAK_HOST_TEST 1
#include "../src/worker_status.h"
static WorkerStatus test_state;
#undef WORKER_STATUS_ADDRESS
#define WORKER_STATUS_ADDRESS ((uintptr_t)&test_state)
#include "../src/transition_probe.c"
#include <assert.h>
#include <setjmp.h>
#include <string.h>

static jmp_buf result;
static int create_fail, join_timeout, stale_module, load_fail;
static unsigned delay_calls;
static KernelVersion version = {2, 0, 17559, 0};
const KernelVersion *const XboxKrnlVersion = &version;
uint32_t XamGetCurrentTitleId(void) { return 0; }
NTSTATUS DbgPrint(const char *format, ...) { return 0; }
void ExTerminateThread(uint32_t code) { assert(code == 0); }
void XamLoaderTerminateTitle(void) { longjmp(result, 1); }
NTSTATUS NtClose(HANDLE handle) { return 0; }
uint32_t XexGetModuleHandle(const char *name, HANDLE *handle)
{
	*handle = stale_module ? 99 : 0;
	return stale_module ? 0 : (NTSTATUS)0xC0000225;
}
NTSTATUS XexLoadImage(const char *path, uint32_t flags, uint32_t version_min, HANDLE *module)
{
	assert(flags == 8 && strstr(path, "openpak-transition-worker.xex"));
	*module = load_fail ? 0 : 123;
	return load_fail ? (NTSTATUS)0xC000007B : 0;
}
NTSTATUS ExCreateThread(HANDLE *handle, uint32_t stack, uint32_t *id,
	void *startup, void *entry, void *context, uint32_t flags)
{
	assert(!startup && flags == 0x10000002 && stack == 65536);
	if (create_fail) return -1;
	*handle = 55;
	((uint32_t (*)(void *))entry)(context);
	return 0;
}
NTSTATUS NtWaitForSingleObjectEx(HANDLE handle, uint32_t mode, uint32_t alertable,
	const int64_t *timeout) { return join_timeout ? 0x102 : 0; }
NTSTATUS KeDelayExecutionThread(uint32_t mode, uint32_t alertable, const int64_t *delay)
{
	if (*delay == -10000000) longjmp(result, 2);
	assert(*delay == -1000000 && ++delay_calls <= 50);
	return 0;
}
NTSTATUS NtCreateFile(HANDLE *file, uint32_t access, const OBJECT_ATTRIBUTES *attributes,
	IO_STATUS_BLOCK *io, const uint64_t *size, uint32_t attrs, uint32_t share,
	uint32_t disposition, uint32_t options) { *file = 45; return 0; }
NTSTATUS NtWriteFile(HANDLE file, HANDLE event, void *apc, void *context,
	IO_STATUS_BLOCK *io, const void *buffer, uint32_t bytes, const uint64_t *offset)
{
	io->status = 0;
	io->information = bytes;
	return 0;
}

static void reset(void)
{
	test_state = (WorkerStatus){.magic = WORKER_STATUS_MAGIC, .ready = 1,
		.thread = 77, .bytes_written = 40, .worker_process = 2};
	load_status = initial_io = 0xFFFFFFFF;
	ready = initial_bytes = process = loader_finished = 0;
	log_file = events = delay_calls = 0;
	create_fail = join_timeout = stale_module = load_fail = 0;
}
static void run(int expected)
{
	int outcome = setjmp(result);
	if (!outcome) probe_entry();
	assert(outcome == expected);
}
int main(void)
{
	reset(); run(1);
	reset(); create_fail = 1; run(2);
	reset(); join_timeout = 1; run(2);
	reset(); stale_module = 1; run(2);
	reset(); load_fail = 1; run(2);
	reset(); test_state.magic = 0; run(2);
	reset(); test_state.ready = 0; run(2); assert(delay_calls == 50);
	reset(); test_state.io_status = 0xC0000022; run(2);
	reset(); test_state.bytes_written = 1; run(2);
	reset(); test_state.worker_process = 1; run(2);
	return 0;
}
