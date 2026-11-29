#define OPENPAK_HOST_TEST 1
#include "../src/signin_resident.h"
static SigninResidentState test_state;
#undef WORKER_STATUS_ADDRESS
#define WORKER_STATUS_ADDRESS ((uintptr_t)&test_state)
#include "../src/signin_resident_loader.c"
#include <assert.h>
#include <setjmp.h>
#include <string.h>

static uint32_t metadata[20];
static jmp_buf outcome;
static int create_failure, join_timeout, conflict, lookup_error, load_failure;
static unsigned delays, loads;
static KernelVersion version = {2,0,17559,0};
const KernelVersion *const XboxKrnlVersion = &version;
uint32_t XamGetCurrentTitleId(void) { return 0; }
NTSTATUS DbgPrint(const char *format, ...) { return 0; }
void ExTerminateThread(uint32_t code) { assert(!code); }
void XamLoaderTerminateTitle(void) { longjmp(outcome, 1); }
NTSTATUS NtClose(HANDLE handle) { return 0; }
uint32_t XexGetModuleHandle(const char *name, HANDLE *module)
{
	*module = conflict ? 99 : 0;
	return lookup_error ? 0xc0000001u : conflict ? 0 : 0xc0000225u;
}
NTSTATUS XexLoadImage(const char *path, uint32_t flags, uint32_t minimum, HANDLE *module)
{
	assert(flags == 8 && strstr(path, "openpak-signin-resident.xex"));
	assert((uintptr_t)metadata <= UINT32_MAX);
	loads++;
	*module = (HANDLE)(uintptr_t)metadata;
	return load_failure ? (NTSTATUS)0xc000007b : 0;
}
NTSTATUS ExCreateThread(HANDLE *handle, uint32_t stack, uint32_t *id, void *startup,
	void *entry, void *context, uint32_t flags)
{
	assert(!startup && flags == 0x10000002 && stack == 65536);
	if (create_failure) return -1;
	*handle = 55;
	((uint32_t (*)(void *))entry)(context);
	return 0;
}
NTSTATUS NtWaitForSingleObjectEx(HANDLE h, uint32_t mode, uint32_t alert, const int64_t *timeout)
{ return join_timeout ? 0x102 : 0; }
NTSTATUS KeDelayExecutionThread(uint32_t mode, uint32_t alert, const int64_t *delay)
{
	if (*delay == -10000000) longjmp(outcome, 2);
	assert(*delay == -1000000 && ++delays <= 50); return 0;
}
NTSTATUS NtCreateFile(HANDLE *file, uint32_t access, const OBJECT_ATTRIBUTES *attributes,
	IO_STATUS_BLOCK *io, const uint64_t *size, uint32_t attrs, uint32_t share,
	uint32_t disposition, uint32_t options) { *file = 45; return 0; }
NTSTATUS NtWriteFile(HANDLE file, HANDLE event, void *apc, void *context,
	IO_STATUS_BLOCK *io, const void *buffer, uint32_t bytes, const uint64_t *offset)
{ io->status = 0; io->information = bytes; return 0; }
static void reset(void)
{
	test_state = (SigninResidentState){.magic=SIGNIN_RESIDENT_MAGIC,.ready=1,.process=2};
	metadata[7] = OPENPAK_DLL_BASE; metadata[8] = 0x21000;
	finished = worker_process = 0; load_result = initialization = 0xffffffffu;
	log_file = events = delays = loads = 0;
	create_failure = join_timeout = conflict = lookup_error = load_failure = 0;
}
static void run(int expected)
{
	int value = setjmp(outcome);
	if (!value) probe_entry();
	assert(value == expected);
}
int main(void)
{
	reset(); run(1);
	reset(); create_failure=1; run(2);
	reset(); join_timeout=1; run(2);
	reset(); conflict=1; run(2); assert(!loads);
	reset(); lookup_error=1; run(2); assert(!loads);
	reset(); load_failure=1; run(2);
	reset(); metadata[7]=0x92000000; run(2);
	reset(); metadata[8]=0x1000; run(2);
	reset(); test_state.magic=0; run(2);
	reset(); test_state.ready=0; run(2); assert(delays==50);
	reset(); test_state.initialization_status=0xc000000d; run(2);
	reset(); test_state.process=1; run(2);
	return 0;
}
