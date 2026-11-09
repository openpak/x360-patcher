#include "setup_core.h"

typedef struct {
	size_t start;
	size_t body_end;
	size_t end;
} line_span;

static size_t text_length(const char *s)
{
	size_t n = 0;
	while (s[n])
		n++;
	return n;
}

static char lower_char(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static int is_space(char c)
{
	return c == ' ' || c == '\t' || c == '\v' || c == '\f';
}

static int equal_ci(const char *value, size_t length, const char *word)
{
	size_t word_length = text_length(word);
	if (length != word_length)
		return 0;
	for (size_t i = 0; i < length; i++)
		if (lower_char(value[i]) != lower_char(word[i]))
			return 0;
	return 1;
}

static void copy_text(char *dst, size_t capacity, const char *src)
{
	size_t i = 0;
	if (!capacity)
		return;
	while (src[i] && i + 1 < capacity) {
		dst[i] = src[i];
		i++;
	}
	dst[i] = 0;
}

static void copy_span(char *dst, size_t capacity, const char *src, size_t length)
{
	size_t i = 0;
	if (!capacity)
		return;
	while (i < length && i + 1 < capacity) {
		dst[i] = src[i];
		i++;
	}
	dst[i] = 0;
}

static void copy_bytes(char *dst, const char *src, size_t length)
{
	for (size_t i = 0; i < length; i++)
		dst[i] = src[i];
}

static int append_span(char *out, size_t capacity, size_t *length, const char *text, size_t count)
{
	if (*length + count + 1 > capacity)
		return 0;
	for (size_t i = 0; i < count; i++)
		out[*length + i] = text[i];
	*length += count;
	out[*length] = 0;
	return 1;
}

static int append_text(char *out, size_t capacity, size_t *length, const char *text)
{
	return append_span(out, capacity, length, text, text_length(text));
}

static int append_uint(char *out, size_t capacity, size_t *length, unsigned value)
{
	char digits[10];
	char reversed[10];
	size_t count = 0;
	do {
		digits[count++] = (char)('0' + value % 10);
		value /= 10;
	} while (value);
	for (size_t i = 0; i < count; i++)
		reversed[i] = digits[count - 1 - i];
	return append_span(out, capacity, length, reversed, count);
}

static int split_line(const char *line, size_t length, const char **key, size_t *key_length,
	const char **value, size_t *value_length)
{
	size_t start = 0;
	while (start < length && is_space(line[start]))
		start++;
	if (start == length || line[start] == ';' || line[start] == '#')
		return 0;
	size_t equals = start;
	while (equals < length && line[equals] != '=')
		equals++;
	if (equals == length)
		return 0;
	size_t key_end = equals;
	while (key_end > start && is_space(line[key_end - 1]))
		key_end--;
	size_t value_start = equals + 1;
	while (value_start < length && is_space(line[value_start]))
		value_start++;
	size_t value_end = length;
	while (value_end > value_start && is_space(line[value_end - 1]))
		value_end--;
	*key = line + start;
	*key_length = key_end - start;
	*value = line + value_start;
	*value_length = value_end - value_start;
	return 1;
}

static int enrollment_parse(const char *value, size_t length)
{
	if (equal_ci(value, length, "unlinked"))
		return SETUP_ENROLLMENT_UNLINKED;
	if (equal_ci(value, length, "pending"))
		return SETUP_ENROLLMENT_PENDING;
	if (equal_ci(value, length, "linked"))
		return SETUP_ENROLLMENT_LINKED;
	return -1;
}

void setup_state_init(setup_state *state)
{
	state->consent = 0;
	state->action = SETUP_ACTION_STATUS;
	state->enrollment = SETUP_ENROLLMENT_UNLINKED;
	state->module_version[0] = 0;
	copy_text(state->last_result, sizeof state->last_result, "first-run");
}

int setup_state_parse(setup_state *state, const char *text, size_t length)
{
	setup_state_init(state);
	int recognized = 0;
	size_t position = 0;
	while (position < length) {
		size_t start = position;
		while (position < length && text[position] != '\n')
			position++;
		size_t end = position;
		if (position < length)
			position++;
		if (end > start && text[end - 1] == '\r')
			end--;
		const char *key;
		const char *value;
		size_t key_length;
		size_t value_length;
		if (!split_line(text + start, end - start, &key, &key_length, &value, &value_length))
			continue;
		if (equal_ci(key, key_length, "version")) {
			recognized++;
		} else if (equal_ci(key, key_length, "consent")) {
			recognized++;
			if (value_length != 1 || (value[0] != '0' && value[0] != '1'))
				return -1;
			state->consent = value[0] - '0';
		} else if (equal_ci(key, key_length, "enrollment")) {
			recognized++;
			int enrollment = enrollment_parse(value, value_length);
			if (enrollment < 0)
				return -1;
			state->enrollment = enrollment;
		} else if (equal_ci(key, key_length, "action")) {
			recognized++;
			int action = setup_action_parse(value, value_length);
			if (action < 0)
				return -1;
			state->action = action;
		} else if (equal_ci(key, key_length, "last_result")) {
			recognized++;
			if (value_length >= sizeof state->last_result)
				return -1;
			copy_span(state->last_result, sizeof state->last_result, value, value_length);
		} else if (equal_ci(key, key_length, "module_version")) {
			recognized++;
			if (value_length >= sizeof state->module_version)
				return -1;
			copy_span(state->module_version, sizeof state->module_version, value, value_length);
		}
	}
	return recognized ? 1 : 0;
}

int setup_state_format(const setup_state *state, char *out, size_t capacity)
{
	size_t length = 0;
	if (!capacity)
		return -1;
	out[0] = 0;
	if (!append_text(out, capacity, &length, "version=1\n"))
		return -1;
	if (!append_text(out, capacity, &length, "consent="))
		return -1;
	if (!append_uint(out, capacity, &length, (unsigned)state->consent))
		return -1;
	if (!append_text(out, capacity, &length, "\nenrollment="))
		return -1;
	if (!append_text(out, capacity, &length, setup_enrollment_name(state->enrollment)))
		return -1;
	if (!append_text(out, capacity, &length, "\naction="))
		return -1;
	if (!append_text(out, capacity, &length, setup_action_name(state->action)))
		return -1;
	if (!append_text(out, capacity, &length, "\nlast_result="))
		return -1;
	if (!append_text(out, capacity, &length, state->last_result))
		return -1;
	if (!append_text(out, capacity, &length, "\nmodule_version="))
		return -1;
	if (!append_text(out, capacity, &length, state->module_version))
		return -1;
	if (!append_text(out, capacity, &length, "\n"))
		return -1;
	return 0;
}

int setup_action_parse(const char *value, size_t length)
{
	if (equal_ci(value, length, "status"))
		return SETUP_ACTION_STATUS;
	if (equal_ci(value, length, "install"))
		return SETUP_ACTION_INSTALL;
	if (equal_ci(value, length, "disable"))
		return SETUP_ACTION_DISABLE;
	return -1;
}

const char *setup_action_name(int action)
{
	switch (action) {
	case SETUP_ACTION_STATUS:
		return "status";
	case SETUP_ACTION_INSTALL:
		return "install";
	case SETUP_ACTION_DISABLE:
		return "disable";
	default:
		return "unknown";
	}
}

const char *setup_enrollment_name(int enrollment)
{
	switch (enrollment) {
	case SETUP_ENROLLMENT_UNLINKED:
		return "unlinked";
	case SETUP_ENROLLMENT_PENDING:
		return "pending";
	case SETUP_ENROLLMENT_LINKED:
		return "linked";
	default:
		return "unknown";
	}
}

static int line_next(const char *text, size_t length, size_t *position, line_span *line)
{
	if (*position >= length)
		return 0;
	line->start = *position;
	size_t index = *position;
	while (index < length && text[index] != '\n')
		index++;
	line->end = index < length ? index + 1 : length;
	line->body_end = index;
	if (line->body_end > line->start && text[line->body_end - 1] == '\r')
		line->body_end--;
	*position = line->end;
	return 1;
}

static int section_span(const char *text, const line_span *line, size_t *name_start, size_t *name_length)
{
	size_t start = line->start;
	while (start < line->body_end && is_space(text[start]))
		start++;
	size_t end = line->body_end;
	while (end > start && is_space(text[end - 1]))
		end--;
	if (end <= start || text[start] != '[' || text[end - 1] != ']')
		return 0;
	*name_start = start + 1;
	*name_length = end - start - 2;
	return 1;
}

static int plugin_line(const char *text, const line_span *line, size_t *value_start,
	size_t *value_end, int *slot)
{
	static const char prefix[] = "plugin";
	size_t index = line->start;
	while (index < line->body_end && is_space(text[index]))
		index++;
	for (size_t i = 0; i < 6; i++) {
		if (index + i >= line->body_end || lower_char(text[index + i]) != prefix[i])
			return 0;
	}
	index += 6;
	if (index >= line->body_end || text[index] < '1' || text[index] > '9')
		return 0;
	*slot = text[index] - '0';
	index++;
	while (index < line->body_end && is_space(text[index]))
		index++;
	if (index >= line->body_end || text[index] != '=')
		return 0;
	index++;
	while (index < line->body_end && is_space(text[index]))
		index++;
	*value_start = index;
	*value_end = line->body_end;
	while (*value_end > *value_start && is_space(text[*value_end - 1]))
		(*value_end)--;
	return 1;
}

static void copy_slot(char *slot, size_t capacity, int index)
{
	char text[] = "plugin0";
	text[6] = (char)('0' + index);
	copy_text(slot, capacity, text);
}

int setup_launch_enable(const char *input, size_t input_length, char *out, size_t capacity,
	const char *plugin_path, char *slot, size_t slot_capacity)
{
	if (capacity <= input_length)
		return -3;
	size_t plugin_length = text_length(plugin_path);
	size_t position = 0;
	int in_plugins = 0;
	int found_section = 0;
	int chosen = 0;
	size_t chosen_start = 0;
	size_t chosen_end = 0;
	int chosen_slot = 0;
	line_span line;
	while (line_next(input, input_length, &position, &line)) {
		size_t name_start;
		size_t name_length;
		if (section_span(input, &line, &name_start, &name_length)) {
			in_plugins = equal_ci(input + name_start, name_length, "Plugins");
			if (in_plugins)
				found_section = 1;
			continue;
		}
		if (!in_plugins)
			continue;
		size_t value_start;
		size_t value_end;
		int index;
		if (!plugin_line(input, &line, &value_start, &value_end, &index))
			continue;
		if (equal_ci(input + value_start, value_end - value_start, plugin_path)) {
			copy_slot(slot, slot_capacity, index);
			copy_bytes(out, input, input_length);
			out[input_length] = 0;
			return 0;
		}
		if (!chosen && value_start == value_end) {
			chosen = 1;
			chosen_start = value_start;
			chosen_end = value_end;
			chosen_slot = index;
		}
	}
	if (!found_section)
		return -2;
	if (!chosen)
		return -1;
	size_t new_length = chosen_start + plugin_length + (input_length - chosen_end);
	if (new_length + 1 > capacity)
		return -3;
	copy_bytes(out, input, chosen_start);
	copy_bytes(out + chosen_start, plugin_path, plugin_length);
	copy_bytes(out + chosen_start + plugin_length, input + chosen_end, input_length - chosen_end);
	out[new_length] = 0;
	copy_slot(slot, slot_capacity, chosen_slot);
	return 1;
}

int setup_launch_disable(const char *input, size_t input_length, char *out, size_t capacity,
	const char *plugin_path)
{
	if (capacity <= input_length)
		return -3;
	size_t position = 0;
	int in_plugins = 0;
	line_span line;
	while (line_next(input, input_length, &position, &line)) {
		size_t name_start;
		size_t name_length;
		if (section_span(input, &line, &name_start, &name_length)) {
			in_plugins = equal_ci(input + name_start, name_length, "Plugins");
			continue;
		}
		if (!in_plugins)
			continue;
		size_t value_start;
		size_t value_end;
		int index;
		if (!plugin_line(input, &line, &value_start, &value_end, &index))
			continue;
		(void)index;
		if (!equal_ci(input + value_start, value_end - value_start, plugin_path))
			continue;
		size_t new_length = value_start + (input_length - line.body_end);
		if (new_length + 1 > capacity)
			return -3;
		copy_bytes(out, input, value_start);
		copy_bytes(out + value_start, input + line.body_end, input_length - line.body_end);
		out[new_length] = 0;
		return 1;
	}
	copy_bytes(out, input, input_length);
	out[input_length] = 0;
	return 0;
}

int setup_launch_active(const char *input, size_t input_length, const char *plugin_path,
	char *slot, size_t slot_capacity)
{
	size_t position = 0;
	int in_plugins = 0;
	line_span line;
	while (line_next(input, input_length, &position, &line)) {
		size_t name_start;
		size_t name_length;
		if (section_span(input, &line, &name_start, &name_length)) {
			in_plugins = equal_ci(input + name_start, name_length, "Plugins");
			continue;
		}
		if (!in_plugins)
			continue;
		size_t value_start;
		size_t value_end;
		int index;
		if (!plugin_line(input, &line, &value_start, &value_end, &index))
			continue;
		if (equal_ci(input + value_start, value_end - value_start, plugin_path)) {
			copy_slot(slot, slot_capacity, index);
			return 1;
		}
	}
	return 0;
}
