#include "../src/signin_thunk.h"
#include "../src/signin_patch.h"
#include <assert.h>
#include <stddef.h>

int main(void)
{
	assert(signin_image_contains(0x80010000, 0x200000, 0x80080000, 0x6000));
	assert(signin_image_contains(0x80000000, 0x86000, 0x80080000, 0x6000));
	assert(!signin_image_contains(0x80010000, 0x75000, 0x80080000, 0x6000));
	assert(!signin_image_contains(0x80081000, 0x200000, 0x80080000, 0x6000));
	assert(!signin_image_contains(0xffff0000, 0x20000, 0xffff1000, 0x1000));
	assert(!signin_image_contains(0, 0, 0, 0));
	assert(signin_image_contains(0xffff0000, 0x10000, 0xfffff000, 0x1000));
	uint32_t words[] = {0x3d608012, 0x616b8120, 0x7d6903a6, 0x4e800420};
	uint32_t target = 0;
	assert(signin_thunk_target(words, &target) && target == 0x80128120);
	for (unsigned i = 0; i < 4; i++) {
		uint32_t saved = words[i];
		words[i] ^= 0x10000000;
		target = 0x12345678;
		assert(!signin_thunk_target(words, &target) && target == 0x12345678);
		words[i] = saved;
	}
	words[1] |= 1;
	assert(!signin_thunk_target(words, &target));
	words[0] = 0x3d600000; words[1] = 0x616b0000;
	assert(!signin_thunk_target(words, &target));
	words[0] = 0x44000042; words[1] = 0x4e800020;
	assert(!signin_thunk_target(words, &target));
	assert(!signin_thunk_target(NULL, &target));
	assert(!signin_thunk_target(words, NULL));
	/* Actual hardware capture: lis r11,0x8011; addi r11,r11,signed-low. */
	words[0] = 0x3d608011; words[1] = 0x396b8ee0;
	assert(signin_thunk_target(words, &target) && target == 0x80108ee0);
	words[1] = 0x396b9b98;
	assert(signin_thunk_target(words, &target) && target == 0x80109b98);
	words[1] = 0x396b1234;
	assert(signin_thunk_target(words, &target) && target == 0x80111234);
	words[1] = 0x396a9b98; /* Wrong source register must not be accepted. */
	assert(!signin_thunk_target(words, &target));
	uint32_t branch = 0;
	assert(signin_make_branch(0x81a72264, 0x81a76a90, &branch));
	assert(branch == 0x4800482c);
	assert(signin_make_branch(0x82000000, 0x80000000, &branch) && branch == 0x4a000000);
	assert(signin_make_branch(0x80000000, 0x81fffffc, &branch) && branch == 0x49fffffc);
	assert(!signin_make_branch(0x80000000, 0x82000000, &branch));
	assert(!signin_make_branch(0x82000004, 0x80000000, &branch));
	assert(!signin_make_branch(0x81a72265, 0x81a76a90, &branch));
	assert(!signin_make_branch(0x81a72264, 0x81a76a91, &branch));
	assert(signin_make_relay(0x91d11234, words));
	assert(signin_thunk_target(words, &target) && target == 0x91d11234);
	assert(!signin_make_relay(0, words));
	assert(!signin_make_relay(3, words));
	return 0;
}
