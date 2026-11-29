/* OpenPak console enrolment request: a manually launched title, never a plugin.
 *
 * Signs SHA1("OPENPAK-X360-ENROLL-2" || nonce || certificate) with the console's own key via
 * XeKeysConsolePrivateKeySign; the key stays in the hypervisor. Writes
 * Hdd:\OpenPak\enroll-request.bin (layout: x360-common/kdc/enroll.go) and
 * Hdd:\openpak-enroll.log, then returns to the dashboard. Reads no keyvault slot,
 * writes no NAND or flash, installs nothing and makes no network request. */
#include "xsdk/kernel.h"
#include <stddef.h>

#if !defined(__XSDK__) && !defined(OPENPAK_HOST_TEST)
#error "Build with the patched powerpc-xsdk-elf compiler"
#endif

enum { CERT_LEN = 0x1A8, SIG_LEN = 0x80, NONCE_LEN = 16, REQUEST_LEN = 0x240 };

typedef struct {
	uint8_t certificate[CERT_LEN];
	uint8_t signature[SIG_LEN];
} ConsoleSignature;

typedef struct {
	uint16_t major, minor, build, qfe;
} KernelVersion;
extern const KernelVersion *const XboxKrnlVersion;
extern void XeCryptRandom(void *buffer, uint32_t length);
extern void XeCryptSha(const void *a, uint32_t a_len, const void *b, uint32_t b_len, const void *c, uint32_t c_len,
	void *digest, uint32_t digest_len);
extern NTSTATUS XeKeysConsolePrivateKeySign(const uint8_t *hash, ConsoleSignature *output);
extern void XamLoaderTerminateTitle(void);

static const char domain[] = "OPENPAK-X360-ENROLL-2";
static uint8_t request[REQUEST_LEN];
static ConsoleSignature signed_output;
static char log_text[512];
static unsigned log_len;

static void note(const char *label, uint32_t value)
{
	while (*label && log_len < sizeof(log_text) - 12)
		log_text[log_len++] = *label++;
	if (log_len > sizeof(log_text) - 11)
		return;
	log_text[log_len++] = ' ';
	for (int shift = 28; shift >= 0; shift -= 4)
		log_text[log_len++] = "0123456789abcdef"[(value >> shift) & 15];
	log_text[log_len++] = '\n';
}

static NTSTATUS write_file(const char *path, const void *data, uint32_t size)
{
	uint16_t n = 0;
	while (path[n])
		n++;
	ANSI_STRING name = { n, (uint16_t)(n + 1), path };
	OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io;
	HANDLE file = 0;
	NTSTATUS status = NtCreateFile(&file, GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL,
		FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (!NT_SUCCESS(status))
		return status;
	status = NtWriteFile(file, 0, NULL, NULL, &io, data, size, NULL);
	if (NT_SUCCESS(status) && (!NT_SUCCESS(io.status) || io.information != size))
		status = (NTSTATUS)0xC0000185; /* STATUS_IO_DEVICE_ERROR: short write */
	(void)NtClose(file);
	return status;
}

/* Returns 0 when the request file was written. */
static uint32_t enroll(void)
{
	const KernelVersion *v = XboxKrnlVersion;
	note("OpenPak enrol request", 2);
	if (!v || v->major != 2 || v->minor != 0 || v->build != 17559 || v->qfe != 0) {
		note("unsupported kernel", v ? (uint32_t)v->build : 0);
		return 1;
	}
	uint8_t *nonce = request + 8, hash[20];
	XeCryptRandom(nonce, NONCE_LEN);
	uint8_t any = 0;
	for (unsigned i = 0; i < NONCE_LEN; i++)
		any |= nonce[i];
	if (!any) {
		note("random source returned zeros", 0);
		return 2;
	}
	XeCryptSha(domain, sizeof(domain) - 1, nonce, NONCE_LEN, NULL, 0, hash, sizeof(hash));
	/* Retail XAM 17559 caller 0x8167D410 checks signed status >= 0.
	 * Zero is success; Wharf's Boolean implementation is not the retail ABI. */
	NTSTATUS sign_status = XeKeysConsolePrivateKeySign(hash, &signed_output);
	note("XeKeysConsolePrivateKeySign", (uint32_t)sign_status);
	if (!NT_SUCCESS(sign_status))
		return 3;
	const uint8_t *cert = signed_output.certificate;
	note("certificate size", (uint32_t)cert[0] << 8 | cert[1]);
	if (cert[0] != 0x01 || cert[1] != 0xA8)
		return 4;
	/* Obtain the certificate first, then bind all its bytes into the actual
	 * enrollment signature. Reject a changed signer/certificate between calls. */
	for (unsigned i = 0; i < CERT_LEN; i++)
		request[0x18 + i] = cert[i];
	XeCryptSha(domain, sizeof(domain) - 1, nonce, NONCE_LEN,
		request + 0x18, CERT_LEN, hash, sizeof(hash));
	sign_status = XeKeysConsolePrivateKeySign(hash, &signed_output);
	note("bound certificate signing", (uint32_t)sign_status);
	if (!NT_SUCCESS(sign_status))
		return 3;
	for (unsigned i = 0; i < CERT_LEN; i++)
		if (signed_output.certificate[i] != request[0x18 + i])
			return 6;
	note("console id high", (uint32_t)cert[2] << 24 | cert[3] << 16 | cert[4] << 8 | cert[5]);
	static const uint8_t magic[8] = { 'O', 'P', 'X', 'E', 0, 0, 0, 2 };
	for (unsigned i = 0; i < 8; i++)
		request[i] = magic[i];
	for (unsigned i = 0; i < CERT_LEN; i++)
		request[0x18 + i] = cert[i];
	for (unsigned i = 0; i < SIG_LEN; i++)
		request[0x18 + CERT_LEN + i] = signed_output.signature[i];
	NTSTATUS status = write_file("\\Device\\Harddisk0\\Partition1\\OpenPak\\enroll-request.bin", request, REQUEST_LEN);
	note("request write", (uint32_t)status);
	return NT_SUCCESS(status) ? 0 : 5;
}

#ifndef OPENPAK_HOST_TEST
void probe_entry(void)
{
	note("result", enroll());
	(void)write_file("\\Device\\Harddisk0\\Partition1\\openpak-enroll.log", log_text, log_len);
	XamLoaderTerminateTitle();
	for (;;) {
		const int64_t second = -10000000;
		(void)KeDelayExecutionThread(0, 0, &second);
	}
}
#endif
