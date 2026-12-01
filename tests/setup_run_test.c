#include "setup_run.h"

#include <stdio.h>
#include <string.h>

#define MAX_FILES 16
#define MAX_LOGS 64
#define MAX_FILE_TEXT 4096
#define MAX_LOG_TEXT 192

typedef struct {
	char name[32];
	char text[MAX_FILE_TEXT];
	unsigned length;
} fake_file;

typedef struct {
	fake_file files[MAX_FILES];
	int file_count;
	char logs[MAX_LOGS][MAX_LOG_TEXT];
	int log_count;
	const char *read_error;
	const char *fail_write;
	const char *fail_copy_dest;
} fake_io;

static int failures;

#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
			failures++; \
		} \
	} while (0)

static void fake_init(fake_io *fake)
{
	memset(fake, 0, sizeof *fake);
}

static fake_file *fake_find(fake_io *fake, const char *name)
{
	for (int i = 0; i < fake->file_count; i++)
		if (strcmp(fake->files[i].name, name) == 0)
			return &fake->files[i];
	return NULL;
}

static fake_file *fake_alloc(fake_io *fake, const char *name)
{
	fake_file *file = fake_find(fake, name);
	if (file)
		return file;
	if (fake->file_count == MAX_FILES)
		return NULL;
	file = &fake->files[fake->file_count++];
	memset(file, 0, sizeof *file);
	strncpy(file->name, name, sizeof file->name - 1);
	return file;
}

static void fake_put(fake_io *fake, const char *name, const char *text)
{
	fake_file *file = fake_alloc(fake, name);
	unsigned length = (unsigned)strlen(text);
	if (!file || length >= MAX_FILE_TEXT)
		return;
	memcpy(file->text, text, length);
	file->length = length;
	file->text[length] = 0;
}

static const char *fake_get(fake_io *fake, const char *name)
{
	fake_file *file = fake_find(fake, name);
	return file ? file->text : NULL;
}

static int fake_exists(void *context, const char *path)
{
	return fake_find(context, path) != NULL;
}

static int fake_read(void *context, const char *path, char *buffer, uint32_t capacity, uint32_t *length)
{
	fake_io *fake = context;
	if (fake->read_error && strcmp(fake->read_error, path) == 0)
		return SETUP_IO_ERROR;
	fake_file *file = fake_find(fake, path);
	if (!file)
		return SETUP_IO_NOT_FOUND;
	if (file->length > capacity)
		return SETUP_IO_ERROR;
	memcpy(buffer, file->text, file->length);
	*length = file->length;
	return SETUP_IO_OK;
}

static int fake_write(void *context, const char *path, const char *data, uint32_t length)
{
	fake_io *fake = context;
	if (fake->fail_write && strcmp(fake->fail_write, path) == 0)
		return 0;
	fake_file *file = fake_alloc(fake, path);
	if (!file || length >= MAX_FILE_TEXT)
		return 0;
	memcpy(file->text, data, length);
	file->length = length;
	file->text[length] = 0;
	return 1;
}

static int fake_copy(void *context, const char *source, const char *dest)
{
	fake_io *fake = context;
	if (fake->fail_copy_dest && strcmp(fake->fail_copy_dest, dest) == 0)
		return 0;
	fake_file *src = fake_find(fake, source);
	if (!src || src->length == 0)
		return 0;
	fake_file *dst = fake_alloc(fake, dest);
	if (!dst || src->length >= MAX_FILE_TEXT)
		return 0;
	memcpy(dst->text, src->text, src->length);
	dst->length = src->length;
	dst->text[src->length] = 0;
	return 1;
}

static void fake_log(void *context, const char *label, const char *value)
{
	fake_io *fake = context;
	if (fake->log_count == MAX_LOGS)
		return;
	snprintf(fake->logs[fake->log_count++], MAX_LOG_TEXT, "%s: %s", label, value);
}

static void fake_log_value(void *context, const char *label, uint32_t value)
{
	fake_io *fake = context;
	if (fake->log_count == MAX_LOGS)
		return;
	snprintf(fake->logs[fake->log_count++], MAX_LOG_TEXT, "%s 0x%08x", label, value);
}

static int log_contains(const fake_io *fake, const char *text)
{
	for (int i = 0; i < fake->log_count; i++)
		if (strstr(fake->logs[i], text))
			return 1;
	return 0;
}

static int run_setup(fake_io *fake)
{
	setup_io io = { fake_exists, fake_read, fake_write, fake_copy, fake_log, fake_log_value, fake };
	setup_paths paths = {
		"state",
		"module",
		"launch",
		"backup",
		"Hdd:\\OpenPak\\openpak.xex",
		"xe-staged",
		"xe-target",
		"xe-backup",
	};
	return setup_run(&io, &paths);
}

static void put_state(fake_io *fake, const char *action, int consent, const char *enrollment)
{
	char text[256];
	snprintf(text, sizeof text,
		"version=1\nconsent=%d\nenrollment=%s\naction=%s\nlast_result=first-run\nmodule_version=\n",
		consent, enrollment, action);
	fake_put(fake, "state", text);
}

static const char *launch_free = "[Plugins]\nplugin1 = \nplugin2 = Hdd:\\other.xex\n";
static const char *launch_active = "[Plugins]\nplugin1 = Hdd:\\OpenPak\\openpak.xex\n"
	"plugin2 = Hdd:\\other.xex\n";

static void test_first_run(void)
{
	fake_io fake;
	fake_init(&fake);
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	CHECK(run_setup(&fake) == SETUP_EXIT_FIRST_RUN);
	CHECK(strcmp(fake_get(&fake, "launch"), launch_free) == 0);
	CHECK(fake_get(&fake, "backup") == NULL);
	const char *state = fake_get(&fake, "state");
	CHECK(state != NULL);
	CHECK(strstr(state, "consent=0\n") != NULL);
	CHECK(strstr(state, "action=status\n") != NULL);
	CHECK(strstr(state, "last_result=first-run\n") != NULL);
	CHECK(log_contains(&fake, "result: first-run"));
}

static void test_install(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	CHECK(run_setup(&fake) == SETUP_EXIT_INSTALLED);
	CHECK(strcmp(fake_get(&fake, "backup"), launch_free) == 0);
	CHECK(strcmp(fake_get(&fake, "launch"),
		"[Plugins]\nplugin1 = Hdd:\\OpenPak\\openpak.xex\nplugin2 = Hdd:\\other.xex\n") == 0);
	const char *state = fake_get(&fake, "state");
	CHECK(strstr(state, "consent=1\n") != NULL);
	CHECK(strstr(state, "action=status\n") != NULL);
	CHECK(strstr(state, "last_result=installed\n") != NULL);
	CHECK(log_contains(&fake, "backup: created"));
	CHECK(log_contains(&fake, "next: reboot to apply"));
}

static void test_install_already_active_keeps_backup(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_active);
	fake_put(&fake, "backup", "original");
	CHECK(run_setup(&fake) == SETUP_EXIT_ALREADY_INSTALLED);
	CHECK(strcmp(fake_get(&fake, "backup"), "original") == 0);
	CHECK(strcmp(fake_get(&fake, "launch"), launch_active) == 0);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=already-installed\n") != NULL);
	CHECK(strstr(fake_get(&fake, "state"), "consent=1\n") != NULL);
}

static void test_install_creates_backup_when_already_active(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_active);
	CHECK(run_setup(&fake) == SETUP_EXIT_ALREADY_INSTALLED);
	CHECK(strcmp(fake_get(&fake, "backup"), launch_active) == 0);
	CHECK(strcmp(fake_get(&fake, "launch"), launch_active) == 0);
}

static void test_install_missing_module(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "launch", launch_free);
	CHECK(run_setup(&fake) == SETUP_EXIT_FAILED);
	CHECK(strcmp(fake_get(&fake, "launch"), launch_free) == 0);
	CHECK(fake_get(&fake, "backup") == NULL);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=missing-module\n") != NULL);
}

static void test_install_missing_launch(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	CHECK(run_setup(&fake) == SETUP_EXIT_FAILED);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=missing-launch\n") != NULL);
	CHECK(fake_get(&fake, "backup") == NULL);
}

static void test_install_no_free_slot(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	const char *full = "[Plugins]\nplugin1 = a\nplugin2 = b\nplugin3 = c\n"
		"plugin4 = d\nplugin5 = e\n";
	fake_put(&fake, "launch", full);
	CHECK(run_setup(&fake) == SETUP_EXIT_FAILED);
	CHECK(strcmp(fake_get(&fake, "launch"), full) == 0);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=no-free-slot\n") != NULL);
}

static void test_install_no_plugins_section(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	const char *no_section = "[Settings]\nDefault = \n";
	fake_put(&fake, "launch", no_section);
	CHECK(run_setup(&fake) == SETUP_EXIT_FAILED);
	CHECK(strcmp(fake_get(&fake, "launch"), no_section) == 0);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=no-plugins-section\n") != NULL);
}

static void test_bad_config_is_not_rewritten(void)
{
	fake_io fake;
	fake_init(&fake);
	const char *bad = "action=reboot\n";
	fake_put(&fake, "state", bad);
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	CHECK(run_setup(&fake) == SETUP_EXIT_STATE_INVALID);
	CHECK(strcmp(fake_get(&fake, "state"), bad) == 0);
	CHECK(strcmp(fake_get(&fake, "launch"), launch_free) == 0);
	CHECK(log_contains(&fake, "state: bad config"));
	CHECK(log_contains(&fake, "state: left unchanged"));
}

static void test_state_read_error(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "status", 0, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	fake.read_error = "state";
	CHECK(run_setup(&fake) == SETUP_EXIT_STATE_INVALID);
	CHECK(log_contains(&fake, "state read status 0x00000002"));
	CHECK(strcmp(fake_get(&fake, "launch"), launch_free) == 0);
}

static void test_status(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "status", 0, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_active);
	CHECK(run_setup(&fake) == SETUP_EXIT_STATUS);
	CHECK(strcmp(fake_get(&fake, "launch"), launch_active) == 0);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=status\n") != NULL);
	CHECK(log_contains(&fake, "slot: plugin1"));
	CHECK(log_contains(&fake, "next: no reboot needed"));
}

static void test_disable(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "disable", 1, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_active);
	CHECK(run_setup(&fake) == SETUP_EXIT_DISABLED);
	CHECK(strcmp(fake_get(&fake, "launch"),
		"[Plugins]\nplugin1 = \nplugin2 = Hdd:\\other.xex\n") == 0);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=disabled\n") != NULL);
	CHECK(log_contains(&fake, "next: reboot to apply"));
}

static void test_disable_not_installed(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "disable", 1, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	CHECK(run_setup(&fake) == SETUP_EXIT_NOT_INSTALLED);
	CHECK(strcmp(fake_get(&fake, "launch"), launch_free) == 0);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=not-installed\n") != NULL);
	CHECK(log_contains(&fake, "next: no reboot needed"));
}

static void test_launch_write_failure(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	fake.fail_write = "launch";
	CHECK(run_setup(&fake) == SETUP_EXIT_FAILED);
	CHECK(strcmp(fake_get(&fake, "launch"), launch_free) == 0);
	CHECK(strcmp(fake_get(&fake, "backup"), launch_free) == 0);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=launch-write-failed\n") != NULL);
	CHECK(log_contains(&fake, "launch write status 0x00000001"));
}

static void test_first_run_state_write_failure(void)
{
	fake_io fake;
	fake_init(&fake);
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	fake.fail_write = "state";
	CHECK(run_setup(&fake) == SETUP_EXIT_FIRST_RUN);
	CHECK(fake_get(&fake, "state") == NULL);
	CHECK(strcmp(fake_get(&fake, "launch"), launch_free) == 0);
	CHECK(log_contains(&fake, "state write status 0x00000001"));
}

static void test_crlf_is_preserved(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	const char *crlf = "[Plugins]\r\nplugin1 = \r\nplugin2 = Hdd:\\other.xex\r\n";
	fake_put(&fake, "launch", crlf);
	CHECK(run_setup(&fake) == SETUP_EXIT_INSTALLED);
	CHECK(strcmp(fake_get(&fake, "backup"), crlf) == 0);
	CHECK(strcmp(fake_get(&fake, "launch"),
		"[Plugins]\r\nplugin1 = Hdd:\\OpenPak\\openpak.xex\r\n"
		"plugin2 = Hdd:\\other.xex\r\n") == 0);
}

static void test_install_with_staged_xeunshackle_creates_backup(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	fake_put(&fake, "xe-target", "ORIG-XEUNSHACKLE");
	fake_put(&fake, "xe-staged", "AUTOEXIT-XEUNSHACKLE");
	CHECK(run_setup(&fake) == SETUP_EXIT_INSTALLED);
	CHECK(strcmp(fake_get(&fake, "xe-backup"), "ORIG-XEUNSHACKLE") == 0);
	CHECK(strcmp(fake_get(&fake, "xe-target"), "AUTOEXIT-XEUNSHACKLE") == 0);
	CHECK(log_contains(&fake, "xeunshackle backup: created"));
	CHECK(log_contains(&fake, "xeunshackle: installed"));
	CHECK(strstr(fake_get(&fake, "state"), "last_result=installed\n") != NULL);
}

static void test_install_preserves_existing_xeunshackle_backup(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 1, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_active);
	fake_put(&fake, "backup", launch_free);
	fake_put(&fake, "xe-backup", "FIRST-ORIG");
	fake_put(&fake, "xe-target", "PREV-AUTOEXIT");
	fake_put(&fake, "xe-staged", "NEW-AUTOEXIT");
	CHECK(run_setup(&fake) == SETUP_EXIT_INSTALLED);
	CHECK(strcmp(fake_get(&fake, "xe-backup"), "FIRST-ORIG") == 0);
	CHECK(strcmp(fake_get(&fake, "xe-target"), "NEW-AUTOEXIT") == 0);
	CHECK(log_contains(&fake, "xeunshackle: installed"));
}

static void test_install_fails_when_xeunshackle_target_missing(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	fake_put(&fake, "xe-staged", "AUTOEXIT-XEUNSHACKLE");
	CHECK(run_setup(&fake) == SETUP_EXIT_FAILED);
	CHECK(fake_get(&fake, "xe-backup") == NULL);
	CHECK(fake_get(&fake, "xe-target") == NULL);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=xeunshackle-missing-target\n") != NULL);
}

static void test_install_fails_when_xeunshackle_backup_copy_fails(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "install", 0, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	fake_put(&fake, "xe-target", "ORIG-XEUNSHACKLE");
	fake_put(&fake, "xe-staged", "AUTOEXIT-XEUNSHACKLE");
	fake.fail_copy_dest = "xe-backup";
	CHECK(run_setup(&fake) == SETUP_EXIT_FAILED);
	CHECK(strcmp(fake_get(&fake, "xe-target"), "ORIG-XEUNSHACKLE") == 0);
	CHECK(fake_get(&fake, "xe-backup") == NULL);
	CHECK(strstr(fake_get(&fake, "state"), "last_result=xeunshackle-backup-failed\n") != NULL);
}

static void test_disable_restores_xeunshackle_backup(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "disable", 1, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_active);
	fake_put(&fake, "xe-backup", "ORIG-XEUNSHACKLE");
	fake_put(&fake, "xe-target", "AUTOEXIT-XEUNSHACKLE");
	CHECK(run_setup(&fake) == SETUP_EXIT_DISABLED);
	CHECK(strcmp(fake_get(&fake, "xe-target"), "ORIG-XEUNSHACKLE") == 0);
	CHECK(strcmp(fake_get(&fake, "xe-backup"), "ORIG-XEUNSHACKLE") == 0);
	CHECK(log_contains(&fake, "xeunshackle: restored"));
	CHECK(log_contains(&fake, "next: reboot to apply"));
}

static void test_disable_restores_xeunshackle_when_plugin_inactive(void)
{
	fake_io fake;
	fake_init(&fake);
	put_state(&fake, "disable", 1, "unlinked");
	fake_put(&fake, "module", "M");
	fake_put(&fake, "launch", launch_free);
	fake_put(&fake, "xe-backup", "ORIG-XEUNSHACKLE");
	fake_put(&fake, "xe-target", "AUTOEXIT-XEUNSHACKLE");
	CHECK(run_setup(&fake) == SETUP_EXIT_DISABLED);
	CHECK(strcmp(fake_get(&fake, "xe-target"), "ORIG-XEUNSHACKLE") == 0);
	CHECK(log_contains(&fake, "xeunshackle: restored"));
	CHECK(log_contains(&fake, "next: reboot to apply"));
}

int main(void)
{
	test_first_run();
	test_install();
	test_install_already_active_keeps_backup();
	test_install_creates_backup_when_already_active();
	test_install_missing_module();
	test_install_missing_launch();
	test_install_no_free_slot();
	test_install_no_plugins_section();
	test_bad_config_is_not_rewritten();
	test_state_read_error();
	test_status();
	test_disable();
	test_disable_not_installed();
	test_launch_write_failure();
	test_first_run_state_write_failure();
	test_crlf_is_preserved();
	test_install_with_staged_xeunshackle_creates_backup();
	test_install_preserves_existing_xeunshackle_backup();
	test_install_fails_when_xeunshackle_target_missing();
	test_install_fails_when_xeunshackle_backup_copy_fails();
	test_disable_restores_xeunshackle_backup();
	test_disable_restores_xeunshackle_when_plugin_inactive();
	if (failures)
		fprintf(stderr, "%d setup run checks failed\n", failures);
	return failures ? 1 : 0;
}
