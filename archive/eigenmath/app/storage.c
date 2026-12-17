// storage.c - FATFS on the "storage" partition, and the file API the UI needs.
//
// The same ui_fs_* functions exist in the simulator (sim/sim_win32.c) on top of a
// plain directory, so the file browser, the script runner and the plotter are one
// set of sources on both sides. Deleting a file only moves it into /.trash, so a
// mistyped DEL never destroys a script.
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/unistd.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "wear_levelling.h"

#include "storage.h"
#include "ui_apps.h"

static const char *TAG = "storage";
static wl_handle_t s_wl = WL_INVALID_HANDLE;

int storage_init(void)
{
	esp_vfs_fat_mount_config_t cfg = {
		.format_if_mount_failed = true,   // first boot: the partition is blank
		.max_files = 6,
		.allocation_unit_size = 4096,
		.disk_status_check_enable = false,
		.use_one_fat = false,
	};
	esp_err_t err = esp_vfs_fat_spiflash_mount_rw_wl(STORAGE_ROOT, "storage", &cfg, &s_wl);
	uint64_t total = 0, freeb = 0;

	if (err != ESP_OK) {
		ESP_LOGE(TAG, "mount failed: %s", esp_err_to_name(err));
		return -1;
	}
	if (esp_vfs_fat_info(STORAGE_ROOT, &total, &freeb) == ESP_OK)
		ESP_LOGI(TAG, "mounted, %u KB total, %u KB free",
		         (unsigned) (total / 1024), (unsigned) (freeb / 1024));
	return 0;
}

static void path_of(char *dst, size_t cap, const char *name)
{
	size_t n = strlen(name);

	// No paths from the UI: strip any directory part, a "/" would escape the mount.
	while (n > 0 && (name[n - 1] == '/' || name[n - 1] == '\\'))
		n--;
	if (n >= cap - sizeof STORAGE_ROOT - 2)
		n = cap - sizeof STORAGE_ROOT - 3;
	snprintf(dst, cap, "%s/%.*s", STORAGE_ROOT, (int) n, name);
}

int ui_fs_list(int idx, ui_file_t *out)
{
	DIR *d;
	struct dirent *e;
	struct stat st;
	char path[320];
	int seen = 0;

	if (out == NULL)
		return -1;
	d = opendir(STORAGE_ROOT);
	if (d == NULL)
		return 1;
	while ((e = readdir(d)) != NULL) {
		size_t k;

		if (e->d_name[0] == '.')
			continue;
		path_of(path, sizeof path, e->d_name);
		if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
			continue;
		if (seen == idx) {
			k = strlen(e->d_name);
			if (k >= sizeof out->name)
				k = sizeof out->name - 1;
			memcpy(out->name, e->d_name, k);
			out->name[k] = 0;
			out->size = (long) st.st_size;
			closedir(d);
			return 0;
		}
		seen++;
	}
	closedir(d);
	return 1;
}

int ui_fs_read(const char *name, char *buf, int cap)
{
	char path[320];
	FILE *f;
	int n;

	if (cap <= 0)
		return 0;
	path_of(path, sizeof path, name);
	f = fopen(path, "rb");
	if (f == NULL)
		return -1;
	n = (int) fread(buf, 1, (size_t) cap, f);
	fclose(f);
	return n;
}

int ui_fs_write(const char *name, const char *data, int len)
{
	char path[320];
	FILE *f;

	path_of(path, sizeof path, name);
	f = fopen(path, "wb");
	if (f == NULL)
		return -1;
	if (len > 0 && fwrite(data, 1, (size_t) len, f) != (size_t) len) {
		fclose(f);
		return -1;
	}
	fclose(f);
	return 0;
}

int ui_fs_remove(const char *name)
{
	char src[320];
	char dst[320];
	int i;

	mkdir(STORAGE_ROOT "/.trash", 0777);
	path_of(src, sizeof src, name);
	for (i = 1; i < 1000; i++) {
		snprintf(dst, sizeof dst, "%s/.trash/%s.%d", STORAGE_ROOT, name, i);
		if (rename(src, dst) == 0)
			return 0;
	}
	return -1;
}

long ui_fs_free(void)
{
	uint64_t total = 0, freeb = 0;

	if (esp_vfs_fat_info(STORAGE_ROOT, &total, &freeb) != ESP_OK)
		return -1;
	if (freeb > 2000000000ULL)
		return 2000000000L;
	return (long) freeb;
}
