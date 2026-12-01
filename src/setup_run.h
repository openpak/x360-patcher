#ifndef OPENPAK_SETUP_RUN_H
#define OPENPAK_SETUP_RUN_H

#include "setup_core.h"
#include <stdint.h>

enum setup_io_status {
	SETUP_IO_OK = 0,
	SETUP_IO_NOT_FOUND = 1,
	SETUP_IO_ERROR = 2,
};

enum setup_exit {
	SETUP_EXIT_FAILED = 0,
	SETUP_EXIT_FIRST_RUN = 1,
	SETUP_EXIT_STATE_INVALID = 2,
	SETUP_EXIT_INSTALLED = 3,
	SETUP_EXIT_ALREADY_INSTALLED = 4,
	SETUP_EXIT_DISABLED = 5,
	SETUP_EXIT_NOT_INSTALLED = 6,
	SETUP_EXIT_STATUS = 7,
};

typedef struct {
	int (*exists)(void *context, const char *path);
	int (*read)(void *context, const char *path, char *buffer, uint32_t capacity, uint32_t *length);
	int (*write)(void *context, const char *path, const char *data, uint32_t length);
	int (*copy)(void *context, const char *source, const char *dest);
	void (*log)(void *context, const char *label, const char *value);
	void (*log_value)(void *context, const char *label, uint32_t value);
	void *context;
} setup_io;

typedef struct {
	const char *state;
	const char *module;
	const char *launch;
	const char *backup;
	const char *plugin_path;
	const char *xeunshackle_staged;
	const char *xeunshackle_target;
	const char *xeunshackle_backup;
} setup_paths;

int setup_run(const setup_io *io, const setup_paths *paths);

#endif
