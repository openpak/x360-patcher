#ifndef OPENPAK_SIGNIN_HOOKS_H
#define OPENPAK_SIGNIN_HOOKS_H
#include "xsdk/kernel.h"

enum { SIGNIN_CERT_BYTES = 424, SIGNIN_SIGNATURE_BYTES = 128, SIGNIN_MACS_BYTES = 272 };
typedef struct {
	uint8_t certificate[SIGNIN_CERT_BYTES];
	uint8_t signature[SIGNIN_SIGNATURE_BYTES];
} SigninSignature;
typedef NTSTATUS (*SigninGetKey)(uint16_t, void *, uint32_t *);
typedef NTSTATUS (*SigninSign)(const uint8_t *, SigninSignature *);

/* Public provisioning data only. The host verifies the CA signature before
 * generating this bundle. The retail certificate pins the intended device. */
typedef struct {
	uint8_t retail_certificate[SIGNIN_CERT_BYTES];
	uint8_t issued_certificate[SIGNIN_CERT_BYTES];
	uint8_t macs_public_key[SIGNIN_MACS_BYTES];
} SigninProvisioning;

/* Immutable once published to callers. No reinitialization or hot unloading. */
typedef struct {
	const SigninProvisioning *provisioning;
	SigninGetKey original_get_key;
	SigninSign original_sign;
} SigninHooks;

int signin_hooks_init(SigninHooks *, const SigninProvisioning *, SigninGetKey, SigninSign);
NTSTATUS signin_get_key(const SigninHooks *, uint16_t, void *, uint32_t *);
NTSTATUS signin_sign(const SigninHooks *, const uint8_t *, SigninSignature *);
#endif
