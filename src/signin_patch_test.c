/* Tests code publication only in this disposable title. Reads XAM padding. */
#define OPENPAK_LOG_NAME "openpak-signin-patch-test.log"
#include "plugin.c"
#include "signin_patch.h"

extern uint32_t signin_patch_original(void);
extern uint32_t signin_patch_target(void);
extern uint32_t signin_patch_relay[4];
extern uint32_t MmQueryAddressProtect(const void *address);
extern void MmSetAddressProtect(void *address, uint32_t bytes, uint32_t protection);
extern void KeSweepIcacheRange(void *address, uint32_t bytes);
extern uint32_t KeIpiGenericCall(uint32_t (*callback)(uint32_t), uint32_t context);
extern NTSTATUS NtFreeVirtualMemory(void **base, uint32_t *bytes,
	uint32_t free_type, uint32_t process);
static uint32_t ipi_count __attribute__((aligned(128)));

/* Dedicated, unused assembly stub in this disposable title's loaded .text.
 * Unlike v10, no call targets ordinary allocated memory. */
static void test_image_stub(void)
{
	volatile uint32_t *stub = signin_patch_relay;
	uint32_t saved[4];
	record("image stub baseline call", signin_patch_original());
	record("image stub address", (uint32_t)(uintptr_t)stub);
	if ((uintptr_t)stub & 127u) { record("image stub alignment rejected", 0); return; }
	for (unsigned i = 0; i < 4; i++) {
		saved[i] = stub[i];
		if (saved[i] != 0x60000000u) { record("image stub contents rejected", i); return; }
	}
	record("image stub write entering", 0);
	stub[0] = 0x38600022u;
	stub[1] = 0x4e800020u;
	__asm__ volatile("sync" ::: "memory");
	int written = stub[0] == 0x38600022u && stub[1] == 0x4e800020u &&
		stub[2] == saved[2] && stub[3] == saved[3];
	record("image stub write verified", written);
	if (written) {
		record("image stub cache sweep entering", 0);
		KeSweepIcacheRange((void *)stub, 16);
		record("image stub cache sweep returned", 0);
		record("image stub call entering", 0);
		uint32_t result = ((uint32_t (*)(void))(uintptr_t)stub)();
		record("image stub call returned", result);
	}
	record("image stub restore entering", 0);
	for (unsigned i = 0; i < 4; i++) stub[i] = saved[i];
	__asm__ volatile("sync" ::: "memory");
	int restored = 1;
	for (unsigned i = 0; i < 4; i++) restored &= stub[i] == saved[i];
	KeSweepIcacheRange((void *)stub, 16);
	record("image stub restore verified", restored);
	record("image stub final baseline", signin_patch_original());
}
static uint32_t image_round_count __attribute__((aligned(128)));
static uint32_t image_round_failures __attribute__((aligned(128)));

/* All executed addresses belong to this title's loaded image. */
static uint32_t image_round_callback(uint32_t expected)
{
	KeSweepIcacheRange(signin_patch_relay, 16);
	KeSweepIcacheRange((void *)(uintptr_t)signin_patch_original, 8);
	uint32_t result = signin_patch_original();
	if (result != expected)
		__atomic_fetch_add(&image_round_failures, 1, __ATOMIC_SEQ_CST);
	__atomic_fetch_add(&image_round_count, 1, __ATOMIC_SEQ_CST);
	return result;
}

static int image_round(uint32_t expected)
{
	__atomic_store_n(&image_round_count, 0, __ATOMIC_SEQ_CST);
	__atomic_store_n(&image_round_failures, 0, __ATOMIC_SEQ_CST);
	record("image round entering; expected", expected);
	uint32_t result = KeIpiGenericCall(image_round_callback, expected);
	uint32_t count = __atomic_load_n(&image_round_count, __ATOMIC_SEQ_CST);
	uint32_t failures = __atomic_load_n(&image_round_failures, __ATOMIC_SEQ_CST);
	record("image round returned", result);
	record("image round processor count", count);
	record("image round processor failures", failures);
	return result == expected && count == 6 && !failures;
}

static void test_image_branch(void)
{
	volatile uint32_t *entry = (volatile uint32_t *)(uintptr_t)signin_patch_original;
	volatile uint32_t *stub = signin_patch_relay;
	uint32_t relay[4], branch;
	if (entry[0] != 0x38600011u || entry[1] != 0x4e800020u ||
	    !signin_make_branch((uint32_t)(uintptr_t)entry, (uint32_t)(uintptr_t)stub, &branch) ||
	    !signin_make_relay((uint32_t)(uintptr_t)signin_patch_target, relay)) {
		record("image branch layout rejected", 0); return;
	}
	for (unsigned i = 0; i < 4; i++) {
		if (stub[i] != 0x60000000u) { record("image relay contents rejected", i); return; }
	}
	if (!image_round(17)) return;
	record("image relay write entering", 0);
	for (unsigned i = 0; i < 4; i++) stub[i] = relay[i];
	__asm__ volatile("sync" ::: "memory");
	int valid = 1;
	for (unsigned i = 0; i < 4; i++) valid &= stub[i] == relay[i];
	record("image relay write verified", valid);
	/* Publish the relay to all CPUs before the entry can refer to it. */
	if (valid && image_round(17)) {
		uint32_t expected = 0x38600011u;
		record("image branch publication entering", branch);
		int patched = __atomic_compare_exchange_n(entry, &expected, branch, 0,
			__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
		record("image branch published", patched);
		if (patched) {
			int redirected = image_round(34);
			expected = branch;
			record("image branch restoration entering", 0);
			int restored = __atomic_compare_exchange_n(entry, &expected, 0x38600011u, 0,
				__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
			record("image branch restored", restored);
			/* Keep the relay intact if the entry still references it. */
			if (!restored) return;
			int verified = image_round(17);
			record("image branch test passed", redirected && verified);
			if (!verified) return;
		}
	}
	for (unsigned i = 0; i < 4; i++) stub[i] = 0x60000000u;
	__asm__ volatile("sync" ::: "memory");
	valid = 1;
	for (unsigned i = 0; i < 4; i++) valid &= stub[i] == 0x60000000u;
	record("image relay restored", valid);
	(void)image_round(17);
}

static uint32_t ipi_bad_context;

/* At IPI level: no logging, file I/O, waiting, allocation or loader calls. */
static uint32_t cache_probe_callback(uint32_t context)
{
	if (context != 0x4f504950u) __atomic_store_n(&ipi_bad_context, 1, __ATOMIC_RELAXED);
	KeSweepIcacheRange((void *)(uintptr_t)signin_patch_original, 8);
	__atomic_fetch_add(&ipi_count, 1, __ATOMIC_SEQ_CST);
	return context;
}

static void test_cache_rendezvous(void)
{
	record("IPI cache test baseline", signin_patch_original());
	__atomic_store_n(&ipi_count, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&ipi_bad_context, 0, __ATOMIC_RELAXED);
	uint32_t result = KeIpiGenericCall(cache_probe_callback, 0x4f504950u);
	record("IPI returned context", result);
	record("IPI callback count", __atomic_load_n(&ipi_count, __ATOMIC_SEQ_CST));
	record("IPI invalid context", __atomic_load_n(&ipi_bad_context, __ATOMIC_SEQ_CST));
	record("IPI cache test unchanged call", signin_patch_original());
}

/* Keep allocated-code execution at normal thread level. The v9 IPI test
 * did not establish whether the title allocation is usable on other CPUs. */
static int publication_round(void *page, uint32_t expected)
{
	record("local publication expected", expected);
	__asm__ volatile("sync" ::: "memory");
	record("local cache sweep entering", (uint32_t)(uintptr_t)page);
	KeSweepIcacheRange(page, 64);
	record("local cache sweep returned", 0);
	record("local allocated call entering", (uint32_t)(uintptr_t)page);
	uint32_t result = ((uint32_t (*)(void))page)();
	record("local allocated call returned", result);
	return result == expected;
}

/* Only freshly allocated memory is written. No loaded image is changed. */
static void test_allocated_publication(void)
{
	void *page = NULL;
	uint32_t bytes = 0x1000;
	NTSTATUS allocation = NtAllocateVirtualMemory(&page, &bytes, 0x3000, 0x40, 0);
	record("virtual executable allocation status", (uint32_t)allocation);
	record("virtual executable allocation size", bytes);
	record("allocated executable page", (uint32_t)(uintptr_t)page);
	if (!NT_SUCCESS(allocation)) {
		/* A plain data allocation distinguishes execute-protection rejection
		 * from a general allocation/API failure. Never execute this control. */
		page = NULL; bytes = 0x1000;
		allocation = NtAllocateVirtualMemory(&page, &bytes, 0x3000, 0x04, 0);
		record("virtual data control allocation status", (uint32_t)allocation);
		if (NT_SUCCESS(allocation) && page) {
			record("virtual data control protection", MmQueryAddressProtect(page));
			bytes = 0;
			record("virtual data control release status",
				(uint32_t)NtFreeVirtualMemory(&page, &bytes, 0x8000, 0));
		}
		return;
	}
	if (!page) return;
	uint32_t protection = MmQueryAddressProtect(page);
	record("allocated executable protection", protection);
	if ((protection & 0xff) != 0x40) goto release;
	volatile uint32_t *words = page;
	uint32_t branch, relay[4];
	uint32_t base = (uint32_t)(uintptr_t)page;
	if (!signin_make_branch(base, base + 16, &branch) ||
	    !signin_make_relay(base + 32, relay)) goto release;
	record("allocated page write entering", base);
	words[0] = 0x38600011u; words[1] = 0x4e800020u;
	for (unsigned i = 0; i < 4; i++) words[4+i] = relay[i];
	words[8] = 0x38600022u; words[9] = 0x4e800020u;
	__asm__ volatile("sync" ::: "memory");
	int valid = words[0] == 0x38600011u && words[1] == 0x4e800020u &&
		words[8] == 0x38600022u && words[9] == 0x4e800020u;
	for (unsigned i = 0; i < 4; i++) valid &= words[4+i] == relay[i];
	record("allocated page write verified", valid);
	if (!valid || !publication_round(page, 17)) goto release;
	uint32_t expected = 0x38600011u;
	int patched = __atomic_compare_exchange_n(words, &expected, branch, 0,
		__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	record("allocated page branch published", (uint32_t)patched);
	if (!patched) goto release;
	int redirected = publication_round(page, 34);
	expected = branch;
	int restored = __atomic_compare_exchange_n(words, &expected, 0x38600011u, 0,
		__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	record("allocated page branch restored", (uint32_t)restored);
	int verified = restored ? publication_round(page, 17) : 0;
	record("allocated publication passed", redirected && verified);
release:
	/* All calls have returned before the allocation is freed. */
	bytes = 0;
	record("allocated page release status", (uint32_t)NtFreeVirtualMemory(&page, &bytes, 0x8000, 0));
}
extern NTSTATUS NtProtectVirtualMemory(void **address, uint32_t *bytes,
	uint32_t protection, uint32_t *old_protection, uint32_t debug_memory);

static NTSTATUS capture_code_file(const char *path, uint32_t address, uint32_t bytes)
{
	/* File I/O must not DMA directly from the encrypted executable mapping.
	 * Materialize CPU-visible bytes in ordinary title data first. */
	static uint8_t capture[0x6000] __attribute__((aligned(128)));
	if (!bytes || bytes > sizeof(capture)) return (NTSTATUS)0xc000000d;
	const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)address;
	for (uint32_t i = 0; i < bytes; i++) capture[i] = source[i];
	if (address == 0x80080000u) {
		const uint32_t offsets[] = {0x1bd0, 0x3560};
		for (unsigned i = 0; i < 2; i++) {
			uint32_t offset = offsets[i];
			uint32_t word = (uint32_t)capture[offset] << 24 |
				(uint32_t)capture[offset+1] << 16 |
				(uint32_t)capture[offset+2] << 8 | capture[offset+3];
			record("buffered export first instruction", word);
			if (word != 0x7d8802a6u) return (NTSTATUS)0xc000007b;
		}
	}
	uint16_t n = (uint16_t)length(path);
	ANSI_STRING name = {n, (uint16_t)(n + 1), path};
	OBJECT_ATTRIBUTES attributes = {.name = &name};
	IO_STATUS_BLOCK io;
	HANDLE file = 0;
	NTSTATUS status = NtCreateFile(&file, GENERIC_WRITE | SYNCHRONIZE, &attributes,
		&io, NULL, FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (!NT_SUCCESS(status)) return status;
	status = NtWriteFile(file, 0, NULL, NULL, &io, capture, bytes, NULL);
	if (NT_SUCCESS(status)) status = io.status;
	if (NT_SUCCESS(status) && io.information != bytes) status = (NTSTATUS)0xc0000185;
	(void)NtClose(file);
	return status;
}

static void capture_protection_exports(void)
{
	HANDLE module = 0;
	if (XexGetModuleHandle("xboxkrnl.exe", &module) || !module) return;
	const uint32_t *metadata = (const uint32_t *)(uintptr_t)module;
	uint32_t base = metadata[7], size = metadata[8];
	record("kernel image base", base);
	record("kernel image size", size);
	int pinned = size <= 0x1000000u &&
		signin_image_contains(base, size, 0x80080000u, 0x6000u) &&
		signin_image_contains(base, size, 0x80070000u, 0x2000u);
	const uint32_t ordinals[] = {0xc7, 0xe1};
	for (unsigned i = 0; i < 2; i++) {
		void *address = NULL;
		NTSTATUS status = XexGetProcedureAddress(module, ordinals[i], &address);
		record("protection export ordinal", ordinals[i]);
		record("protection export lookup", (uint32_t)status);
		uint32_t pointer = (uint32_t)(uintptr_t)address;
		record("protection export address", pointer);
		if (!NT_SUCCESS(status) || pointer != (i == 0 ? 0x80081bd0u : 0x80083560u)) pinned = 0;
		if (!NT_SUCCESS(status) || !address || !signin_image_contains(base, size, pointer, 64))
			continue;
		const volatile uint32_t *code = (const volatile uint32_t *)address;
		for (unsigned j = 0; j < 16; j++) record("protection export instruction", code[j]);
	}
	/* Reject unreadable or non-code pages even when within the image. */
	for (uint32_t page = 0x80070000u; pinned && page < 0x80086000u; page += 0x1000u) {
		if (page >= 0x80072000u && page < 0x80080000u) continue;
		uint32_t protection = MmQueryAddressProtect((const void *)(uintptr_t)page);
		if (protection != 0x20 && protection != 0x40 && protection != 0x80) {
			record("capture page rejected", page);
			record("capture page protection", protection);
			pinned = 0;
		}
	}
	if (pinned) {
		record("protection code capture", (uint32_t)capture_code_file(
			"\\Device\\Harddisk0\\Partition1\\OpenPak\\protection-code-80080000.bin", 0x80080000u, 0x6000));
		record("protection helper capture", (uint32_t)capture_code_file(
			"\\Device\\Harddisk0\\Partition1\\OpenPak\\protection-helper-80070000.bin", 0x80070000u, 0x2000));
	} else record("kernel layout differs; code capture skipped", 0);
}

static void capture_xam_padding(void)
{
	HANDLE module = 0;
	uint32_t status = XexGetModuleHandle("xam.xex", &module);
	record("XAM lookup", status);
	if (status || !module) return;
	const uint32_t *metadata = (const uint32_t *)(uintptr_t)module;
	if (metadata[7] != 0x815f0000u || metadata[8] != 0x610000u) {
		record("unexpected XAM image; padding not read", metadata[7]); return;
	}
	/* Beyond .text VirtualSize, inside its raw alignment padding. No writes. */
	const volatile uint8_t *padding = (const volatile uint8_t *)(uintptr_t)0x81a76a88u;
	unsigned nonzero = 0;
	for (unsigned i = 0; i < 0x178; i++) nonzero += padding[i] != 0;
	record("XAM text padding nonzero bytes", nonzero);
	record("XAM key import protection", MmQueryAddressProtect((const void *)0x81a72264u));
	record("XAM signer import protection", MmQueryAddressProtect((const void *)0x81a724a4u));
	record("XAM relay padding protection", MmQueryAddressProtect((const void *)0x81a76a90u));
}

/* The captured XAM PE .text ends at 81A76A88; raw alignment padding ends
 * at 81A76C00. No import points here. Require the entire padding to be zero. */
#define XAM_TEST_STUB 0x81a76a90u
static uint32_t xam_stub_callback(uint32_t execute)
{
	KeSweepIcacheRange((void *)(uintptr_t)XAM_TEST_STUB, 16);
	uint32_t result = execute ? ((uint32_t (*)(void))(uintptr_t)XAM_TEST_STUB)() : 0;
	if (result != (execute ? 34u : 0u))
		__atomic_fetch_add(&image_round_failures, 1, __ATOMIC_SEQ_CST);
	__atomic_fetch_add(&image_round_count, 1, __ATOMIC_SEQ_CST);
	return result;
}

static int xam_stub_round(uint32_t execute)
{
	__atomic_store_n(&image_round_count, 0, __ATOMIC_SEQ_CST);
	__atomic_store_n(&image_round_failures, 0, __ATOMIC_SEQ_CST);
	record("XAM padding round entering; execute", execute);
	uint32_t result = KeIpiGenericCall(xam_stub_callback, execute);
	uint32_t count = __atomic_load_n(&image_round_count, __ATOMIC_SEQ_CST);
	uint32_t failures = __atomic_load_n(&image_round_failures, __ATOMIC_SEQ_CST);
	record("XAM padding round result", result);
	record("XAM padding processor count", count);
	record("XAM padding processor failures", failures);
	return count == 6 && !failures && result == (execute ? 34u : 0u);
}

static void test_xam_padding(void)
{
	HANDLE module = 0;
	if (XexGetModuleHandle("xam.xex", &module) || !module) {
		record("XAM padding module unavailable", 0); return;
	}
	const uint32_t *metadata = (const uint32_t *)(uintptr_t)module;
	if (metadata[7] != 0x815f0000u || metadata[8] != 0x610000u) {
		record("XAM padding image pin rejected", 0); return;
	}
	const volatile uint8_t *padding = (const volatile uint8_t *)(uintptr_t)0x81a76a88u;
	for (unsigned i = 0; i < 0x178; i++) {
		if (padding[i]) { record("XAM padding not empty; skipped", i); return; }
	}
	if (MmQueryAddressProtect((void *)(uintptr_t)XAM_TEST_STUB) != 0x20) {
		record("XAM padding protection differs; skipped", 0); return;
	}
	volatile uint32_t *stub = (volatile uint32_t *)(uintptr_t)XAM_TEST_STUB;
	record("XAM padding write entering", XAM_TEST_STUB);
	stub[0] = 0x38600022u; stub[1] = 0x4e800020u;
	__asm__ volatile("sync" ::: "memory");
	int valid = stub[0] == 0x38600022u && stub[1] == 0x4e800020u && !stub[2] && !stub[3];
	record("XAM padding write verified", valid);
	int executed = valid ? xam_stub_round(1) : 0;
	/* No live import references the stub; the IPI call joined all executions. */
	record("XAM padding restoration entering", 0);
	stub[0] = 0; stub[1] = 0;
	__asm__ volatile("sync" ::: "memory");
	int restored = 1;
	for (unsigned i = 0; i < 0x178; i++) restored &= padding[i] == 0;
	record("XAM padding restoration verified", restored);
	int flushed = xam_stub_round(0); /* Never execute restored zero bytes. */
	record("XAM padding test passed", executed && restored && flushed);
}

#define XAM_KEY_THUNK 0x81a72264u
static uint32_t import_flush_callback(uint32_t address)
{
	KeSweepIcacheRange((void *)(uintptr_t)XAM_TEST_STUB, 32);
	KeSweepIcacheRange((void *)(uintptr_t)address, 16);
	__atomic_fetch_add(&image_round_count, 1, __ATOMIC_SEQ_CST);
	return address;
}

static int flush_import(uint32_t address)
{
	__atomic_store_n(&image_round_count, 0, __ATOMIC_SEQ_CST);
	(void)KeIpiGenericCall(import_flush_callback, address);
	uint32_t count = __atomic_load_n(&image_round_count, __ATOMIC_SEQ_CST);
	record("import flush processor count", count);
	return count == 6;
}

static void test_key_import_passthrough(void)
{
	HANDLE module = 0;
	if (XexGetModuleHandle("xam.xex", &module) || !module) return;
	const uint32_t *metadata = (const uint32_t *)(uintptr_t)module;
	if (metadata[7] != 0x815f0000u || metadata[8] != 0x610000u) {
		record("key import image pin rejected", 0); return;
	}
	volatile uint32_t *entry = (volatile uint32_t *)(uintptr_t)XAM_KEY_THUNK;
	const uint32_t original[4] = {0x3d608011u,0x396b8ee0u,0x7d6903a6u,0x4e800420u};
	for (unsigned i = 0; i < 4; i++) {
		if (entry[i] != original[i]) { record("key import pin rejected", i); return; }
	}
	HANDLE kernel = 0; void *target = NULL;
	if (XexGetModuleHandle("xboxkrnl.exe", &kernel) || !kernel ||
	    XexGetProcedureAddress(kernel, 0x244, &target) ||
	    (uint32_t)(uintptr_t)target != 0x80108ee0u) {
		record("key kernel export pin rejected", 0); return;
	}
	uint32_t relay[4], branch;
	if (!signin_make_relay((uint32_t)(uintptr_t)target, relay) ||
	    !signin_make_branch(XAM_KEY_THUNK, XAM_TEST_STUB, &branch)) return;
	volatile uint32_t *stub = (volatile uint32_t *)(uintptr_t)XAM_TEST_STUB;
	int empty = 1, existing = 1;
	for (unsigned i = 0; i < 4; i++) { empty &= stub[i] == 0; existing &= stub[i] == relay[i]; }
	if (!empty && !existing) { record("key relay occupied; skipped", 0); return; }
	typedef NTSTATUS (*GetKey)(uint16_t, void *, uint32_t *);
	uint8_t before[272], after[272];
	uint32_t before_size = sizeof(before), after_size = sizeof(after);
	NTSTATUS status = ((GetKey)target)(0x41, before, &before_size);
	record("key baseline status", (uint32_t)status);
	record("key baseline bytes", before_size);
	if (!NT_SUCCESS(status) || before_size != sizeof(before)) return;
	record("key relay publication entering", 0);
	for (unsigned i = 0; i < 4; i++) stub[i] = relay[i];
	__asm__ volatile("sync" ::: "memory");
	for (unsigned i = 0; i < 4; i++) {
		if (stub[i] != relay[i]) { record("key relay verification failed", i); return; }
	}
	if (!flush_import(XAM_KEY_THUNK)) return;
	uint32_t expected = original[0];
	record("key import publication entering", branch);
	int patched = __atomic_compare_exchange_n(entry, &expected, branch, 0,
		__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	record("key import published", patched);
	if (!patched) return;
	int flushed = flush_import(XAM_KEY_THUNK);
	int matches = 0;
	if (flushed) {
		record("key passthrough call entering", 0);
		status = ((GetKey)(uintptr_t)XAM_KEY_THUNK)(0x41, after, &after_size);
		record("key passthrough status", (uint32_t)status);
		record("key passthrough bytes", after_size);
		matches = NT_SUCCESS(status) && after_size == before_size;
		if (matches) for (unsigned i = 0; i < sizeof(before); i++) matches &= before[i] == after[i];
		record("key passthrough public key matches", matches);
	}
	expected = branch;
	record("key import restoration entering", 0);
	int restored = __atomic_compare_exchange_n(entry, &expected, original[0], 0,
		__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	record("key import restored", restored);
	int restored_flush = flush_import(XAM_KEY_THUNK);
	int verified = restored;
	for (unsigned i = 0; i < 4; i++) verified &= entry[i] == original[i];
	record("key import original words verified", verified);
	/* Keep the self-contained kernel relay: an interrupted XAM caller may
	 * still resume in it. It contains no pointers into this disposable title. */
	record("key passthrough relay retained until reboot", XAM_TEST_STUB);
	record("key import passthrough passed", matches && verified && restored_flush);
}

#define XAM_SIGN_TEST_STUB 0x81a76aa0u
static void test_sign_import_passthrough(void)
{
	HANDLE module = 0;
	if (XexGetModuleHandle("xam.xex", &module) || !module) return;
	const uint32_t *metadata = (const uint32_t *)(uintptr_t)module;
	if (metadata[7] != 0x815f0000u || metadata[8] != 0x610000u) {
		record("sign import image pin rejected", 0); return;
	}
	volatile uint32_t *entry = (volatile uint32_t *)(uintptr_t)0x81a724a4u;
	const uint32_t original[4] = {0x3d608011u,0x396b9b98u,0x7d6903a6u,0x4e800420u};
	for (unsigned i = 0; i < 4; i++) {
		if (entry[i] != original[i]) { record("sign import pin rejected", i); return; }
	}
	HANDLE kernel = 0; void *target = NULL;
	if (XexGetModuleHandle("xboxkrnl.exe", &kernel) || !kernel ||
	    XexGetProcedureAddress(kernel, 0x256, &target) ||
	    (uint32_t)(uintptr_t)target != 0x80109b98u) {
		record("sign kernel export pin rejected", 0); return;
	}
	uint32_t relay[4], branch;
	if (!signin_make_relay((uint32_t)(uintptr_t)target, relay) ||
	    !signin_make_branch(0x81a724a4u, XAM_SIGN_TEST_STUB, &branch)) return;
	volatile uint32_t *stub = (volatile uint32_t *)(uintptr_t)XAM_SIGN_TEST_STUB;
	int empty = 1, existing = 1;
	for (unsigned i = 0; i < 4; i++) { empty &= stub[i] == 0; existing &= stub[i] == relay[i]; }
	if (!empty && !existing) { record("sign relay occupied; skipped", 0); return; }
	typedef NTSTATUS (*Sign)(const uint8_t *, void *);
	/* Domain-labelled test digest; no caller-supplied data or secret extraction. */
	const uint8_t digest[20] = {'O','P','E','N','P','A','K','-','S','I','G','N','-','T','E','S','T',0,0,15};
	uint8_t before[552], after[552];
	for (unsigned i = 0; i < sizeof(before); i++) {
		((volatile uint8_t *)before)[i] = 0; ((volatile uint8_t *)after)[i] = 0;
	}
	NTSTATUS status = ((Sign)target)(digest, before);
	record("sign baseline status", (uint32_t)status);
	if (!NT_SUCCESS(status)) return;
	record("sign relay publication entering", 0);
	for (unsigned i = 0; i < 4; i++) stub[i] = relay[i];
	__asm__ volatile("sync" ::: "memory");
	for (unsigned i = 0; i < 4; i++) {
		if (stub[i] != relay[i]) { record("sign relay verification failed", i); return; }
	}
	if (!flush_import(0x81a724a4u)) return;
	uint32_t expected = original[0];
	record("sign import publication entering", branch);
	int patched = __atomic_compare_exchange_n(entry, &expected, branch, 0,
		__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	record("sign import published", patched);
	if (!patched) return;
	int flushed = flush_import(0x81a724a4u);
	int matches = 0;
	if (flushed) {
		record("sign passthrough call entering", 0);
		status = ((Sign)(uintptr_t)0x81a724a4u)(digest, after);
		record("sign passthrough status", (uint32_t)status);
		matches = NT_SUCCESS(status);
		if (matches) for (unsigned i = 0; i < 424; i++) matches &= before[i] == after[i];
		record("sign passthrough certificate matches", matches);
	}
	expected = branch;
	record("sign import restoration entering", 0);
	int restored = __atomic_compare_exchange_n(entry, &expected, original[0], 0,
		__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	record("sign import restored", restored);
	int restored_flush = flush_import(0x81a724a4u);
	int verified = restored;
	for (unsigned i = 0; i < 4; i++) verified &= entry[i] == original[i];
	record("sign import original words verified", verified);
	/* Keep the self-contained kernel relay: an interrupted XAM caller may
	 * still resume in it. It contains no pointers into this disposable title. */
	record("sign passthrough relay retained until reboot", XAM_SIGN_TEST_STUB);
	if (matches && verified && restored_flush) {
		uint8_t proof[20 + sizeof(after)];
		for (unsigned i = 0; i < 20; i++) proof[i] = digest[i];
		for (unsigned i = 0; i < sizeof(after); i++) proof[20+i] = after[i];
		NTSTATUS saved = capture_code_file(
			"\\Device\\Harddisk0\\Partition1\\OpenPak\\signin-import-proof.bin",
			(uint32_t)(uintptr_t)proof, sizeof(proof));
		record("sign import proof saved", (uint32_t)saved);
		matches = NT_SUCCESS(saved);
	}
	record("sign import passthrough passed", matches && verified && restored_flush);
}

static void capture_image_routines(void)
{
	HANDLE module = 0;
	if (XexGetModuleHandle("xboxkrnl.exe", &module) || !module) return;
	const uint32_t *metadata = (const uint32_t *)(uintptr_t)module;
	uint32_t base = metadata[7], size = metadata[8];
	static const struct { uint32_t ordinal; const char *path; } captures[] = {
		{0xba, "\\Device\\Harddisk0\\Partition1\\OpenPak\\physical-allocator.bin"},
		{0xcc, "\\Device\\Harddisk0\\Partition1\\OpenPak\\virtual-allocator.bin"}
	};
	if (base != 0x80040000u || size != 0x1b0000u) {
		record("unexpected kernel image; routine capture skipped", base); return;
	}
	/* Target is the branch destination captured in MmQueryAddressProtect.
	 * Read only a bounded executable window; no hypervisor state is accessed. */
	uint32_t helper = 0x8007f978u;
	if (signin_image_contains(base, size, helper, 0x400) &&
	    MmQueryAddressProtect((const void *)(uintptr_t)helper) == 0x20) {
		record("image query helper address", helper);
		record("image query helper first word", *(const volatile uint32_t *)(uintptr_t)helper);
		record("image query helper capture", (uint32_t)capture_code_file(
			"\\Device\\Harddisk0\\Partition1\\OpenPak\\image-query-helper.bin", helper, 0x400));
	}
	for (unsigned i = 0; i < sizeof(captures)/sizeof(captures[0]); i++) {
		void *entry = NULL;
		NTSTATUS status = XexGetProcedureAddress(module, captures[i].ordinal, &entry);
		uint32_t address = (uint32_t)(uintptr_t)entry;
		record("image routine ordinal", captures[i].ordinal);
		record("image routine address", address);
		if (!NT_SUCCESS(status) || (address & 3) || !signin_image_contains(base,size,address,0x1000)) {
			record("image routine range rejected", (uint32_t)status); continue;
		}
		int valid = 1;
		for (uint32_t page = address & ~0xfffu; page <= (address + 0xfffu) / 0x1000u * 0x1000u; page += 0x1000u) {
			uint32_t protection = MmQueryAddressProtect((const void *)(uintptr_t)page);
			if (protection != 0x20 && protection != 0x40 && protection != 0x80) valid = 0;
		}
		if (!valid) { record("image routine page rejected", address); continue; }
		record("image routine first word", *(const volatile uint32_t *)entry);
		record("image routine capture status", (uint32_t)capture_code_file(captures[i].path,address,0x1000));
	}
}

static void test_publication(void)
{
	volatile uint32_t *entry = (volatile uint32_t *)(uintptr_t)signin_patch_original;
	uint32_t original = *entry, branch, relay[4];
	record("baseline call", signin_patch_original());
	if (original != 0x38600011u || !signin_make_branch((uint32_t)(uintptr_t)entry,
	    (uint32_t)(uintptr_t)signin_patch_relay, &branch) ||
	    !signin_make_relay((uint32_t)(uintptr_t)signin_patch_target, relay)) {
		record("unexpected private probe layout", original); return;
	}
	void *start = (void *)((uintptr_t)entry & ~(uintptr_t)0xfff);
	/* Assembly keeps all three probes in one page. */
	if (((uintptr_t)signin_patch_relay & ~(uintptr_t)0xfff) != (uintptr_t)start) {
		record("probe spans pages; skipped", 0); return;
	}
	uint32_t before = MmQueryAddressProtect(start);
	record("private probe original protection", before);
	if (!before) return;
	MmSetAddressProtect(start, 0x1000, 0x40); /* PAGE_EXECUTE_READWRITE */
	uint32_t writable = MmQueryAddressProtect(start);
	record("private probe writable protection", writable);
	int used_virtual_api = 0;
	if ((writable & 0xff) != 0x40) {
		void *region = start;
		uint32_t size = 0x1000, previous = 0;
		NTSTATUS status = NtProtectVirtualMemory(&region, &size, 0x40, &previous, 0);
		record("NtProtectVirtualMemory status", (uint32_t)status);
		record("NtProtect returned base", (uint32_t)(uintptr_t)region);
		record("NtProtect returned size", size);
		record("NtProtect previous protection", previous);
		used_virtual_api = NT_SUCCESS(status);
		writable = MmQueryAddressProtect(start);
		record("private probe virtual protection", writable);
	}
	if ((writable & 0xff) != 0x40) {
		MmSetAddressProtect(start, 0x1000, before);
		record("executable write protection unavailable; skipped", 0);
		capture_protection_exports();
		return;
	}
	for (unsigned i = 0; i < 4; i++) ((volatile uint32_t *)signin_patch_relay)[i] = relay[i];
	__asm__ volatile("sync" ::: "memory");
	KeSweepIcacheRange(signin_patch_relay, 16);
	uint32_t expected = original;
	int patched = __atomic_compare_exchange_n(entry, &expected, branch, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	record("single instruction publication", (uint32_t)patched);
	if (patched) {
		KeSweepIcacheRange((void *)entry, 4);
		record("redirected call", signin_patch_original());
		expected = branch;
		int restored = __atomic_compare_exchange_n(entry, &expected, original, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
		record("single instruction restore", (uint32_t)restored);
		KeSweepIcacheRange((void *)entry, 4);
		if (restored) record("restored call", signin_patch_original());
	}
	if (used_virtual_api) {
		void *region = start;
		uint32_t size = 0x1000, previous = 0;
		record("NtProtect restore status", (uint32_t)NtProtectVirtualMemory(&region, &size, before, &previous, 0));
	} else MmSetAddressProtect(start, 0x1000, before);
	record("private probe restored protection", MmQueryAddressProtect(start));
}

void probe_entry(void)
{
	open_log();
	record("OpenPak XAM signer separate-relay test", 16);
	const KernelVersion *v = XboxKrnlVersion;
	if (v && v->major == 2 && v->minor == 0 && v->build == 17559 && v->qfe == 0) {
		capture_xam_padding();
		(void)test_cache_rendezvous;
		(void)capture_image_routines;
		(void)test_allocated_publication;
		(void)test_image_stub;
		(void)test_image_branch;
		(void)test_xam_padding;
		(void)test_key_import_passthrough;
		test_sign_import_passthrough();
		(void)capture_protection_exports;
		/* Retain the earlier probe for a later evidence-based revision. */
		(void)test_publication;
	} else record("unsupported kernel", v ? v->build : 0);
	record("publication test finished", 0);
	if (log_file) { (void)NtClose(log_file); log_file = 0; }
	XamLoaderTerminateTitle();
	for (;;) { const int64_t second = -10000000; (void)KeDelayExecutionThread(0,0,&second); }
}
