#ifndef OPENPAK_SETUP_CORE_H
#define OPENPAK_SETUP_CORE_H

#include <stddef.h>

#define SETUP_TEXT_MAX 16384
#define SETUP_SLOT_MAX 8
#define SETUP_PATH_MAX 160
#define SETUP_FIELD_MAX 64

enum setup_action {
	SETUP_ACTION_STATUS = 0,
	SETUP_ACTION_INSTALL = 1,
	SETUP_ACTION_DISABLE = 2,
};

enum setup_enrollment {
	SETUP_ENROLLMENT_UNLINKED = 0,
	SETUP_ENROLLMENT_PENDING = 1,
	SETUP_ENROLLMENT_LINKED = 2,
};

typedef struct {
	int consent;
	int action;
	int enrollment;
	char module_version[SETUP_FIELD_MAX];
	char last_result[SETUP_FIELD_MAX];
} setup_state;

void setup_state_init(setup_state *state);
int setup_state_parse(setup_state *state, const char *text, size_t length);
int setup_state_format(const setup_state *state, char *out, size_t capacity);
int setup_action_parse(const char *value, size_t length);
const char *setup_action_name(int action);
const char *setup_enrollment_name(int enrollment);

/* Returns 1 when the slot changed, 0 when it was already active, -1 when no
 * free slot exists, -2 when [Plugins] is missing, and -3 when the output does
 * not fit.  out must not alias input. */
int setup_launch_enable(const char *input, size_t input_length, char *out, size_t capacity,
	const char *plugin_path, char *slot, size_t slot_capacity);

/* Returns 1 when the slot was cleared, 0 when the plugin was not active, and
 * -3 when the output does not fit. */
int setup_launch_disable(const char *input, size_t input_length, char *out, size_t capacity,
	const char *plugin_path);

/* Returns 1 and fills slot when the plugin is active in [Plugins], else 0. */
int setup_launch_active(const char *input, size_t input_length, const char *plugin_path,
	char *slot, size_t slot_capacity);

#endif
