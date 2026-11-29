#ifndef OPENPAK_SIGNIN_RESIDENT_H
#define OPENPAK_SIGNIN_RESIDENT_H
#include "worker_status.h"
#define SIGNIN_RESIDENT_MAGIC 0x4f505253u
typedef struct {
	uint32_t magic;
	uint32_t ready;
	uint32_t initialization_status;
	uint32_t process;
	uint32_t completed;
	uint32_t result;
} SigninResidentState;
#endif
