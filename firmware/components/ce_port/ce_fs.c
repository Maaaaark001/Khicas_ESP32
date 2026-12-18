/* ce_fs.c - the CE file API on top of FATFS.
 *
 * KhiCAS is built with STANDALONE (k_csdk.h:49), so it never calls fileioc:
 * its files are TIOS AppVars, reached through os_CreateAppVar/os_GetAppVarData/
 * os_DelAppVar, and listed through os_GetSymTablePtr/os_NextSymEntry. That is
 * four entry points, and they all sit on one directory of ordinary files:
 *
 *     /storage/<name>    raw bytes, exactly what the AppVar data holds
 *
 * Keeping the bytes verbatim matters: read_file() parses the first four bytes of
 * an AppVar as a subtype ("XCAS", "PYCD", "TABL") and the shell writes them
 * itself, so nothing here may add a header.
 *
 * An AppVar is handed out as a var_t* whose data lives in RAM (the shell writes
 * into it in place, then expects the bytes to persist). So every created AppVar
 * stays in a small table; the file is written when the handle is dropped or when
 * the table needs the slot back.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>

#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "wear_levelling.h"

#include "ce_port.h"
#include "ti/vars.h"

static const char *TAG = "ce_fs";

#define CE_ROOT        "/storage"

static wl_handle_t s_wl = WL_INVALID_HANDLE;
#define CE_MAX_APPVAR  8
#define CE_NAME_MAX    16

typedef struct {
	int used;
	char name[CE_NAME_MAX];
	var_t *var;		/* size + data[]; malloc'ed as one block */
	int dirty;
	uint32_t stamp;		/* LRU order for cache eviction */
} ce_appvar_t;

static ce_appvar_t s_vars[CE_MAX_APPVAR];
static uint32_t s_use_seq;

/* CE variable names are at most 8 characters and FATFS wants something
 * printable, so fold anything suspicious into '_'. */
static void ce_path(char *out, size_t cap, const char *name)
{
	size_t n;

	snprintf(out, cap, CE_ROOT "/");
	n = strlen(out);
	for (const char *p = name; *p != 0 && n + 1 < cap; p++) {
		unsigned char c = (unsigned char) *p;

		if (c < 32 || c == '/' || c == '\\' || c == ':' || c == '*' ||
		    c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
			c = '_';
		out[n++] = (char) c;
	}
	out[n] = 0;
	if (n == strlen(CE_ROOT "/"))
		snprintf(out, cap, CE_ROOT "/cefile");
}

/* The shell passes names like "ABC" or "MATX"; compare case-insensitively
 * because FATFS may fold the case of a stored name. */
static int ce_same(const char *a, const char *b)
{
	for (; *a != 0 && *b != 0; a++, b++) {
		int ca = (*a >= 'A' && *a <= 'Z') ? *a + 32 : *a;
		int cb = (*b >= 'A' && *b <= 'Z') ? *b + 32 : *b;

		if (ca != cb)
			return 0;
	}
	return *a == 0 && *b == 0;
}

static void ce_copy_name(char *out, size_t cap, const char *name)
{
	size_t n = 0;

	for (; name[n] != 0 && n + 1 < cap; n++)
		out[n] = name[n];
	out[n] = 0;
}

static ce_appvar_t *ce_find(const char *name)
{
	for (int i = 0; i < CE_MAX_APPVAR; i++)
		if (s_vars[i].used && ce_same(s_vars[i].name, name))
			return &s_vars[i];
	return NULL;
}

static int ce_write_back(ce_appvar_t *v)
{
	char path[96];
	FILE *fp;
	size_t n;

	if (!v->dirty)
		return 0;
	ce_path(path, sizeof path, v->name);
	fp = fopen(path, "wb");
	if (fp == NULL)
		return -1;
	n = fwrite(v->var->data, 1, v->var->size, fp);
	fclose(fp);
	v->dirty = 0;
	return n == v->var->size ? 0 : -1;
}

/* Free a slot, flushing it first. */
static void ce_drop(ce_appvar_t *v)
{
	ce_write_back(v);
	free(v->var);
	memset(v, 0, sizeof *v);
}

static ce_appvar_t *ce_alloc_slot(const char *name, uint16_t size)
{
	ce_appvar_t *v = ce_find(name);

	if (v != NULL)
		ce_drop(v);
	for (int i = 0; i < CE_MAX_APPVAR; i++) {
		if (!s_vars[i].used) {
			v = &s_vars[i];
			break;
		}
	}
	if (v == NULL) {
		/* Table full: recycle the least-recently-used slot. */
		v = &s_vars[0];
		for (int i = 1; i < CE_MAX_APPVAR; i++) {
			if (s_vars[i].stamp < v->stamp)
				v = &s_vars[i];
		}
		ce_drop(v);
	}
	/* One extra zero byte: KhiCAS read_file() peeks at data[size] as a
	 * terminator check, so reading past the AppVar payload must be safe. */
	v->var = (var_t *) malloc(sizeof(var_t) + size + 1);
	if (v->var == NULL)
		return NULL;
	v->var->size = size;
	v->var->data[size] = 0;
	v->used = 1;
	v->dirty = 0;
	v->stamp = ++s_use_seq;
	ce_copy_name(v->name, sizeof v->name, name);
	return v;
}

/* --- AppVars -------------------------------------------------------------- */

var_t *os_CreateAppVar(const char *name, uint16_t size)
{
	ce_appvar_t *v = ce_alloc_slot(name, size);

	if (v == NULL)
		return NULL;
	/* The shell writes the whole payload itself, so start from a known state
	 * rather than whatever the previous contents of the slot were. */
	memset(v->var->data, 0, size);
	v->dirty = 1;
	return v->var;
}

var_t *os_GetAppVarData(const char *name, int *archived)
{
	ce_appvar_t *v = ce_find(name);
	char path[96];
	FILE *fp;
	long size;

	if (archived != NULL)
		*archived = 0;
	if (v != NULL) {
		v->stamp = ++s_use_seq;
		return v->var;
	}

	ce_path(path, sizeof path, name);
	fp = fopen(path, "rb");
	if (fp == NULL)
		return NULL;
	fseek(fp, 0, SEEK_END);
	size = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	if (size < 0 || size > 0xFFFF) {
		fclose(fp);
		return NULL;
	}
	v = ce_alloc_slot(name, (uint16_t) size);
	if (v == NULL) {
		fclose(fp);
		return NULL;
	}
	if (fread(v->var->data, 1, (size_t) size, fp) != (size_t) size) {
		fclose(fp);
		ce_drop(v);
		return NULL;
	}
	v->var->data[size] = 0;
	fclose(fp);
	return v->var;
}

void os_DelAppVar(const char *name)
{
	ce_appvar_t *v = ce_find(name);
	char path[96];

	if (v != NULL) {
		v->dirty = 0;	/* dropping on purpose: do not write it back */
		ce_drop(v);
	}
	ce_path(path, sizeof path, name);
	remove(path);
}

void os_ResAppVar(const char *name, uint16_t size)
{
	ce_appvar_t *v = ce_find(name);

	(void) size;
	if (v != NULL)
		v->dirty = 1;
}

/* --- the OS symbol table -------------------------------------------------- */

/* The shell's file browser walks the symbol table and asks for every entry of
 * type 21 (AppVar). There is no symbol table here, so the directory listing is
 * the table: one entry per file, each one an AppVar. */
#define CE_MAX_ENTRIES 64

/* The shell's os_file_browser() reads the byte just before an entry pointer
 * as an "archived" flag and skips the entry when it is non-zero. The pad row
 * keeps that read in bounds (and zero) for the first entry. */
static struct {
	char pad[CE_NAME_MAX];
	char name[CE_MAX_ENTRIES][CE_NAME_MAX];
} s_sym = {{0}, {{0}}};
static int s_entry_count;
static int s_entry_pos;

static void ce_scan(void)
{
	DIR *d = opendir(CE_ROOT);
	struct dirent *e;

	s_entry_count = 0;
	s_entry_pos = 0;
	if (d == NULL)
		return;
	while ((e = readdir(d)) != NULL && s_entry_count < CE_MAX_ENTRIES) {
		if (e->d_name[0] == '.')
			continue;
		ce_copy_name(s_sym.name[s_entry_count], CE_NAME_MAX, e->d_name);
		s_entry_count++;
	}
	closedir(d);
}

void *os_GetSymTablePtr(void)
{
	ce_scan();
	return s_entry_count > 0 ? (void *) &s_sym.name[0] : NULL;
}

void *os_NextSymEntry(void *entry, uint24_t *type, uint24_t *nameLength,
		      char *name, void **data)
{
	int i;

	(void) entry;
	if (type != NULL)
		*type = 21;
	if (s_entry_pos >= s_entry_count)
		return NULL;
	i = s_entry_pos++;
	if (nameLength != NULL)
		*nameLength = (uint24_t) strlen(s_sym.name[i]);
	if (name != NULL)
		strcpy(name, s_sym.name[i]);
	/* os_file_browser() treats a NULL data pointer as "skip this entry"; the
	 * bytes are loaded later by name, so a non-null marker is enough. */
	if (data != NULL)
		*data = (void *) &s_sym.name[i];
	return (void *) &s_sym.name[i];
}

/* The shell calls this to find scratch space; report the space we have. */
size_t os_MemChk(void **free)
{
	static char scratch[4096];

	if (free != NULL)
		*free = scratch;
	return sizeof scratch;
}

/* os_file_browser() itself belongs to the shell (k_csdk.c:620): it walks the
 * symbol table above and filters by extension. */

/* The AppVars are ordinary files, so the partition has to be mounted before the
 * shell asks for one. The table starts empty; the first save creates the files. */
void ce_fs_info(uint64_t *total, uint64_t *free_bytes)
{
	uint64_t t = 0, f = 0;

	if (esp_vfs_fat_info(CE_ROOT, &t, &f) != ESP_OK) {
		t = f = 0;
	}
	if (total != NULL)
		*total = t;
	if (free_bytes != NULL)
		*free_bytes = f;
}

void ce_fs_flush_all(void)
{
	for (int i = 0; i < CE_MAX_APPVAR; i++) {
		if (s_vars[i].used && ce_write_back(&s_vars[i]) != 0)
			ESP_LOGW(TAG, "flush %s failed", s_vars[i].name);
	}
}

void ce_fs_forget(const char *name)
{
	ce_appvar_t *v;

	if (name == NULL)
		return;
	v = ce_find(name);
	if (v != NULL) {
		v->dirty = 0;   /* discard the cached copy, keep the file as-is */
		ce_drop(v);
	}
}

esp_err_t ce_fs_init(void)
{
	esp_vfs_fat_mount_config_t cfg = {
		.format_if_mount_failed = true,   /* first boot: the partition is blank */
		.max_files = 16,
		.allocation_unit_size = 4096,
		.disk_status_check_enable = false,
		.use_one_fat = false,
	};
	uint64_t total = 0, freeb = 0;
	esp_err_t err;

	memset(s_vars, 0, sizeof s_vars);
	err = esp_vfs_fat_spiflash_mount_rw_wl(CE_ROOT, "storage", &cfg, &s_wl);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "mount %s: %s", CE_ROOT, esp_err_to_name(err));
		return err;
	}
	if (esp_vfs_fat_info(CE_ROOT, &total, &freeb) == ESP_OK)
		ESP_LOGI(TAG, "AppVar store at %s, %u KB total, %u KB free",
		         CE_ROOT, (unsigned) (total / 1024), (unsigned) (freeb / 1024));
	return ESP_OK;
}
