#include "signin_patch.h"
#include "signin_publication.h"
extern void KeSweepIcacheRange(void *, uint32_t);
extern uint32_t KeIpiGenericCall(uint32_t (*)(uint32_t), uint32_t);
extern NTSTATUS XexGetProcedureAddress(HANDLE, uint32_t, void **);
static SigninHooks resident_hooks;
static uint32_t hooks_enabled;
static uint32_t hook_key_calls, hook_sign_calls;
static uint32_t flush_count __attribute__((aligned(128)));
static SigninPublication publications[2];

static NTSTATUS resident_get_key(uint16_t key, void *buffer, uint32_t *length)
{
 if (!__atomic_load_n(&hooks_enabled, __ATOMIC_ACQUIRE)) return XeKeysGetKey(key, buffer, length);
 __atomic_fetch_add(&hook_key_calls, 1, __ATOMIC_RELAXED);
 return signin_get_key(&resident_hooks, key, buffer, length);
}
static NTSTATUS resident_sign(const uint8_t *digest, SigninSignature *output)
{
 if (!__atomic_load_n(&hooks_enabled, __ATOMIC_ACQUIRE)) return XeKeysConsolePrivateKeySign(digest, output);
 __atomic_fetch_add(&hook_sign_calls, 1, __ATOMIC_RELAXED);
 return signin_sign(&resident_hooks, digest, output);
}
static uint32_t resident_flush_callback(uint32_t context)
{
 for (unsigned i = 0; i < 2; i++) {
  KeSweepIcacheRange((void *)publications[i].relay, 16);
  KeSweepIcacheRange((void *)publications[i].entry, 16);
 }
 __atomic_fetch_add(&flush_count, 1, __ATOMIC_SEQ_CST);
 return context;
}
static int resident_flush(void)
{
 __atomic_store_n(&flush_count, 0, __ATOMIC_SEQ_CST);
 (void)KeIpiGenericCall(resident_flush_callback, 0);
 uint32_t count = __atomic_load_n(&flush_count, __ATOMIC_SEQ_CST);
 record("resident import cache processor count", count);
 return count == 6;
}
static int install_resident_imports(void)
{
 HANDLE xam = 0, kernel = 0;
 if (XexGetModuleHandle("xam.xex", &xam) || !xam ||
     XexGetModuleHandle("xboxkrnl.exe", &kernel) || !kernel) return 0;
 const uint32_t *metadata = (const uint32_t *)(uintptr_t)xam;
 if (metadata[7] != 0x815f0000u || metadata[8] != 0x610000u) return 0;
 const uint32_t addresses[2] = {0x81a72264u, 0x81a724a4u};
 const uint32_t destinations[2] = {(uint32_t)(uintptr_t)resident_get_key, (uint32_t)(uintptr_t)resident_sign};
 const uint32_t ordinals[2] = {0x244, 0x256};
 const uint32_t kernel_targets[2] = {0x80108ee0u, 0x80109b98u};
 const uint32_t low_words[2] = {0x396b8ee0u, 0x396b9b98u};
 for (unsigned i = 0; i < 2; i++) {
  void *target = NULL;
  if (XexGetProcedureAddress(kernel, ordinals[i], &target) ||
      (uint32_t)(uintptr_t)target != kernel_targets[i] ||
      !signin_image_contains(OPENPAK_DLL_BASE, 0x30000, destinations[i], 4)) return 0;
  publications[i].entry = (volatile uint32_t *)(uintptr_t)addresses[i];
  /* Separate from the two retained kernel-passthrough test relays. */
  publications[i].relay = (volatile uint32_t *)(uintptr_t)(0x81a76ab0u + i * 16);
  publications[i].original[0] = 0x3d608011u;
  publications[i].original[1] = low_words[i];
  publications[i].original[2] = 0x7d6903a6u;
  publications[i].original[3] = 0x4e800420u;
  if (!signin_make_branch(addresses[i], (uint32_t)(uintptr_t)publications[i].relay,
      &publications[i].branch) || !signin_make_relay(destinations[i], publications[i].replacement)) return 0;
 }
 record("resident import publication entering", 0);
 if (!signin_publish_pair(publications, resident_flush)) return 0;
 __atomic_store_n(&hooks_enabled, 1, __ATOMIC_RELEASE);
 record("resident OpenPak imports enabled", 1);
 return 1;
}

static NTSTATUS resident_import_proof(void)
{
	const KernelVersion *v = XboxKrnlVersion;
	if (!v || v->major != 2 || v->minor != 0 || v->build != 17559 || v->qfe != 0) {
		record("unsupported kernel", v ? v->build : 0); return (NTSTATUS)0xC00000BB;
	}
	uint8_t key[SIGNIN_MACS_BYTES];
	uint32_t length = sizeof(key);
	NTSTATUS status = ((SigninGetKey)(uintptr_t)0x81a72264u)(0x41, key, &length);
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
	status = ((SigninSign)(uintptr_t)0x81a724a4u)(digest, &output);
	record("console signature handler", (uint32_t)status);
	if (!NT_SUCCESS(status)) return status;
	for (unsigned i = 0; i < SIGNIN_CERT_BYTES; i++)
		if (output.certificate[i] != signin_provisioning.issued_certificate[i]) return (NTSTATUS)0xc0000022;
	uint8_t proof[8 + 20 + sizeof(output)];
	static const uint8_t magic[8] = {'O','P','S','T',0,0,0,1};
	for (unsigned i = 0; i < 8; i++) proof[i] = magic[i];
	for (unsigned i = 0; i < 20; i++) proof[8+i] = digest[i];
	const uint8_t *bytes = (const uint8_t *)&output;
	for (unsigned i = 0; i < sizeof(output); i++) proof[28+i] = bytes[i];
	status = save_proof(proof, sizeof(proof));
	record("proof write", (uint32_t)status);
	return status;
}
