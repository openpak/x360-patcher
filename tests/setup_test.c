#include "setup_core.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
			failures++; \
		} \
	} while (0)

static void test_state_defaults(void)
{
	setup_state state;
	setup_state_init(&state);
	CHECK(state.consent == 0);
	CHECK(state.action == SETUP_ACTION_STATUS);
	CHECK(state.enrollment == SETUP_ENROLLMENT_UNLINKED);
	CHECK(strcmp(state.last_result, "first-run") == 0);
	CHECK(setup_state_parse(&state, "", 0) == 0);
	CHECK(state.action == SETUP_ACTION_STATUS);
	CHECK(state.consent == 0);
}

static void test_state_parse_and_format(void)
{
	const char *text = "version=1\nconsent=1\nenrollment=pending\naction=install\n"
		"last_result=ok\nmodule_version=0x100\n";
	setup_state state;
	CHECK(setup_state_parse(&state, text, strlen(text)) == 1);
	CHECK(state.consent == 1);
	CHECK(state.action == SETUP_ACTION_INSTALL);
	CHECK(state.enrollment == SETUP_ENROLLMENT_PENDING);
	CHECK(strcmp(state.last_result, "ok") == 0);
	CHECK(strcmp(state.module_version, "0x100") == 0);

	char output[256];
	CHECK(setup_state_format(&state, output, sizeof output) == 0);
	CHECK(strstr(output, "consent=1\n") != NULL);
	CHECK(strstr(output, "enrollment=pending\n") != NULL);
	CHECK(strstr(output, "action=install\n") != NULL);
	CHECK(strstr(output, "last_result=ok\n") != NULL);
	CHECK(strstr(output, "module_version=0x100\n") != NULL);

	setup_state round;
	CHECK(setup_state_parse(&round, output, strlen(output)) == 1);
	CHECK(round.consent == state.consent);
	CHECK(round.action == state.action);
	CHECK(round.enrollment == state.enrollment);
	CHECK(strcmp(round.last_result, state.last_result) == 0);
	CHECK(strcmp(round.module_version, state.module_version) == 0);
}

static void test_state_comments_and_unknown_keys(void)
{
	const char *text = "; comment\n  consent = 1\nunknown=value\naction=disable\n";
	setup_state state;
	CHECK(setup_state_parse(&state, text, strlen(text)) == 1);
	CHECK(state.consent == 1);
	CHECK(state.action == SETUP_ACTION_DISABLE);
	CHECK(state.enrollment == SETUP_ENROLLMENT_UNLINKED);
}

static void test_state_rejects_invalid_values(void)
{
	setup_state state;
	const char *bad_action = "action=reboot\n";
	const char *bad_consent = "consent=yes\n";
	const char *bad_enrollment = "enrollment=maybe\n";
	CHECK(setup_state_parse(&state, bad_action, strlen(bad_action)) == -1);
	CHECK(setup_state_parse(&state, bad_consent, strlen(bad_consent)) == -1);
	CHECK(setup_state_parse(&state, bad_enrollment, strlen(bad_enrollment)) == -1);
}

static void test_state_format_rejects_small_buffer(void)
{
	setup_state state;
	setup_state_init(&state);
	char output[4];
	CHECK(setup_state_format(&state, output, sizeof output) == -1);
}

static void test_names(void)
{
	CHECK(strcmp(setup_action_name(SETUP_ACTION_STATUS), "status") == 0);
	CHECK(strcmp(setup_action_name(SETUP_ACTION_INSTALL), "install") == 0);
	CHECK(strcmp(setup_action_name(SETUP_ACTION_DISABLE), "disable") == 0);
	CHECK(strcmp(setup_action_name(99), "unknown") == 0);
	CHECK(strcmp(setup_enrollment_name(SETUP_ENROLLMENT_UNLINKED), "unlinked") == 0);
	CHECK(strcmp(setup_enrollment_name(SETUP_ENROLLMENT_PENDING), "pending") == 0);
	CHECK(strcmp(setup_enrollment_name(SETUP_ENROLLMENT_LINKED), "linked") == 0);
	CHECK(strcmp(setup_enrollment_name(99), "unknown") == 0);
}

static void test_enable_empty_slot(void)
{
	const char *input = "[Plugins]\nplugin1 = \nplugin2 = Hdd:\\other.xex\n";
	char output[256];
	char slot[SETUP_SLOT_MAX];
	int result = setup_launch_enable(input, strlen(input), output, sizeof output,
		"Hdd:\\OpenPak\\openpak.xex", slot, sizeof slot);
	CHECK(result == 1);
	CHECK(strcmp(output, "[Plugins]\nplugin1 = Hdd:\\OpenPak\\openpak.xex\n"
		"plugin2 = Hdd:\\other.xex\n") == 0);
	CHECK(strcmp(slot, "plugin1") == 0);
}

static void test_enable_already_active(void)
{
	const char *input = "[Plugins]\nplugin1 = Hdd:\\other.xex\n"
		"plugin2 = Hdd:\\OpenPak\\openpak.xex\n";
	char output[256];
	char slot[SETUP_SLOT_MAX];
	int result = setup_launch_enable(input, strlen(input), output, sizeof output,
		"Hdd:\\OpenPak\\openpak.xex", slot, sizeof slot);
	CHECK(result == 0);
	CHECK(strcmp(output, input) == 0);
	CHECK(strcmp(slot, "plugin2") == 0);
}

static void test_enable_no_free_slot(void)
{
	const char *input = "[Plugins]\nplugin1 = A\nplugin2 = B\n";
	char output[256];
	char slot[SETUP_SLOT_MAX];
	int result = setup_launch_enable(input, strlen(input), output, sizeof output,
		"Hdd:\\OpenPak\\openpak.xex", slot, sizeof slot);
	CHECK(result == -1);
}

static void test_enable_no_section(void)
{
	const char *input = "[Settings]\nplugin1 = \n";
	char output[256];
	char slot[SETUP_SLOT_MAX];
	int result = setup_launch_enable(input, strlen(input), output, sizeof output,
		"Hdd:\\OpenPak\\openpak.xex", slot, sizeof slot);
	CHECK(result == -2);
}

static void test_enable_crlf_and_comments(void)
{
	const char *input = "; keep\r\n[plugins]\r\nplugin1 = \r\n[Settings]\r\nx = y\r\n";
	char output[256];
	char slot[SETUP_SLOT_MAX];
	int result = setup_launch_enable(input, strlen(input), output, sizeof output,
		"Hdd:\\OpenPak\\openpak.xex", slot, sizeof slot);
	CHECK(result == 1);
	CHECK(strcmp(output, "; keep\r\n[plugins]\r\nplugin1 = Hdd:\\OpenPak\\openpak.xex\r\n"
		"[Settings]\r\nx = y\r\n") == 0);
	CHECK(strcmp(slot, "plugin1") == 0);
}

static void test_enable_uppercase_key(void)
{
	const char *input = "[Plugins]\nPLUGIN5 =\n";
	char output[256];
	char slot[SETUP_SLOT_MAX];
	int result = setup_launch_enable(input, strlen(input), output, sizeof output,
		"Usb:\\OpenPak\\openpak.xex", slot, sizeof slot);
	CHECK(result == 1);
	CHECK(strcmp(output, "[Plugins]\nPLUGIN5 =Usb:\\OpenPak\\openpak.xex\n") == 0);
	CHECK(strcmp(slot, "plugin5") == 0);
}

static void test_enable_rejects_small_output(void)
{
	const char *input = "[Plugins]\nplugin1 = \n";
	char output[8];
	char slot[SETUP_SLOT_MAX];
	CHECK(setup_launch_enable(input, strlen(input), output, sizeof output,
		"Hdd:\\OpenPak\\openpak.xex", slot, sizeof slot) == -3);
}

static void test_disable_active_slot(void)
{
	const char *input = "[Plugins]\nplugin1 = Hdd:\\OpenPak\\openpak.xex\n"
		"plugin2 = Hdd:\\other.xex\n";
	char output[256];
	int result = setup_launch_disable(input, strlen(input), output, sizeof output,
		"Hdd:\\OpenPak\\openpak.xex");
	CHECK(result == 1);
	CHECK(strcmp(output, "[Plugins]\nplugin1 = \nplugin2 = Hdd:\\other.xex\n") == 0);
}

static void test_disable_crlf(void)
{
	const char *input = "[Plugins]\r\nplugin1 = Hdd:\\OpenPak\\openpak.xex\r\n";
	char output[256];
	int result = setup_launch_disable(input, strlen(input), output, sizeof output,
		"Hdd:\\OpenPak\\openpak.xex");
	CHECK(result == 1);
	CHECK(strcmp(output, "[Plugins]\r\nplugin1 = \r\n") == 0);
}

static void test_disable_not_present(void)
{
	const char *input = "[Plugins]\nplugin1 = Hdd:\\other.xex\n";
	char output[256];
	int result = setup_launch_disable(input, strlen(input), output, sizeof output,
		"Hdd:\\OpenPak\\openpak.xex");
	CHECK(result == 0);
	CHECK(strcmp(output, input) == 0);
}

static void test_active_detection(void)
{
	const char *input = "[Plugins]\nplugin1 = Hdd:\\OpenPak\\openpak.xex\n";
	char slot[SETUP_SLOT_MAX];
	CHECK(setup_launch_active(input, strlen(input), "Hdd:\\OpenPak\\openpak.xex",
		slot, sizeof slot) == 1);
	CHECK(strcmp(slot, "plugin1") == 0);
	CHECK(setup_launch_active(input, strlen(input), "Hdd:\\other.xex",
		slot, sizeof slot) == 0);
}

static void test_active_ignores_other_sections(void)
{
	const char *input = "[Settings]\nplugin1 = Hdd:\\OpenPak\\openpak.xex\n";
	char slot[SETUP_SLOT_MAX];
	CHECK(setup_launch_active(input, strlen(input), "Hdd:\\OpenPak\\openpak.xex",
		slot, sizeof slot) == 0);
}

int main(void)
{
	test_state_defaults();
	test_state_parse_and_format();
	test_state_comments_and_unknown_keys();
	test_state_rejects_invalid_values();
	test_state_format_rejects_small_buffer();
	test_names();
	test_enable_empty_slot();
	test_enable_already_active();
	test_enable_no_free_slot();
	test_enable_no_section();
	test_enable_crlf_and_comments();
	test_enable_uppercase_key();
	test_enable_rejects_small_output();
	test_disable_active_slot();
	test_disable_crlf();
	test_disable_not_present();
	test_active_detection();
	test_active_ignores_other_sections();
	if (failures)
		fprintf(stderr, "%d setup core checks failed\n", failures);
	return failures ? 1 : 0;
}
