// sim_win32.c - PC simulator for the handheld CAS: a Win32 window that renders the
// portable UI (calc_ui.c) at 240x320 next to a virtual keypad, and runs the real
// Eigenmath engine on a worker thread - the same split as core 0 / core 1 on the
// ESP32, so the ported code keeps the same shape.
//
//   sim.exe                                        interactive window
//   sim.exe --shot out.ppm --keys "2+2{ENTER}"     headless frame dump
//   sim.exe --scale 3                              window zoom (default 2)
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "calc_ui.h"
#include "cas_font_metrics.h"
#include "cas_port.h"
#include "ui_apps.h"

void cas_run(char *buf);
struct atom *cas_last_result(void);

// ------------------------------------------------------------- filesystem -----
// On the device these live in a FATFS partition ("storage", about 12 MB); on the
// PC they are ordinary files in sim/files, next to the sources. Deleting only
// moves a file into sim/files/.trash, so a mistyped DEL never destroys a script.

static char s_fs_dir[MAX_PATH];
static char s_fs_trash[MAX_PATH];

static void fs_init(void)
{
	char exe[MAX_PATH];
	char *p;
	DWORD n = GetModuleFileNameA(NULL, exe, (DWORD) sizeof exe);

	exe[sizeof exe - 1] = 0;
	if (n == 0)
		lstrcpyA(exe, "calc_sim.exe");
	p = strrchr(exe, '\\');
	if (p != NULL)
		*p = 0;
	else
		lstrcpyA(exe, ".");
	wsprintfA(s_fs_dir, "%s\\..\\files", exe);
	wsprintfA(s_fs_trash, "%s\\.trash", s_fs_dir);
	CreateDirectoryA(s_fs_dir, NULL);
}

static void fs_path(char *dst, int cap, const char *name)
{
	size_t a, b, lim = (size_t) cap - 1;

	if (s_fs_dir[0] == 0)
		fs_init();
	a = strlen(s_fs_dir);
	if (a > lim)
		a = lim;
	memcpy(dst, s_fs_dir, a);
	if (a < lim) {
		dst[a++] = '\\';
		b = strlen(name);
		if (b > lim - a)
			b = lim - a;
		memcpy(dst + a, name, b);
		a += b;
	}
	dst[a] = 0;
}

int ui_fs_list(int idx, ui_file_t *out)
{
	char pat[MAX_PATH];
	WIN32_FIND_DATAA fd;
	HANDLE h;
	int seen = 0;

	if (out == NULL)
		return -1;
	if (s_fs_dir[0] == 0)
		fs_init();
	wsprintfA(pat, "%s\\*", s_fs_dir);
	h = FindFirstFileA(pat, &fd);
	if (h == INVALID_HANDLE_VALUE)
		return 1;
	do {
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			continue;
		if (seen == idx) {
			size_t k = strlen(fd.cFileName);
			if (k >= sizeof out->name)
				k = sizeof out->name - 1;
			memcpy(out->name, fd.cFileName, k);
			out->name[k] = 0;
			out->size = (long) fd.nFileSizeLow;
			FindClose(h);
			return 0;
		}
		seen++;
	} while (FindNextFileA(h, &fd));
	FindClose(h);
	return 1;
}

int ui_fs_read(const char *name, char *buf, int cap)
{
	char path[MAX_PATH];
	FILE *f;
	int n;

	if (cap <= 0)
		return 0;
	fs_path(path, MAX_PATH, name);
	f = fopen(path, "rb");
	if (f == NULL)
		return -1;
	n = (int) fread(buf, 1, (size_t) cap, f);
	fclose(f);
	return n;
}

int ui_fs_write(const char *name, const char *data, int len)
{
	char path[MAX_PATH];
	FILE *f;

	fs_path(path, MAX_PATH, name);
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
	char src[MAX_PATH];
	char dst[MAX_PATH];
	int i;

	if (s_fs_dir[0] == 0)
		fs_init();
	CreateDirectoryA(s_fs_trash, NULL);
	fs_path(src, MAX_PATH, name);
	for (i = 1; i < 1000; i++) {
		wsprintfA(dst, "%s\\%s.%d", s_fs_trash, name, i);
		if (GetFileAttributesA(dst) == INVALID_FILE_ATTRIBUTES)
			break;
	}
	if (!MoveFileA(src, dst))
		return -1;
	return 0;
}

long ui_fs_free(void)
{
	ULARGE_INTEGER avail;

	if (s_fs_dir[0] == 0)
		fs_init();
	if (!GetDiskFreeSpaceExA(s_fs_dir, &avail, NULL, NULL))
		return -1;
	if (avail.QuadPart > 2000000000ULL)
		return 2000000000L;
	return (long) avail.QuadPart;
}

// ------------------------------------------------------------------ engine ---
// Same pool as the device so the simulator tells the truth about memory.
#define ENG_STACK_ENTRIES 8192
#define ENG_BLOCK_SIZE    8192
#define ENG_MAX_BLOCKS    48
#define ENG_GC_THRESHOLD  0 // 0 = cas_runtime_init picks 10% of the pool

static char s_out[2048];
static size_t s_out_len;
static int s_out_status;
static jmp_buf s_abort_jmp;

static CRITICAL_SECTION s_lock; // protects the result slot below
static char s_slot_text[512];
static cr_scene s_slot_sc;
static cr_op s_slot_ops[UI_ENTRY_OPS];
static int s_slot_is_scene;
static uint32_t s_slot_ms;
static int s_slot_status;
static volatile LONG s_slot_ready;

// Typeset layout of the result, built by the worker right after the engine runs.
static cr_scene s_render_sc;
static cr_op s_render_ops[UI_ENTRY_OPS];
static int s_render_nops;

static char s_pending[UI_INPUT_MAX];
static HANDLE s_thread;
static int s_headless;
static volatile LONG s_engine_alive;

static void out_sink(const char *text, size_t len, int color, void *ctx)
{
	(void) ctx;
	if (s_out_len + len + 1 >= sizeof s_out)
		len = sizeof s_out - s_out_len - 2;
	memcpy(s_out + s_out_len, text, len);
	s_out_len += len;
	s_out[s_out_len] = 0;
	if (color == 2)
		s_out_status = UI_ERROR;
}

static void abort_hook(const char *msg)
{
	(void) msg;
	longjmp(s_abort_jmp, 1);
}

uint32_t ui_tick_now(void)
{
	return (uint32_t) (GetTickCount64() & 0x7FFFFFFF);
}

static void engine_run(char *expr, uint32_t *ms, int *status)
{
	uint32_t t0 = ui_tick_now();

	s_out_len = 0;
	s_out[0] = 0;
	s_out_status = UI_OK;
	cas_port_interrupt_clear();
	cas_abort_hook = abort_hook;
	if (setjmp(s_abort_jmp) == 0) {
		cas_run(expr);
	} else {
		s_out_status = UI_ERROR;
	}
	if (cas_port_interrupt_pending()) {
		s_out_status = UI_CANCELLED;
		cas_port_interrupt_clear();
	}
	cas_abort_hook = NULL;

	// Typeset the live result while it is still on the engine's heap.
	s_render_nops = 0;
	if (s_out_status == UI_OK && cas_last_result() != NULL) {
		if (cas_render(cas_last_result(), LCD_W - 12, &s_render_sc, s_render_ops, UI_ENTRY_OPS))
			s_render_nops = s_render_sc.n;
	}
	*ms = ui_tick_now() - t0;
	*status = s_out_status;
}

static DWORD WINAPI worker_main(LPVOID param)
{
	char expr[UI_INPUT_MAX];
	uint32_t ms;
	int status;

	(void) param;
	InterlockedExchange(&s_engine_alive, 1);
	strncpy(expr, s_pending, sizeof expr - 1);
	expr[sizeof expr - 1] = 0;

	engine_run(expr, &ms, &status);

	EnterCriticalSection(&s_lock);
	strncpy(s_slot_text, s_out, sizeof s_slot_text - 1);
	s_slot_text[sizeof s_slot_text - 1] = 0;
	memcpy(s_slot_ops, s_render_ops, (size_t) s_render_nops * sizeof(cr_op));
	s_slot_sc = s_render_sc;
	s_slot_is_scene = (s_render_nops > 0 && status == UI_OK);
	s_slot_ms = ms;
	s_slot_status = status;
	LeaveCriticalSection(&s_lock);
	InterlockedExchange(&s_slot_ready, 1);
	InterlockedExchange(&s_engine_alive, 0);
	return 0;
}

// ---- hooks used by calc_ui.c ----
void ui_engine_submit(const char *expr)
{
	uint32_t ms;
	int status;

	if (s_headless) {
		// No window and no threads: evaluate inline so the script can continue.
		char buf[UI_INPUT_MAX];
		strncpy(buf, expr, sizeof buf - 1);
		buf[sizeof buf - 1] = 0;
		engine_run(buf, &ms, &status);
		if (s_out[0])
			fputs(s_out, stdout);
		ui_engine_result(s_render_nops ? &s_render_sc : NULL,
		                 s_render_nops ? s_render_ops : NULL, s_render_nops,
		                 s_out, ms, status);
		return;
	}
	strncpy(s_pending, expr, sizeof s_pending - 1);
	s_pending[sizeof s_pending - 1] = 0;
	if (s_thread) {
		CloseHandle(s_thread);
		s_thread = NULL;
	}
	s_thread = CreateThread(NULL, 0, worker_main, NULL, 0, NULL);
}

void ui_engine_cancel(void)
{
	cas_port_interrupt_raise();
}

// Angle mode lives in the engine (cas_port), so sin(30) is evaluated in the mode
// the status bar shows.
int ui_clock_text(char *buf, int cap)
{
	SYSTEMTIME st;

	GetLocalTime(&st); // returns VOID: it cannot fail
	snprintf(buf, cap, "%02u:%02u", (unsigned) st.wHour, (unsigned) st.wMinute);
	return 1;
}

void ui_engine_set_angle(int deg)
{
	cas_angle_mode_set(deg ? CAS_ANGLE_DEG : CAS_ANGLE_RAD);
}

// ------------------------------------------------------------------ keypad ----
typedef struct {
	const char *label;
	const char *insert; // text to type, or NULL for a command
	int cmd;            // KEY_* when insert is NULL
} sim_key_t;

#define KP_COLS 5
#define KP_ROWS 8
#define KEY_W 88
#define KEY_H 70
#define KEY_GAP 4

static const sim_key_t s_keypad[KP_ROWS][KP_COLS] = {
	{ { "CE", NULL, KEY_F1 }, { "DEL", NULL, KEY_BACKSPACE }, { "HIST", NULL, KEY_F4 },
	  { "ANS", NULL, KEY_F3 }, { "AC", NULL, KEY_AC } },
	{ { "sin", "sin(", 0 }, { "cos", "cos(", 0 }, { "tan", "tan(", 0 },
	  { "ln", "log(", 0 }, { "log", "log(", 0 } },
	{ { "sqrt", "sqrt(", 0 }, { "^", "^", 0 }, { "(", "(", 0 }, { ")", ")", 0 },
	  { "pi", "pi", 0 } },
	{ { "VIEW", NULL, KEY_VIEW }, { "asinh", "asinh(", 0 }, { "acosh", "acosh(", 0 },
	  { "atan", "atan(", 0 }, { "MENU", NULL, KEY_APPS } },
	{ { "7", "7", 0 }, { "8", "8", 0 }, { "9", "9", 0 }, { "/", "/", 0 },
	  { "exp", "exp(", 0 } },
	{ { "4", "4", 0 }, { "5", "5", 0 }, { "6", "6", 0 }, { "*", "*", 0 },
	  { "UP", NULL, KEY_UP } },
	{ { "1", "1", 0 }, { "2", "2", 0 }, { "3", "3", 0 }, { "-", "-", 0 },
	  { "DN", NULL, KEY_DOWN } },
	{ { "0", "0", 0 }, { ".", ".", 0 }, { "x", "x", 0 }, { "+", "+", 0 },
	  { "ENT", NULL, KEY_ENTER } },
};

// ------------------------------------------------------------------ drawing ---
static int s_scale = 2;
static int s_win_w, s_win_h;
static int s_kp_x, s_kp_y;

static uint16_t s_lcd[LCD_W * LCD_H];
static uint32_t *s_img;

static void layout(void)
{
	s_kp_x = LCD_W * s_scale + 20;
	s_kp_y = 16;
	s_win_w = s_kp_x + KP_COLS * (KEY_W + KEY_GAP) - KEY_GAP + 20;
	s_win_h = LCD_H * s_scale;
	int kh = s_kp_y + KP_ROWS * (KEY_H + KEY_GAP) - KEY_GAP + 16;
	if (kh > s_win_h)
		s_win_h = kh;
	s_img = (uint32_t *) calloc((size_t) s_win_w * s_win_h, sizeof(uint32_t));
}

static void blit(uint32_t *dst, int w, int x0, int y0, int bw, int bh, uint32_t color)
{
	if (x0 < 0 || y0 < 0)
		return;
	for (int y = 0; y < bh; y++) {
		uint32_t *row = dst + (size_t) (y0 + y) * w + x0;
		for (int x = 0; x < bw; x++)
			row[x] = color;
	}
}

// Same as blit, but blends the colour over whatever is already there with 0..15 of
// coverage, so the keypad labels get the same antialiased edges as the screen.
static void blit_mix(uint32_t *dst, int w, int x0, int y0, int bw, int bh, uint32_t color, int a)
{
	if (x0 < 0 || y0 < 0)
		return;
	for (int y = 0; y < bh; y++) {
		uint32_t *row = dst + (size_t) (y0 + y) * w + x0;
		for (int x = 0; x < bw; x++) {
			uint32_t bg = row[x];
			uint32_t r = (((bg >> 16) & 0xFF) * (15 - a) + ((color >> 16) & 0xFF) * a) / 15;
			uint32_t g = (((bg >> 8) & 0xFF) * (15 - a) + ((color >> 8) & 0xFF) * a) / 15;
			uint32_t b = ((bg & 0xFF) * (15 - a) + (color & 0xFF) * a) / 15;
			row[x] = (r << 16) | (g << 8) | b;
		}
	}
}

static void draw_lcd_scaled(void)
{
	blit(s_img, s_win_w, 0, 0, s_win_w, s_win_h, 0x2A2F3A);
	for (int y = 0; y < LCD_H; y++) {
		for (int x = 0; x < LCD_W; x++) {
			uint16_t c = s_lcd[y * LCD_W + x];
			uint32_t r = ((c >> 11) & 0x1F) * 255 / 31;
			uint32_t g = ((c >> 5) & 0x3F) * 255 / 63;
			uint32_t b = (c & 0x1F) * 255 / 31;
			blit(s_img, s_win_w, x * s_scale, y * s_scale, s_scale, s_scale, (r << 16) | (g << 8) | b);
		}
	}
}

// Key labels use the same bitmap font as the screen, so the whole window is one face.
static void draw_label(const char *label, int x, int y, uint32_t fg, int zoom)
{
	int i, n = (int) strlen(label), pen = 0;

	for (i = 0; i < n; i++) {
		const ui_glyph_t *g = ui_glyph((unsigned char) label[i], 0);
		int r, b;
		if (g == NULL)
			continue;
		for (r = 0; r < g->h; r++) {
			const uint8_t *row = g->rows + r * g->stride;
			for (b = 0; b < g->w; b++) {
				int a = (b & 1) ? (row[b >> 1] & 0x0F) : (row[b >> 1] >> 4);
				if (a)
					blit_mix(s_img, s_win_w, x + (pen + b) * zoom, y + r * zoom,
						zoom, zoom, fg, a);
			}
		}
		pen += g->adv;
	}
}

static void draw_keypad(void)
{
	for (int r = 0; r < KP_ROWS; r++) {
		for (int c = 0; c < KP_COLS; c++) {
			int x = s_kp_x + c * (KEY_W + KEY_GAP);
			int y = s_kp_y + r * (KEY_H + KEY_GAP);
			int enter = (r == 6 && c == 4);
			uint32_t bg = enter ? 0x2563EB : 0xFFFFFF;
			uint32_t fg = enter ? 0xFFFFFF : 0x1E293B;
			uint32_t edge = 0xB9C3D2;

			blit(s_img, s_win_w, x, y, KEY_W, KEY_H, bg);
			blit(s_img, s_win_w, x, y, KEY_W, 1, edge);
			blit(s_img, s_win_w, x, y + KEY_H - 1, KEY_W, 1, edge);
			blit(s_img, s_win_w, x, y, 1, KEY_H, edge);
			blit(s_img, s_win_w, x + KEY_W - 1, y, 1, KEY_H, edge);

			const char *label = s_keypad[r][c].label;
			int tw0 = ui_text_width(label, 0);
			int zoom = (tw0 * 2 <= KEY_W - 10) ? 2 : 1;
			int tw = tw0 * zoom;
			int th = (CR_BODY_ASC + CR_BODY_DESC) * zoom;
			draw_label(label, x + (KEY_W - tw) / 2, y + (KEY_H - th) / 2, fg, zoom);
		}
	}
}

static void render(void)
{
	ui_draw(s_lcd);
	draw_lcd_scaled();
	draw_keypad();
}

// ---------------------------------------------------------------- key input ---
static void do_key(const sim_key_t *k)
{
	if (k == NULL)
		return;
	if (k->insert) {
		for (const char *p = k->insert; *p; p++)
			ui_key((unsigned char) *p);
	} else {
		ui_key(k->cmd);
	}
}

static const sim_key_t *hit_key(int x, int y)
{
	for (int r = 0; r < KP_ROWS; r++) {
		for (int c = 0; c < KP_COLS; c++) {
			int kx = s_kp_x + c * (KEY_W + KEY_GAP);
			int ky = s_kp_y + r * (KEY_H + KEY_GAP);
			if (x >= kx && x < kx + KEY_W && y >= ky && y < ky + KEY_H)
				return &s_keypad[r][c];
		}
	}
	return NULL;
}

// ------------------------------------------------------------------- window ---
static HWND s_hwnd;

static void paint(HDC dc)
{
	BITMAPINFO bi;
	memset(&bi, 0, sizeof bi);
	bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bi.bmiHeader.biWidth = s_win_w;
	bi.bmiHeader.biHeight = -s_win_h; // top-down rows, matching s_img
	bi.bmiHeader.biPlanes = 1;
	bi.bmiHeader.biBitCount = 32;
	bi.bmiHeader.biCompression = BI_RGB;
	SetDIBitsToDevice(dc, 0, 0, (DWORD) s_win_w, (DWORD) s_win_h, 0, 0, 0,
		(UINT) s_win_h, s_img, &bi, DIB_RGB_COLORS);
}

static void pump_result(void)
{
	static cr_op ops[UI_ENTRY_OPS];
	char text[512];
	cr_scene sc;
	uint32_t ms;
	int status, is_scene, nops;

	if (!InterlockedExchange(&s_slot_ready, 0))
		return;
	EnterCriticalSection(&s_lock);
	strcpy(text, s_slot_text);
	sc = s_slot_sc;
	ms = s_slot_ms;
	status = s_slot_status;
	is_scene = s_slot_is_scene;
	nops = is_scene ? s_slot_sc.n : 0;
	memcpy(ops, s_slot_ops, (size_t) nops * sizeof(cr_op));
	LeaveCriticalSection(&s_lock);
	sc.ops = ops;
	ui_engine_result(is_scene ? &sc : NULL, is_scene ? ops : NULL, nops, text, ms, status);
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg) {
	case WM_CREATE:
		SetTimer(hwnd, 1, 30, NULL);
		return 0;
	case WM_TIMER:
		pump_result();
		ui_tick(ui_tick_now());
		InvalidateRect(hwnd, NULL, FALSE);
		return 0;
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(hwnd, &ps);
		render();
		paint(dc);
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_ERASEBKGND:
		return 1;
	case WM_LBUTTONDOWN: {
		int x = (short) LOWORD(lp), y = (short) HIWORD(lp);
		const sim_key_t *k = hit_key(x, y);
		if (k) {
			do_key(k);
			InvalidateRect(hwnd, NULL, FALSE);
		}
		return 0;
	}
	case WM_KEYDOWN:
		switch (wp) {
		case VK_RETURN: ui_key(KEY_ENTER); break;
		case VK_BACK: ui_key(KEY_BACKSPACE); break;
		case VK_DELETE: ui_key(KEY_DELETE); break;
		case VK_LEFT: ui_key(KEY_LEFT); break;
		case VK_RIGHT: ui_key(KEY_RIGHT); break;
		case VK_UP: ui_key(KEY_UP); break;
		case VK_DOWN: ui_key(KEY_DOWN); break;
		case VK_HOME: ui_key(KEY_HOME); break;
		case VK_END: ui_key(KEY_END); break;
		case VK_ESCAPE: ui_key(KEY_ESCAPE); break;
		case VK_F1: ui_key(KEY_F1); break;
		case VK_F2: ui_key(KEY_F2); break;
		case VK_F3: ui_key(KEY_F3); break;
		case VK_F4: ui_key(KEY_F4); break;
		case VK_F5: ui_key(KEY_F5); break;
		case VK_F6: ui_key(KEY_VIEW); break;
		case VK_F7: ui_key(KEY_APPS); break;
		case 'V': ui_key(KEY_VIEW); break;
		default: return 0;
		}
		InvalidateRect(hwnd, NULL, FALSE);
		return 0;
	case WM_CHAR:
		// Control keys are handled in WM_KEYDOWN to avoid double dispatch.
		if (wp >= 32 && wp < 127) {
			ui_key((int) wp);
			InvalidateRect(hwnd, NULL, FALSE);
		}
		return 0;
	case WM_DESTROY:
		KillTimer(hwnd, 1);
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProc(hwnd, msg, wp, lp);
}

static int run_window(HINSTANCE inst)
{
	WNDCLASSA wc;
	RECT rc;
	DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

	memset(&wc, 0, sizeof wc);
	wc.lpfnWndProc = wndproc;
	wc.hInstance = inst;
	wc.lpszClassName = "calc_sim";
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = NULL;
	if (!RegisterClassA(&wc))
		return 1;

	rc.left = 0; rc.top = 0; rc.right = s_win_w; rc.bottom = s_win_h;
	AdjustWindowRect(&rc, style, FALSE);
	s_hwnd = CreateWindowA("calc_sim", "CAS calculator - 240x320 simulator", style,
		CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
		NULL, NULL, inst, NULL);
	if (s_hwnd == NULL)
		return 1;
	ShowWindow(s_hwnd, SW_SHOW);

	for (;;) {
		MSG msg;
		while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
			if (msg.message == WM_QUIT)
				return 0;
			TranslateMessage(&msg);
			DispatchMessage(&msg);
		}
		// While a long job runs there are no messages: keep the spinner alive.
		if (InterlockedCompareExchange(&s_slot_ready, 0, 0) || ui_busy()) {
			Sleep(10);
			InvalidateRect(s_hwnd, NULL, FALSE);
		} else {
			MsgWaitForMultipleObjects(0, NULL, FALSE, 20, QS_ALLINPUT);
		}
	}
}

// ---------------------------------------------------------------- headless ----
static void dump_ppm(const char *path)
{
	FILE *f = fopen(path, "wb");
	if (f == NULL) {
		fprintf(stderr, "cannot write %s\n", path);
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", s_win_w, s_win_h);
	for (int i = 0; i < s_win_w * s_win_h; i++) {
		uint32_t px = s_img[i];
		unsigned char rgb[3] = { (unsigned char) (px >> 16), (unsigned char) (px >> 8),
			(unsigned char) px };
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

// Runs a key script: printable text, "\n" for ENTER, and {NAME} tokens.
static void run_keys(const char *s)
{
	while (*s) {
		if (*s == '\\' && s[1] == 'n') {
			ui_key(KEY_ENTER);
			s += 2;
			continue;
		}
		if (*s == '{') {
			const char *end = strchr(s, '}');
			if (end == NULL)
				break;
			size_t n = (size_t) (end - s - 1);
			char name[24];
			if (n < sizeof name) {
				memcpy(name, s + 1, n);
				name[n] = 0;
				if (strcmp(name, "ENTER") == 0) ui_key(KEY_ENTER);
				else if (strcmp(name, "ESC") == 0) ui_key(KEY_ESCAPE);
				else if (strcmp(name, "UP") == 0) ui_key(KEY_UP);
				else if (strcmp(name, "DOWN") == 0) ui_key(KEY_DOWN);
				else if (strcmp(name, "LEFT") == 0) ui_key(KEY_LEFT);
				else if (strcmp(name, "RIGHT") == 0) ui_key(KEY_RIGHT);
				else if (strcmp(name, "DEL") == 0) ui_key(KEY_BACKSPACE);
				else if (strcmp(name, "BS") == 0) ui_key(KEY_BACKSPACE);
				else if (strcmp(name, "AC") == 0) ui_key(KEY_AC);
				else if (strcmp(name, "F1") == 0) ui_key(KEY_F1);
				else if (strcmp(name, "F2") == 0) ui_key(KEY_F2);
				else if (strcmp(name, "F3") == 0) ui_key(KEY_F3);
				else if (strcmp(name, "F4") == 0) ui_key(KEY_F4);
				else if (strcmp(name, "F5") == 0) ui_key(KEY_F5);
				else if (strcmp(name, "F6") == 0) ui_key(KEY_VIEW);
				else if (strcmp(name, "VIEW") == 0) ui_key(KEY_VIEW);
				else if (strcmp(name, "MENU") == 0) ui_key(KEY_APPS);
				else if (strcmp(name, "APPS") == 0) ui_key(KEY_APPS);
				else if (strcmp(name, "HOME") == 0) ui_key(KEY_HOME);
				else if (strcmp(name, "END") == 0) ui_key(KEY_END);
			}
			s = end + 1;
			continue;
		}
		ui_key((unsigned char) *s);
		s++;
	}
}

int main(int argc, char **argv)
{
	const char *shot = NULL;
	const char *keys = NULL;
	HINSTANCE inst = GetModuleHandle(NULL);

	setvbuf(stdout, NULL, _IONBF, 0);
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc)
			shot = argv[++i];
		else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc)
			keys = argv[++i];
		else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc)
			s_scale = atoi(argv[++i]);
		else {
			fprintf(stderr, "usage: %s [--scale N] [--shot out.ppm --keys \"...\"]\n", argv[0]);
			return 2;
		}
	}
	if (s_scale < 1)
		s_scale = 1;

	InitializeCriticalSection(&s_lock);
	if (cas_runtime_init(ENG_STACK_ENTRIES, ENG_BLOCK_SIZE, ENG_MAX_BLOCKS, ENG_GC_THRESHOLD) != 0) {
		fprintf(stderr, "cas_runtime_init failed\n");
		return 1;
	}
	cas_out_set_sink(out_sink, NULL);
	ui_init();
	layout();

	if (shot == NULL)
		return run_window(inst);

	s_headless = 1;
	if (keys)
		run_keys(keys);
	// Let queued work finish: a plot samples 150 points, so the frame has to be
	// taken after the engine goes quiet, not right after the last keystroke.
	for (int spins = 0; spins < 5000; spins++) {
		pump_result();
		ui_tick(ui_tick_now());
		if (!ui_busy() && !InterlockedCompareExchange(&s_slot_ready, 0, 0))
			break;
		Sleep(2);
	}
	render();
	dump_ppm(shot);
	return 0;
}
