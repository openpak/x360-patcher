#ifndef OPENPAK_SIGNIN_THUNK_H
#define OPENPAK_SIGNIN_THUNK_H
#include <stdint.h>

/* Only accept the loader's lis/(ori or addi)/mtctr/bctr sequence using r11.
 * Emulator syscall stubs, existing hooks and other encodings are rejected. */
static inline int signin_thunk_target(const uint32_t words[4], uint32_t *target)
{
	if (!words || !target || (words[0] & 0xffff0000u) != 0x3d600000u ||
	    ((words[1] & 0xffff0000u) != 0x616b0000u &&
	     (words[1] & 0xffff0000u) != 0x396b0000u) ||
	    words[2] != 0x7d6903a6u || words[3] != 0x4e800420u)
		return 0;
	uint32_t address = words[0] << 16;
	uint32_t low = words[1] & 0xffffu;
	if ((words[1] & 0xffff0000u) == 0x396b0000u) {
		/* addi uses a signed low half; the loader adjusts the high half. */
		address += (low & 0x8000u) ? low - 0x10000u : low;
	} else {
		address |= low;
	}
	if (!address || (address & 3))
		return 0;
	*target = address;
	return 1;
}
#endif
