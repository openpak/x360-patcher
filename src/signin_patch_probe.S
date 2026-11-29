	.section .text.signin_patch_probe, "ax"
	.balign 128
	.globl signin_patch_original
	.type signin_patch_original, @function
signin_patch_original:
	li r3,17
	blr
	.size signin_patch_original,.-signin_patch_original
	.balign 128
	.globl signin_patch_target
	.type signin_patch_target, @function
signin_patch_target:
	li r3,34
	blr
	.size signin_patch_target,.-signin_patch_target
	.balign 128
	.globl signin_patch_relay
signin_patch_relay:
	.long 0x60000000,0x60000000,0x60000000,0x60000000
