#include "xsdk/kernel.h"
#include "setup_run.h"
#include <stddef.h>

#if !defined(__XSDK__)
#error "Build with the patched powerpc-xsdk-elf compiler; stock PowerPC ABI is incompatible"
#endif

/* Standalone setup title: no title CRT, heap, TLS, graphics hooks, credentials
 * or network access.  The portable action logic lives in setup_run.c. */
typedef struct {
	uint16_t major, minor, build, qfe;
} KernelVersion;
extern const KernelVersion *const XboxKrnlVersion;

#define SETUP_VERSION 0x00000200u

#define STATE_PATH "\\Device\\Harddisk0\\Partition1\\OpenPak\\setup.ini"
#define MODULE_PATH "\\Device\\Harddisk0\\Partition1\\OpenPak\\openpak.xex"
#define LAUNCH_PATH "\\Device\\Harddisk0\\Partition1\\launch.ini"
#define BACKUP_PATH "\\Device\\Harddisk0\\Partition1\\launch.ini.openpak-original"
#define PLUGIN_PATH "Hdd:\\OpenPak\\openpak.xex"
#define XEUNSHACKLE_STAGED_PATH "\\Device\\Harddisk0\\Partition1\\OpenPak\\xeunshackle-autoexit.xex"
#define XEUNSHACKLE_TARGET_PATH "\\Device\\Harddisk0\\Partition1\\BadUpdatePayload\\default.xex"
#define XEUNSHACKLE_BACKUP_PATH "\\Device\\Harddisk0\\Partition1\\BadUpdatePayload\\default.xex.openpak-original"

static HANDLE log_file;
static char copy_buffer[32768];

static const char *const log_paths[] = {
	"\\Device\\Harddisk0\\Partition1\\openpak-setup.log",
	"\\Device\\Mass0\\openpak-setup.log",
	"\\Device\\Mass1\\openpak-setup.log",
	"\\Device\\Mass2\\openpak-setup.log",
};

static uint32_t text_length(const char *text)
{
	uint32_t length = 0;
	while (text[length])
		length++;
	return length;
}

static void write_log(const char *line, uint32_t length)
{
	(void)DbgPrint("%s", line);
	if (!log_file)
		return;
	IO_STATUS_BLOCK io;
	NTSTATUS status = NtWriteFile(log_file, 0, NULL, NULL, &io, line, length, NULL);
	if (!NT_SUCCESS(status) || !NT_SUCCESS(io.status) || io.information != length) {
		(void)NtClose(log_file);
		log_file = 0;
		(void)DbgPrint("OpenPak setup: log write failed; debugger logging only\n");
	}
}

static void open_log(void)
{
	for (unsigned i = 0; i < sizeof log_paths / sizeof log_paths[0]; i++) {
		uint16_t length = (uint16_t)text_length(log_paths[i]);
		ANSI_STRING name = { length, (uint16_t)(length + 1), log_paths[i] };
		OBJECT_ATTRIBUTES attributes = { .name = &name };
		IO_STATUS_BLOCK io;
		HANDLE file = 0;
		NTSTATUS status =
			NtCreateFile(&file, GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL,
				FILE_SHARE_READ, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
		if (NT_SUCCESS(status)) {
			log_file = file;
			return;
		}
	}
	(void)DbgPrint("OpenPak setup: no writable log device; debugger logging only\n");
}

static void log_line(const char *label, const char *value)
{
	char line[192];
	uint32_t length = 0;
	while (*label && length < 80)
		line[length++] = *label++;
	if (length < sizeof line - 1)
		line[length++] = ':';
	if (length < sizeof line - 1)
		line[length++] = ' ';
	while (*value && length < sizeof line - 2)
		line[length++] = *value++;
	if (length < sizeof line - 1)
		line[length++] = '\n';
	line[length] = 0;
	write_log(line, length);
}

static void log_value(const char *label, uint32_t value)
{
	char line[128];
	uint32_t length = 0;
	while (*label && length < 80)
		line[length++] = *label++;
	line[length++] = ' ';
	line[length++] = '0';
	line[length++] = 'x';
	for (int shift = 28; shift >= 0; shift -= 4)
		line[length++] = "0123456789abcdef"[(value >> shift) & 15];
	line[length++] = '\n';
	line[length] = 0;
	write_log(line, length);
}

static int file_exists(const char *path)
{
	uint16_t length = (uint16_t)text_length(path);
	ANSI_STRING name = { length, (uint16_t)(length + 1), path };
	OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io;
	HANDLE file = 0;
	NTSTATUS status = NtCreateFile(&file, GENERIC_READ | SYNCHRONIZE, &attributes, &io, NULL,
		FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (!NT_SUCCESS(status))
		return 0;
	(void)NtClose(file);
	return 1;
}

static NTSTATUS read_file(const char *path, char *buffer, uint32_t capacity, uint32_t *length)
{
	uint16_t name_length = (uint16_t)text_length(path);
	ANSI_STRING name = { name_length, (uint16_t)(name_length + 1), path };
	OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io;
	HANDLE file = 0;
	NTSTATUS status = NtCreateFile(&file, GENERIC_READ | SYNCHRONIZE, &attributes, &io, NULL,
		FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (!NT_SUCCESS(status))
		return status;
	status = NtReadFile(file, 0, NULL, NULL, &io, buffer, capacity, NULL);
	if (status == STATUS_END_OF_FILE)
		status = STATUS_SUCCESS;
	if (NT_SUCCESS(status) && !NT_SUCCESS(io.status))
		status = io.status;
	if (NT_SUCCESS(status))
		*length = io.information;
	(void)NtClose(file);
	return status;
}

static NTSTATUS write_file(const char *path, const char *data, uint32_t length)
{
	uint16_t name_length = (uint16_t)text_length(path);
	ANSI_STRING name = { name_length, (uint16_t)(name_length + 1), path };
	OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io;
	HANDLE file = 0;
	NTSTATUS status = NtCreateFile(&file, GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL,
		FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OVERWRITE_IF,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (!NT_SUCCESS(status))
		return status;
	status = NtWriteFile(file, 0, NULL, NULL, &io, data, length, NULL);
	if (NT_SUCCESS(status) && (!NT_SUCCESS(io.status) || io.information != length))
		status = NT_SUCCESS(io.status) ? STATUS_UNSUCCESSFUL : io.status;
	(void)NtClose(file);
	return status;
}

static NTSTATUS copy_file(const char *source_path, const char *dest_path)
{
	uint16_t src_len = (uint16_t)text_length(source_path);
	ANSI_STRING src_name = { src_len, (uint16_t)(src_len + 1), source_path };
	OBJECT_ATTRIBUTES src_attr = { .name = &src_name };
	IO_STATUS_BLOCK io;
	HANDLE src = 0;
	NTSTATUS status = NtCreateFile(&src, GENERIC_READ | SYNCHRONIZE, &src_attr, &io, NULL,
		FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (!NT_SUCCESS(status))
		return status;

	uint16_t dst_len = (uint16_t)text_length(dest_path);
	ANSI_STRING dst_name = { dst_len, (uint16_t)(dst_len + 1), dest_path };
	OBJECT_ATTRIBUTES dst_attr = { .name = &dst_name };
	HANDLE dst = 0;
	status = NtCreateFile(&dst, GENERIC_WRITE | SYNCHRONIZE, &dst_attr, &io, NULL,
		FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OVERWRITE_IF,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (!NT_SUCCESS(status)) {
		(void)NtClose(src);
		return status;
	}

	uint32_t total = 0;
	for (;;) {
		status = NtReadFile(src, 0, NULL, NULL, &io, copy_buffer, (uint32_t)sizeof copy_buffer, NULL);
		if (status == STATUS_END_OF_FILE) {
			status = STATUS_SUCCESS;
			break;
		}
		if (!NT_SUCCESS(status))
			break;
		if (!NT_SUCCESS(io.status)) {
			status = io.status;
			break;
		}
		uint32_t chunk = io.information;
		if (chunk == 0)
			break;
		status = NtWriteFile(dst, 0, NULL, NULL, &io, copy_buffer, chunk, NULL);
		if (!NT_SUCCESS(status))
			break;
		if (!NT_SUCCESS(io.status) || io.information != chunk) {
			status = NT_SUCCESS(io.status) ? STATUS_UNSUCCESSFUL : io.status;
			break;
		}
		total += chunk;
	}

	(void)NtClose(dst);
	(void)NtClose(src);
	if (NT_SUCCESS(status) && total == 0)
		return STATUS_UNSUCCESSFUL;
	return status;
}

static int io_exists(void *context, const char *path)
{
	(void)context;
	return file_exists(path);
}

static int io_read(void *context, const char *path, char *buffer, uint32_t capacity, uint32_t *length)
{
	(void)context;
	NTSTATUS status = read_file(path, buffer, capacity, length);
	if (status == STATUS_OBJECT_NAME_NOT_FOUND)
		return SETUP_IO_NOT_FOUND;
	if (!NT_SUCCESS(status))
		return SETUP_IO_ERROR;
	return SETUP_IO_OK;
}

static int io_write(void *context, const char *path, const char *data, uint32_t length)
{
	(void)context;
	return NT_SUCCESS(write_file(path, data, length));
}

static int io_copy(void *context, const char *source, const char *dest)
{
	(void)context;
	return NT_SUCCESS(copy_file(source, dest));
}

static void io_log(void *context, const char *label, const char *value)
{
	(void)context;
	log_line(label, value);
}

static void io_log_value(void *context, const char *label, uint32_t value)
{
	(void)context;
	log_value(label, value);
}

static void finish(void)
{
	if (log_file) {
		(void)NtClose(log_file);
		log_file = 0;
	}
	XamLoaderTerminateTitle();
	for (;;) {
		const int64_t interval = -10000000;
		(void)KeDelayExecutionThread(0, 0, &interval);
	}
}

void setup_entry(void)
{
	open_log();
	log_value("OpenPak setup scaffold version", SETUP_VERSION);
	const KernelVersion *version = XboxKrnlVersion;
	if (version) {
		log_value("kernel major/minor", (uint32_t)version->major << 16 | version->minor);
		log_value("kernel build/qfe", (uint32_t)version->build << 16 | version->qfe);
	} else {
		log_line("kernel", "unavailable");
	}
	setup_io io = { io_exists, io_read, io_write, io_copy, io_log, io_log_value, NULL };
	setup_paths paths = {
		STATE_PATH,
		MODULE_PATH,
		LAUNCH_PATH,
		BACKUP_PATH,
		PLUGIN_PATH,
		XEUNSHACKLE_STAGED_PATH,
		XEUNSHACKLE_TARGET_PATH,
		XEUNSHACKLE_BACKUP_PATH,
	};
	(void)setup_run(&io, &paths);
	finish();
}
