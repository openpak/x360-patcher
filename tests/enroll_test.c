#define OPENPAK_HOST_TEST 1
#include "../src/enroll.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static KernelVersion version = { 2, 0, 17559, 0 };
const KernelVersion *const XboxKrnlVersion = &version;
static int zero_random, sign_fails, bad_cert, short_write, changed_cert, second_sign_fails, sign_calls;
static uint8_t written[REQUEST_LEN], sha_input[512], signed_hash[20];
static uint32_t written_len, sha_len;
static char written_path[128];

void XeCryptRandom(void *buffer, uint32_t length)
{
	for (uint32_t i = 0; i < length; i++)
		((uint8_t *)buffer)[i] = zero_random ? 0 : (uint8_t)(0xA0 + i);
}
void XeCryptSha(const void *a, uint32_t a_len, const void *b, uint32_t b_len, const void *c, uint32_t c_len,
	void *digest, uint32_t digest_len)
{
	assert(digest_len == 20 && a_len + b_len + c_len <= sizeof(sha_input));
	memcpy(sha_input, a, a_len);
	memcpy(sha_input + a_len, b, b_len);
	if (c_len) memcpy(sha_input + a_len + b_len, c, c_len);
	sha_len = a_len + b_len + c_len;
	memset(digest, 0x5A, 20);
}
NTSTATUS XeKeysConsolePrivateKeySign(const uint8_t *hash, ConsoleSignature *output)
{
	memcpy(signed_hash, hash, 20);
	sign_calls++;
	if (sign_fails || (second_sign_fails && sign_calls == 2))
		return (NTSTATUS)0xC0000001;
	memset(output, 0x33, sizeof(*output));
	output->certificate[0] = bad_cert ? 0 : 0x01;
	output->certificate[1] = 0xA8;
	if (changed_cert && sign_calls == 2) output->certificate[2] ^= 1;
	memset(output->signature, 0x77, SIG_LEN);
	return 0;
}
NTSTATUS NtCreateFile(HANDLE *handle, uint32_t access, const OBJECT_ATTRIBUTES *attributes, IO_STATUS_BLOCK *io,
	const uint64_t *size, uint32_t attrs, uint32_t share, uint32_t disposition, uint32_t options)
{
	snprintf(written_path, sizeof(written_path), "%s", attributes->name->pointer);
	*handle = 7;
	return 0;
}
NTSTATUS NtWriteFile(HANDLE file, HANDLE event, void *routine, void *context, IO_STATUS_BLOCK *io,
	const void *buffer, uint32_t length, const uint64_t *offset)
{
	written_len = length;
	if (length <= sizeof(written))
		memcpy(written, buffer, length);
	io->status = 0;
	io->information = short_write ? length - 1 : length;
	return 0;
}
NTSTATUS NtClose(HANDLE handle) { return 0; }

static uint32_t run(void)
{
	memset(request, 0, sizeof(request));
	written_len = 0;
	log_len = 0;
	sign_calls = 0;
	return enroll();
}

int main(void)
{
	assert(run() == 0);
	assert(strcmp(written_path, "\\Device\\Harddisk0\\Partition1\\OpenPak\\enroll-request.bin") == 0);
	assert(written_len == 0x240 && memcmp(written, "OPXE\0\0\0\2", 8) == 0);
	assert(written[8] == 0xA0 && written[23] == 0xAF);
	assert(written[0x18] == 0x01 && written[0x19] == 0xA8 && written[0x18 + 0x1A7] == 0x33);
	assert(written[0x1C0] == 0x77 && written[0x23F] == 0x77);
	assert(sha_len == 21 + 16 + CERT_LEN && memcmp(sha_input, "OPENPAK-X360-ENROLL-2", 21) == 0);
	assert(memcmp(sha_input + 37, written + 0x18, CERT_LEN) == 0 && sign_calls == 2);
	assert(memcmp(sha_input + 21, written + 8, 16) == 0 && signed_hash[0] == 0x5A);
	zero_random = 1; assert(run() == 2 && written_len == 0); zero_random = 0;
	sign_fails = 1; assert(run() == 3 && written_len == 0); sign_fails = 0;
	bad_cert = 1; assert(run() == 4 && written_len == 0); bad_cert = 0;
	short_write = 1; assert(run() == 5); short_write = 0;
	changed_cert = 1; assert(run() == 6 && written_len == 0); changed_cert = 0;
	second_sign_fails = 1; assert(run() == 3 && written_len == 0); second_sign_fails = 0;
	version.build = 17489; assert(run() == 1 && written_len == 0);
	fwrite(log_text, 1, log_len, stdout);
	return 0;
}
