#include "setup_run.h"

static uint32_t text_length(const char *text)
{
	uint32_t length = 0;
	while (text[length])
		length++;
	return length;
}

static void set_result(setup_state *state, const char *result)
{
	size_t i = 0;
	while (result[i] && i + 1 < sizeof state->last_result) {
		state->last_result[i] = result[i];
		i++;
	}
	state->last_result[i] = 0;
}

static int write_state(const setup_io *io, const setup_paths *paths, const setup_state *state)
{
	char output[512];
	if (setup_state_format(state, output, sizeof output) != 0)
		return 0;
	return io->write(io->context, paths->state, output, text_length(output));
}

int setup_run(const setup_io *io, const setup_paths *paths)
{
	setup_state state;
	setup_state_init(&state);
	char state_text[512];
	uint32_t state_length = 0;
	int state_read = io->read(io->context, paths->state, state_text, sizeof state_text, &state_length);
	int first_run = 0;
	int state_invalid = 0;
	if (state_read == SETUP_IO_NOT_FOUND) {
		first_run = 1;
		io->log(io->context, "state", "first run");
	} else if (state_read != SETUP_IO_OK) {
		state_invalid = 1;
		set_result(&state, "state-read-failed");
		io->log_value(io->context, "state read status", (uint32_t)state_read);
	} else {
		int parsed = setup_state_parse(&state, state_text, state_length);
		if (parsed < 0) {
			state_invalid = 1;
			set_result(&state, "bad-config");
			io->log(io->context, "state", "bad config");
		} else if (parsed == 0) {
			first_run = 1;
			io->log(io->context, "state", "empty");
		}
	}

	int module_present = io->exists(io->context, paths->module);
	int backup_present = io->exists(io->context, paths->backup);
	int xe_configured = paths->xeunshackle_target && paths->xeunshackle_backup;
	int xe_staged_present = (xe_configured && paths->xeunshackle_staged)
		? io->exists(io->context, paths->xeunshackle_staged)
		: 0;
	int xe_target_present = xe_configured ? io->exists(io->context, paths->xeunshackle_target) : 0;
	int xe_backup_present = xe_configured ? io->exists(io->context, paths->xeunshackle_backup) : 0;
	char launch_text[SETUP_TEXT_MAX];
	uint32_t launch_length = 0;
	int launch_read = io->read(io->context, paths->launch, launch_text, sizeof launch_text, &launch_length);
	int launch_present = launch_read == SETUP_IO_OK;
	char slot[SETUP_SLOT_MAX] = "";
	int active = 0;
	if (launch_present)
		active = setup_launch_active(launch_text, launch_length, paths->plugin_path, slot, sizeof slot);
	io->log_value(io->context, "module present", (uint32_t)module_present);
	io->log_value(io->context, "launch present", (uint32_t)launch_present);
	if (launch_present)
		io->log_value(io->context, "launch bytes", launch_length);
	io->log_value(io->context, "backup present", (uint32_t)backup_present);
	if (xe_configured) {
		io->log_value(io->context, "xeunshackle staged present", (uint32_t)xe_staged_present);
		io->log_value(io->context, "xeunshackle target present", (uint32_t)xe_target_present);
		io->log_value(io->context, "xeunshackle backup present", (uint32_t)xe_backup_present);
	}
	if (slot[0])
		io->log(io->context, "slot", slot);
	io->log_value(io->context, "active", (uint32_t)active);
	io->log_value(io->context, "consent", (uint32_t)state.consent);
	io->log(io->context, "enrollment", setup_enrollment_name(state.enrollment));
	io->log(io->context, "action", setup_action_name(state.action));

	if (first_run) {
		int written = write_state(io, paths, &state);
		if (!written)
			io->log_value(io->context, "state write status", 1);
		io->log(io->context, "result", "first-run");
		io->log(io->context, "next", "edit OpenPak\\setup.ini and relaunch");
		return SETUP_EXIT_FIRST_RUN;
	}
	if (state_invalid) {
		io->log(io->context, "result", state.last_result);
		io->log(io->context, "state", "left unchanged");
		io->log(io->context, "next", "fix OpenPak\\setup.ini");
		return SETUP_EXIT_STATE_INVALID;
	}

	int changed = 0;
	int reboot = 0;
	int exit_code = SETUP_EXIT_FAILED;
	if (state.action == SETUP_ACTION_INSTALL) {
		if (!module_present) {
			set_result(&state, "missing-module");
		} else if (!launch_present) {
			set_result(&state, "missing-launch");
		} else {
			if (!backup_present) {
				int backup_written = io->write(io->context, paths->backup, launch_text, launch_length);
				if (!backup_written) {
					set_result(&state, "backup-failed");
					io->log_value(io->context, "backup write status", 1);
				} else {
					backup_present = 1;
					io->log(io->context, "backup", "created");
				}
			}
			if (backup_present) {
				char output[SETUP_TEXT_MAX];
				int result = setup_launch_enable(launch_text, launch_length, output, sizeof output,
					paths->plugin_path, slot, sizeof slot);
				if (result == 1) {
					int launch_written = io->write(io->context, paths->launch, output, text_length(output));
					if (!launch_written) {
						set_result(&state, "launch-write-failed");
						io->log_value(io->context, "launch write status", 1);
					} else {
						state.consent = 1;
						set_result(&state, "installed");
						changed = 1;
						reboot = 1;
						exit_code = SETUP_EXIT_INSTALLED;
					}
				} else if (result == 0) {
					state.consent = 1;
					set_result(&state, "already-installed");
					reboot = 1;
					exit_code = SETUP_EXIT_ALREADY_INSTALLED;
				} else if (result == -1) {
					set_result(&state, "no-free-slot");
				} else if (result == -2) {
					set_result(&state, "no-plugins-section");
				} else {
					set_result(&state, "launch-too-large");
				}
			}
		}
		if ((exit_code == SETUP_EXIT_INSTALLED || exit_code == SETUP_EXIT_ALREADY_INSTALLED) &&
			xe_staged_present) {
			if (!io->copy) {
				set_result(&state, "xeunshackle-copy-unsupported");
				exit_code = SETUP_EXIT_FAILED;
			} else if (!xe_target_present) {
				set_result(&state, "xeunshackle-missing-target");
				exit_code = SETUP_EXIT_FAILED;
			} else {
				if (!xe_backup_present) {
					if (!io->copy(io->context, paths->xeunshackle_target, paths->xeunshackle_backup)) {
						set_result(&state, "xeunshackle-backup-failed");
						io->log_value(io->context, "xeunshackle backup status", 1);
						exit_code = SETUP_EXIT_FAILED;
					} else {
						xe_backup_present = 1;
						io->log(io->context, "xeunshackle backup", "created");
					}
				}
				if (xe_backup_present && exit_code != SETUP_EXIT_FAILED) {
					if (!io->copy(io->context, paths->xeunshackle_staged, paths->xeunshackle_target)) {
						set_result(&state, "xeunshackle-write-failed");
						io->log_value(io->context, "xeunshackle write status", 1);
						exit_code = SETUP_EXIT_FAILED;
					} else {
						io->log(io->context, "xeunshackle", "installed");
						set_result(&state, "installed");
						reboot = 1;
						exit_code = SETUP_EXIT_INSTALLED;
					}
				}
			}
		}
	} else if (state.action == SETUP_ACTION_DISABLE) {
		if (!launch_present) {
			set_result(&state, "missing-launch");
		} else {
			char output[SETUP_TEXT_MAX];
			int result =
				setup_launch_disable(launch_text, launch_length, output, sizeof output, paths->plugin_path);
			if (result == 1) {
				int launch_written = io->write(io->context, paths->launch, output, text_length(output));
				if (!launch_written) {
					set_result(&state, "launch-write-failed");
					io->log_value(io->context, "launch write status", 1);
				} else {
					set_result(&state, "disabled");
					changed = 1;
					reboot = 1;
					exit_code = SETUP_EXIT_DISABLED;
				}
			} else if (result == 0) {
				set_result(&state, "not-installed");
				exit_code = SETUP_EXIT_NOT_INSTALLED;
			} else {
				set_result(&state, "launch-too-large");
			}
		}
		if ((exit_code == SETUP_EXIT_DISABLED || exit_code == SETUP_EXIT_NOT_INSTALLED) &&
			xe_backup_present) {
			if (!io->copy) {
				set_result(&state, "xeunshackle-copy-unsupported");
				exit_code = SETUP_EXIT_FAILED;
			} else if (!io->copy(io->context, paths->xeunshackle_backup, paths->xeunshackle_target)) {
				set_result(&state, "xeunshackle-restore-failed");
				io->log_value(io->context, "xeunshackle restore status", 1);
				exit_code = SETUP_EXIT_FAILED;
			} else {
				io->log(io->context, "xeunshackle", "restored");
				set_result(&state, "disabled");
				reboot = 1;
				exit_code = SETUP_EXIT_DISABLED;
			}
		}
	} else {
		set_result(&state, "status");
		exit_code = SETUP_EXIT_STATUS;
	}

	state.action = SETUP_ACTION_STATUS;
	int written = write_state(io, paths, &state);
	if (!written)
		io->log_value(io->context, "state write status", 1);
	io->log_value(io->context, "launch.ini changed", (uint32_t)changed);
	io->log(io->context, "result", state.last_result);
	io->log(io->context, "next", reboot ? "reboot to apply" : "no reboot needed");
	return exit_code;
}
