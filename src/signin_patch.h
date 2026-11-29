#ifndef OPENPAK_SIGNIN_PATCH_H
#define OPENPAK_SIGNIN_PATCH_H
#include <stdint.h>

/* Subtraction-based containment avoids overflow at either end. */
static inline int signin_image_contains(uint32_t base, uint32_t size,
	uint32_t address, uint32_t bytes)
{
	return bytes && bytes <= size && address >= base &&
		address - base <= size - bytes && size - 1 <= UINT32_MAX - base;
}

/* Publish only this one aligned instruction after the separate relay is
 * complete and visible. Keep the original thunk's remaining words unchanged. */
static inline int signin_make_branch(uint32_t from, uint32_t to, uint32_t *word)
{
	if (!word || ((from | to) & 3)) return 0;
	int64_t distance = (int64_t)to - (int64_t)from;
	if (distance < -0x2000000ll || distance > 0x1fffffcll) return 0;
	*word = 0x48000000u | ((uint32_t)distance & 0x03fffffcu);
	return 1;
}

static inline int signin_make_relay(uint32_t target, uint32_t words[4])
{
	if (!target || (target & 3) || !words) return 0;
	words[0] = 0x3d600000u | (target >> 16);
	words[1] = 0x616b0000u | (target & 0xffffu);
	words[2] = 0x7d6903a6u;
	words[3] = 0x4e800420u;
	return 1;
}
#endif
