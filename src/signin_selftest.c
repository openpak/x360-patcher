/* Exercise actual hook handlers against the kernel without installing them. */
#ifndef OPENPAK_LOG_NAME
#define OPENPAK_LOG_NAME "openpak-signin-selftest.log"
#endif
#ifndef SIGNIN_PROOF_PATH
#define SIGNIN_PROOF_PATH "\\Device\\Harddisk0\\Partition1\\OpenPak\\signin-proof.bin"
#endif
#include "plugin.c"
#include "signin_hooks.h"
#include "signin-public.h"

extern NTSTATUS XeKeysGetKey(uint16_t key, void *buffer, uint32_t *length);
extern NTSTATUS XeKeysConsolePrivateKeySign(const uint8_t *digest, SigninSignature *output);
extern void XeCryptRandom(void *buffer, uint32_t length);
extern void XeCryptSha(const void *, uint32_t, const void *, uint32_t,
	const void *, uint32_t, void *, uint32_t);

static NTSTATUS save_proof(const uint8_t *proof, uint32_t size)
{
	static const char path[] = SIGNIN_PROOF_PATH;
	ANSI_STRING name = {sizeof(path) - 1, sizeof(path), path};
	OBJECT_ATTRIBUTES attributes = {.name = &name};
	IO_STATUS_BLOCK io;
	HANDLE file = 0;
	NTSTATUS status = NtCreateFile(&file, GENERIC_WRITE | SYNCHRONIZE, &attributes,
		&io, NULL, FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (!NT_SUCCESS(status)) return status;
	status = NtWriteFile(file, 0, NULL, NULL, &io, proof, size, NULL);
	if (NT_SUCCESS(status)) status = io.status;
	if (NT_SUCCESS(status) && io.information != size) status = (NTSTATUS)0xC0000185;
	(void)NtClose(file);
	return status;
}

static NTSTATUS selftest(void)
{
	const KernelVersion *v = XboxKrnlVersion;
	if (!v || v->major != 2 || v->minor != 0 || v->build != 17559 || v->qfe != 0) {
		record("unsupported kernel", v ? v->build : 0); return (NTSTATUS)0xC00000BB;
	}
	SigninHooks hooks;
	int ready = signin_hooks_init(&hooks, &signin_provisioning, XeKeysGetKey, XeKeysConsolePrivateKeySign);
	record("hook handler initialization", (uint32_t)ready);
	if (!ready) return (NTSTATUS)0xC000000D;
	uint8_t key[SIGNIN_MACS_BYTES];
	uint32_t length = sizeof(key);
	NTSTATUS status = signin_get_key(&hooks, 0x41, key, &length);
	record("MACS public key handler", (uint32_t)status);
	record("MACS public key length", length);
	if (!NT_SUCCESS(status)) return status;
	if (length != sizeof(key)) return (NTSTATUS)0xC000000D;
	for (unsigned i = 0; i < sizeof(key); i++) {
		if (key[i] != signin_provisioning.macs_public_key[i]) {
			record("MACS public key mismatch", i); return (NTSTATUS)0xC000000D;
		}
	}
	uint8_t random[32], digest[20];
	XeCryptRandom(random, sizeof(random));
	unsigned any = 0;
	for (unsigned i = 0; i < sizeof(random); i++) any |= random[i];
	if (!any) { record("random source returned zero", 0); return (NTSTATUS)0xC0000001; }
	static const char domain[] = "OPENPAK-SIGNIN-HANDLER-1";
	XeCryptSha(domain, sizeof(domain)-1, random, sizeof(random), NULL, 0, digest, sizeof(digest));
	SigninSignature output;
	status = signin_sign(&hooks, digest, &output);
	record("console signature handler", (uint32_t)status);
	if (!NT_SUCCESS(status)) return status;
	uint8_t proof[8 + 20 + sizeof(output)];
	static const uint8_t magic[8] = {'O','P','S','T',0,0,0,1};
	for (unsigned i = 0; i < 8; i++) proof[i] = magic[i];
	for (unsigned i = 0; i < 20; i++) proof[8+i] = digest[i];
	const uint8_t *bytes = (const uint8_t *)&output;
	for (unsigned i = 0; i < sizeof(output); i++) proof[28+i] = bytes[i];
#ifdef OPENPAK_RESIDENT_SELFTEST
	/* The resident diagnostic saves only the later proof through XAM imports. */
	(void)proof;
	status = 0;
#else
	status = save_proof(proof, sizeof(proof));
#endif
	record("proof write", (uint32_t)status);
	return status;
}

#ifndef OPENPAK_RESIDENT_SELFTEST
void probe_entry(void)
{
	open_log();
	record("OpenPak sign-in handlers selftest; no hooks installed", 1);
	record("selftest result", (uint32_t)selftest());
	record("selftest finished; returning to dashboard", 0);
	if (log_file) { (void)NtClose(log_file); log_file = 0; }
	XamLoaderTerminateTitle();
	for (;;) {
		const int64_t second = -10000000;
		(void)KeDelayExecutionThread(0, 0, &second);
	}
}
#endif
