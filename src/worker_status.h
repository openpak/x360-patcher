#ifndef OPENPAK_WORKER_STATUS_H
#define OPENPAK_WORKER_STATUS_H

#include "xsdk/kernel.h"

#ifndef OPENPAK_DLL_BASE
#ifdef OPENPAK_HOST_TEST
#define OPENPAK_DLL_BASE 0x91D00000u
#else
#error "OPENPAK_DLL_BASE comes from the Makefile's DLL_BASE"
#endif
#endif
/* .worker_status is the first .data object: base + .rdata page + .text 64 KB runs. */
#define WORKER_STATUS_ADDRESS (OPENPAK_DLL_BASE + 0x20000u)
#define WORKER_STATUS_MAGIC 0x4F505731u

typedef struct {
	uint32_t magic;
	uint32_t completed;
	HANDLE thread;
	uint32_t io_status;
	uint32_t bytes_written;
	uint32_t title_id;
	uint32_t title_query_completed;
	uint32_t delay_status;
	uint32_t attach_process;
	uint32_t worker_process;
	uint32_t stack_pointer;
	uint32_t stack_query_status;
	uint32_t stack_memory[7];
	uint32_t woke;
	uint32_t reopen_status;
	uint32_t final_write_status;
	uint32_t final_bytes;
	uint32_t ready;
} WorkerStatus;

extern uint32_t KeGetCurrentProcessType(void);

#endif
