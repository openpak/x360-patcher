#include <stdint.h>

uint32_t openpak_entry(void *module, uint32_t reason, void *reserved)
{
	(void)module;
	(void)reason;
	(void)reserved;
	return 1;
}
