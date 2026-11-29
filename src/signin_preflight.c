/* Manual, read-only preflight for the owned 17559 XAM import candidates.
 * No hooks, executable writes, network operations or resident worker. */
#define OPENPAK_LOG_NAME "openpak-signin-preflight.log"
#include "plugin.c"
#include "signin_thunk.h"

static void inspect_import(uint32_t base, uint32_t size, HANDLE kernel,
	const char *name, uint32_t address, uint32_t ordinal)
{
	record(name, address);
	if (address < base || size < 16 || address - base > size - 16) {
		record("candidate outside XAM; skipped", 0);
		return;
	}
	void *export = NULL;
	NTSTATUS status = XexGetProcedureAddress(kernel, ordinal, &export);
	record("export lookup status", (uint32_t)status);
	record("resolved kernel export", (uint32_t)(uintptr_t)export);
	if (!NT_SUCCESS(status) || !export)
		return;
	const volatile uint32_t *source = (const volatile uint32_t *)(uintptr_t)address;
	uint32_t words[4];
	for (unsigned i = 0; i < 4; i++) {
		words[i] = source[i];
		record("import instruction", words[i]);
	}
	uint32_t target = 0;
	int decoded = signin_thunk_target(words, &target);
	record("recognized loader thunk", (uint32_t)decoded);
	record("decoded target", target);
	record("target matches kernel export", decoded && target == (uint32_t)(uintptr_t)export);
}

void probe_entry(void)
{
	open_log();
	record("OpenPak sign-in preflight; no patches", 1);
	const KernelVersion *v = XboxKrnlVersion;
	if (!v || v->major != 2 || v->minor != 0 || v->build != 17559 || v->qfe != 0) {
		record("unsupported kernel", v ? v->build : 0);
	} else {
		HANDLE xam = 0, kernel = 0;
		uint32_t xs = XexGetModuleHandle("xam.xex", &xam);
		uint32_t ks = XexGetModuleHandle("xboxkrnl.exe", &kernel);
		record("XAM lookup status", xs);
		record("kernel lookup status", ks);
		if (!xs && !ks && xam && kernel) {
			const uint32_t *metadata = (const uint32_t *)(uintptr_t)xam;
			uint32_t base = metadata[7], size = metadata[8];
			record("XAM image base", base);
			record("XAM image size", size);
			if (base == 0x815f0000u && size >= 0x4824b4u && size <= 0x1000000u) {
				inspect_import(base, size, kernel, "XeKeysGetKey candidate", 0x81a72264u, 0x244);
				inspect_import(base, size, kernel, "XeKeysConsolePrivateKeySign candidate", 0x81a724a4u, 0x256);
			} else {
				record("unexpected XAM layout; skipped", 0);
			}
		}
	}
	record("preflight finished; returning to dashboard", 0);
	if (log_file) { (void)NtClose(log_file); log_file = 0; }
	XamLoaderTerminateTitle();
	for (;;) {
		const int64_t second = -10000000;
		(void)KeDelayExecutionThread(0, 0, &second);
	}
}
