#include "signin_hooks.h"
#include <stddef.h>

#define INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#define BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
#define IDENTITY_MISMATCH ((NTSTATUS)0xC0000022)

static int same(const uint8_t *a, const uint8_t *b, unsigned size)
{
	unsigned difference = 0;
	for (unsigned i = 0; i < size; i++) difference |= a[i] ^ b[i];
	return difference == 0;
}

int signin_hooks_init(SigninHooks *hooks, const SigninProvisioning *p,
	SigninGetKey get_key, SigninSign sign)
{
	if (!hooks) return 0;
	hooks->provisioning = NULL;
	hooks->original_get_key = NULL;
	hooks->original_sign = NULL;
	if (!p || !get_key || !sign) return 0;
	const uint8_t *retail = p->retail_certificate, *issued = p->issued_certificate;
	if (retail[0] != 1 || retail[1] != 0xa8 || !same(retail, issued, 40)) return 0;
	/* Hardware enrollment established QWORD-reversed retail modulus; the
	 * OpenPak-issued certificate stores the same modulus in canonical BE. */
	for (unsigned i = 0; i < 128; i++) {
		unsigned source = 40 + (15 - i / 8) * 8 + i % 8;
		if (issued[40 + i] != retail[source]) return 0;
	}
	/* This integration pins the enrolled RSA-1024 key and RSA-2048 MACS key
	 * format, both with exponent 65537. No arbitrary key slots are replaced. */
	static const uint8_t exponent[] = {0, 1, 0, 1};
	static const uint8_t macs_header[] = {0,0,0,32, 0,1,0,1, 0,0,0,0, 0,0,0,0};
	if (!same(issued + 36, exponent, 4) || !(issued[40] & 0x80) ||
	    !same(p->macs_public_key, macs_header, sizeof(macs_header))) return 0;
	hooks->original_get_key = get_key;
	hooks->original_sign = sign;
	hooks->provisioning = p;
	return 1;
}

NTSTATUS signin_get_key(const SigninHooks *hooks, uint16_t key, void *buffer, uint32_t *length)
{
	if (!hooks || !hooks->provisioning || !hooks->original_get_key) return INVALID_PARAMETER;
	if (key != 0x41) return hooks->original_get_key(key, buffer, length);
	if (!length) return INVALID_PARAMETER;
	uint32_t capacity = *length;
	*length = SIGNIN_MACS_BYTES;
	if (capacity < SIGNIN_MACS_BYTES) return BUFFER_TOO_SMALL;
	if (!buffer) return INVALID_PARAMETER;
	uint8_t *out = buffer;
	for (unsigned i = 0; i < SIGNIN_MACS_BYTES; i++) out[i] = hooks->provisioning->macs_public_key[i];
	return 0;
}

NTSTATUS signin_sign(const SigninHooks *hooks, const uint8_t *digest, SigninSignature *output)
{
	if (!hooks || !hooks->provisioning || !hooks->original_sign || !digest || !output)
		return INVALID_PARAMETER;
	SigninSignature actual;
	volatile uint8_t *clear = (volatile uint8_t *)&actual;
	for (unsigned i = 0; i < sizeof(actual); i++) clear[i] = 0;
	NTSTATUS status = hooks->original_sign(digest, &actual);
	if (!NT_SUCCESS(status)) return status;
	if (!same(actual.certificate, hooks->provisioning->retail_certificate, SIGNIN_CERT_BYTES))
		return IDENTITY_MISMATCH;
	/* Keep the console's signature exactly as returned, including its native
	 * little-endian order. Only its CA certificate is substituted. */
	for (unsigned i = 0; i < SIGNIN_CERT_BYTES; i++)
		output->certificate[i] = hooks->provisioning->issued_certificate[i];
	for (unsigned i = 0; i < SIGNIN_SIGNATURE_BYTES; i++) output->signature[i] = actual.signature[i];
	return status;
}
