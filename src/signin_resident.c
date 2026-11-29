/* Same no-SystemFlags packaging and system-thread lifetime as the passed V20
 * control. Exercise the sign-in handlers after the launching title has exited. */
#define OPENPAK_RESIDENT_SELFTEST 1
#define OPENPAK_LOG_NAME "openpak-signin-v19-resident.log"
#define SIGNIN_PROOF_PATH "\\Device\\Harddisk0\\Partition1\\OpenPak\\signin-resident-hook-proof.bin"
#define openpak_entry unused_monitor_entry
#include "signin_selftest.c"
#undef openpak_entry
#include "signin_resident.h"
#include "signin_resident_patch.h"
#include "signin_dns.h"

static SigninResidentState resident __attribute__((section(".worker_status"), used)) = {
	.magic = SIGNIN_RESIDENT_MAGIC,
	.initialization_status = 0xffffffffu,
	.result = 0xffffffffu
};

static uint32_t resident_test(void *context)
{
	(void)context;
	resident.process = KeGetCurrentProcessType();
	open_log();
	record("OpenPak resident XAM hooks diagnostic", 19);
	record("worker process", resident.process);
	const KernelVersion *v = XboxKrnlVersion;
	int valid = v && v->major == 2 && v->minor == 0 && v->build == 17559 && v->qfe == 0 &&
		log_file && resident.process == 2 &&
		signin_hooks_init(&resident_hooks, &signin_provisioning, XeKeysGetKey, XeKeysConsolePrivateKeySign);
	resident.initialization_status = valid ? 0 : 0xc000000du;
	record("initialization status", resident.initialization_status);
	if (log_file) { (void)NtClose(log_file); log_file = 0; }
	__atomic_store_n(&resident.ready, 1, __ATOMIC_RELEASE);
	if (valid) {
		const int64_t interval = -150000000;
		NTSTATUS status = KeDelayExecutionThread(0, 0, &interval);
		open_log();
		record("OpenPak resident hooks after launcher exit", 19);
		record("post-transition delay", (uint32_t)status);
		if (!log_file) status = (NTSTATUS)0xc0000185;
		if (NT_SUCCESS(status)) {
			record("post-delay title", XamGetCurrentTitleId());
			if (XamGetCurrentTitleId() != 0xfffe07d1u) status = (NTSTATUS)0xc000000d;
			else status = selftest(); /* Validate enrolled identity before any import change. */
			if (NT_SUCCESS(status)) {
				int installed = install_resident_imports();
				record("resident import installation", installed);
				if (!installed) status = (NTSTATUS)0xc000000d;
				else {
					status = resident_import_proof();
					if (NT_SUCCESS(status) && !setup_runtime_dns()) status = (NTSTATUS)0xc0000001;
					record("resident hooked import proof", (uint32_t)status);
					if (!NT_SUCCESS(status)) {
						__atomic_store_n(&hooks_enabled, 0, __ATOMIC_RELEASE);
						record("resident import rollback", signin_unpublish_pair(publications, resident_flush));
					}
				}
			}
			record("resident active hooks", __atomic_load_n(&hooks_enabled, __ATOMIC_ACQUIRE));
			record("resident key handler calls", __atomic_load_n(&hook_key_calls, __ATOMIC_RELAXED));
			record("resident sign handler calls", __atomic_load_n(&hook_sign_calls, __ATOMIC_RELAXED));
		}
		resident.result = (uint32_t)status;
	} else resident.result = resident.initialization_status;
	record("resident handler result", resident.result);
	if (log_file) { (void)NtClose(log_file); log_file = 0; }
	__atomic_store_n(&resident.completed, 1, __ATOMIC_RELEASE);
	ExTerminateThread(0);
	return 0;
}

uint32_t openpak_entry(void *module, uint32_t reason, void *reserved)
{
	(void)module; (void)reserved;
	if (reason != 1) return 1;
	HANDLE thread = 0;
	uint32_t id = 0;
	NTSTATUS status = ExCreateThread(&thread, 65536, &id, NULL,
		(void *)resident_test, NULL, 0x10000002);
	if (!NT_SUCCESS(status)) return 0;
	(void)NtClose(thread);
	return 1;
}
