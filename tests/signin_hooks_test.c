#include "../src/signin_hooks.h"
#include <assert.h>
#include <string.h>

static SigninProvisioning provision;
static unsigned key_calls, sign_calls;
static NTSTATUS sign_status;
static int wrong_console;
static NTSTATUS original_key(uint16_t key, void *buffer, uint32_t *length)
{
	key_calls++;
	assert(key == 7 && buffer == NULL && length == NULL);
	return (NTSTATUS)0xC0000123;
}
static NTSTATUS original_sign(const uint8_t *digest, SigninSignature *output)
{
	sign_calls++;
	assert(digest[0] == 0x5a);
	memcpy(output->certificate, provision.retail_certificate, SIGNIN_CERT_BYTES);
	if (wrong_console) output->certificate[2] ^= 1;
	memset(output->signature, 0x79, SIGNIN_SIGNATURE_BYTES);
	return sign_status;
}
int main(void)
{
	uint8_t *r = provision.retail_certificate, *c = provision.issued_certificate;
	r[0] = 1; r[1] = 0xa8; r[37] = 1; r[39] = 1;
	for (unsigned i = 0; i < 128; i++) r[40 + i] = (uint8_t)(i | 0x80);
	memcpy(c, r, 40);
	for (unsigned i = 0; i < 128; i++) c[40 + i] = r[40 + (15 - i / 8) * 8 + i % 8];
	uint8_t header[] = {0,0,0,32,0,1,0,1,0,0,0,0,0,0,0,0};
	memcpy(provision.macs_public_key, header, sizeof(header));
	SigninHooks hooks;
	assert(signin_hooks_init(&hooks, &provision, original_key, original_sign));
	assert(signin_get_key(&hooks, 7, NULL, NULL) == (NTSTATUS)0xC0000123 && key_calls == 1);
	uint8_t out[274]; memset(out, 0xcc, sizeof(out));
	uint32_t length = 271;
	assert(signin_get_key(&hooks, 0x41, out + 1, &length) == (NTSTATUS)0xC0000023);
	assert(length == 272 && out[1] == 0xcc);
	assert(signin_get_key(&hooks, 0x41, NULL, &length) == (NTSTATUS)0xC000000D);
	assert(signin_get_key(&hooks, 0x41, out + 1, &length) == 0 && key_calls == 1);
	assert(out[0] == 0xcc && out[273] == 0xcc && !memcmp(out + 1, provision.macs_public_key, 272));
	uint8_t digest[20] = {0x5a}; SigninSignature sig;
	assert(signin_sign(&hooks, digest, &sig) == 0 && sign_calls == 1);
	assert(!memcmp(sig.certificate, c, 424));
	for (unsigned i = 0; i < 128; i++) assert(sig.signature[i] == 0x79);
	memset(&sig, 0xcc, sizeof(sig));
	SigninSignature unchanged = sig;
	sign_status = (NTSTATUS)0xC0000001;
	assert(signin_sign(&hooks, digest, &sig) == sign_status && !memcmp(&sig, &unchanged, sizeof(sig)));
	sign_status = 0; wrong_console = 1;
	assert(signin_sign(&hooks, digest, &sig) == (NTSTATUS)0xC0000022 && !memcmp(&sig, &unchanged, sizeof(sig)));
	wrong_console = 0;
	c[2] ^= 1;
	assert(!signin_hooks_init(&hooks, &provision, original_key, original_sign)); c[2] ^= 1;
	assert(signin_sign(&hooks, digest, &sig) == (NTSTATUS)0xC000000D);
	c[40] ^= 1;
	assert(!signin_hooks_init(&hooks, &provision, original_key, original_sign)); c[40] ^= 1;
	provision.macs_public_key[0] = 1;
	assert(!signin_hooks_init(&hooks, &provision, original_key, original_sign));
	return 0;
}
