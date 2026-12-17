// console.c - serial REPL. This is the only interface until the keypad and screen
// land, and stays as a debugging channel afterwards.
//
// Input comes from two places and both are polled by one task:
//   UART0            - GPIO43/44, the USB-UART bridge port on the devkit (115200)
//   USB Serial/JTAG  - the native USB port, driven by usb_serial_jtag_driver_install()
//                      so the receiver is drained by its RX interrupt
// Output goes to both: printf() writes to the primary console (UART0) and the
// secondary console (USB Serial/JTAG) copies every character.
//
// Commands: ":help" lists them. Anything else is CAS input; a statement that is not
// closed (unbalanced ( or [, or a trailing operator) continues on the next line with
// a ".. " prompt, matching how the upstream test files wrap statements.
#include "console.h"

#include "ui_esp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cas_core_info.h"
#include "ce_port.h"
#include "khicas.h"
#include "ui_apps.h"
#include "cas_port.h"
#include "cas_service.h"
#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/usb_serial_jtag_ll.h"

static const char *TAG = "console";

#define CONSOLE_LINE_MAX 4096

static char s_line[CONSOLE_LINE_MAX];
static int s_len;

// Set once :khicas has taken the panel; from then on every serial byte is a
// KhiCAS key press and the REPL line editor stays out of the way.
static bool s_khicas_owns_keys;
static bool s_usj_ready;

// stdout on the native USB port is the ROM console writer: it only pushes the TX
// FIFO to the host when a newline goes by, so a prompt without a trailing newline
// would sit in the FIFO until the next line. Flush explicitly.
static void flush_out(void)
{
	fflush(stdout);
	usb_serial_jtag_ll_txfifo_flush();
}

// The ASCII record separator (0x1E) marks the start of a prompt. A host-side driver
// can then wait for one exact token instead of guessing from the rendered text,
// which may itself end in '>'.
#define PROMPT_MARKER "\x1e"

static void prompt(void)
{
	printf("\n" PROMPT_MARKER "> ");
	flush_out();
}

static void print_mem(void)
{
	int committed = cas_pool_atoms();
	int capacity = cas_maxblocks * cas_blocksize;
	unsigned stack_free = cas_service_stack_free();

	printf("\n  atom size      : %d bytes\n", cas_atom_bytes());
	printf("  pool committed : %d atoms (%.2f MB)\n", committed, cas_pool_bytes() / 1048576.0);
	printf("  pool capacity  : %d atoms (%.2f MB), %d blocks of %d\n",
		capacity, cas_maxblocks * (double) cas_blocksize * cas_atom_bytes() / 1048576.0,
		cas_maxblocks, cas_blocksize);
	printf("  live atoms     : %d (peak %d)\n", cas_live_atoms, cas_live_atoms_peak);
	printf("  cas heap       : %u KB used, peak %u KB\n",
		(unsigned) (cas_mem_used() / 1024), (unsigned) (cas_mem_peak() / 1024));
	printf("  gc threshold   : %d atoms\n", cas_gc_threshold);
	printf("  worker stack   : %u B free of %d B\n", stack_free, CAS_WORKER_STACK_BYTES);
	printf("  job timeout    : %u ms (0 = none)\n", (unsigned) cas_service_default_timeout());
	printf("  psram free     : %u KB\n",
		(unsigned) (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
	printf("  internal free  : %u KB\n",
		(unsigned) (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
	printf("  smallest block : %u KB\n",
		(unsigned) (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
}

static void print_help(void)
{
	printf("\n  :mem           pool, heap and stack statistics");
	printf("\n  :cancel        abort the running evaluation (or Ctrl-C)");
	printf("\n  :gc [N]        show or set the collection threshold in atoms");
	printf("\n  :timeout [ms]  show or set the per-expression deadline (0 = none)");
	printf("\n  :reboot        restart the chip (fresh pool, fresh symbol table)");
	printf("\n  :deg / :rad    switch the trig angle mode (degrees / radians)");
	printf("\n  :ls            list the flash disk");
	printf("\n  :cat NAME      print a file");
	printf("\n  :write N TEXT  create or overwrite a file");
	printf("\n  :run NAME      run a script (.txt) line by line");
	printf("\n  :app NAME      jump to a screen: cas|home|plot|files|script");
	printf("\n  :khicas        hand the screen to KhiCAS (giac kernel + its own UI)");
	printf("\n  :keys          hand the serial line back to KhiCAS after Ctrl-]");
	printf("\n  :rm NAME       move a file to /.trash");
	printf("\n  :df            free space on the flash disk");
	printf("\n  :uptime        milliseconds since boot");
	printf("\n  :fb            dump the screen as base64 PPM (tools/fb_grab.py)");
	printf("\n  :help          this list");
	printf("\n");
	printf("\n  anything else is evaluated as CAS input; an unclosed line continues with '.. '");
	printf("\n  Ctrl-C         cancels the running job, or clears a half-typed line");
}

static void on_result(const cas_result_t *r, void *ctx)
{
	(void) ctx;
	if (r->text && r->len)
		printf("%s", r->text);
	printf("\n[%s, %u ms, %d atoms]\n",
		r->status == CAS_OK ? "ok" : r->status == CAS_ERROR ? "error" :
		r->status == CAS_CANCELLED ? "cancelled" : "timeout",
		(unsigned) r->elapsed_ms, r->live_atoms);
	prompt();
}

// ":fb" streams the screen over the serial line so the UI can be checked without a
// camera: a PPM header between markers, then base64 lines of RGB888. 16 pixels per
// chunk keeps every base64 line at 64 characters.
static void fb_dump(void)
{
	static const char *B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	const uint16_t *fb = ui_esp_framebuffer();
	unsigned char in[48];
	char out[68];
	int x, y, i, nlines = 0;

	// Once KhiCAS owns the panel it draws into its own palette buffer, so that is
	// the surface to photograph. Expand it into a scratch row at a time.
	if (ce_screen_owned()) {
		static uint16_t ce_row[CE_LCD_W];
		uint16_t *line = ce_row;

		printf("\n#FB %d %d\n", CE_LCD_W, CE_LCD_H);
		for (y = 0; y < CE_LCD_H; y++) {
			ce_screen_snapshot_row(line, y);
			for (x = 0; x < CE_LCD_W; x += 16) {
				int k = 0;

				for (i = 0; i < 16; i++) {
					uint16_t c = line[x + i];
					in[k++] = (unsigned char) (((c >> 11) & 31) << 3);
					in[k++] = (unsigned char) (((c >> 5) & 63) << 2);
					in[k++] = (unsigned char) ((c & 31) << 3);
				}
				for (i = 0; i < 48; i += 3) {
					int o = i / 3 * 4;
					out[o + 0] = B64[in[i] >> 2];
					out[o + 1] = B64[((in[i] & 3) << 4) | (in[i + 1] >> 4)];
					out[o + 2] = B64[((in[i + 1] & 15) << 2) | (in[i + 2] >> 6)];
					out[o + 3] = B64[in[i + 2] & 63];
				}
				fwrite(out, 1, 64, stdout);
				putchar('\n');
			}
			if ((y & 15) == 15) {
				fflush(stdout);
				vTaskDelay(pdMS_TO_TICKS(1));
			}
		}
		printf("#FBEND\n");
		flush_out();
		return;
	}

	if (fb == NULL) {
		printf("\n  no screen");
		return;
	}
	printf("\n#FB %d %d\n", LCD_W, LCD_H);
	for (y = 0; y < LCD_H; y++) {
		for (x = 0; x < LCD_W; x += 16) {
			int k = 0;

			for (i = 0; i < 16; i++) {
				uint16_t c = fb[y * LCD_W + x + i];
				in[k++] = (unsigned char) (((c >> 11) & 31) << 3);
				in[k++] = (unsigned char) (((c >> 5) & 63) << 2);
				in[k++] = (unsigned char) ((c & 31) << 3);
			}
			for (i = 0; i < 48; i += 3) {
				int o = i / 3 * 4;
				out[o + 0] = B64[in[i] >> 2];
				out[o + 1] = B64[((in[i] & 3) << 4) | (in[i + 1] >> 4)];
				out[o + 2] = B64[((in[i + 1] & 15) << 2) | (in[i + 2] >> 6)];
				out[o + 3] = B64[in[i + 2] & 63];
			}
			out[64] = 0;
			printf("%s\n", out);
			if ((++nlines & 15) == 0)
				vTaskDelay(1); // the USB console drops bytes when pushed faster than the wire
		}
	}
	printf("#FB END\n");
}

static void handle_line(void)
{
	if (s_len == 0) {
		prompt();
		return;
	}
	s_line[s_len] = 0;

	if (s_line[0] == ':') {
		if (strcmp(s_line, ":mem") == 0)
			print_mem();
		else if (strcmp(s_line, ":cancel") == 0)
			printf("\n  %s\n", cas_service_cancel() ? "cancelled" : "nothing running");
		else if (strcmp(s_line, ":help") == 0)
			print_help();
		else if (strcmp(s_line, ":deg") == 0 || strcmp(s_line, ":rad") == 0) {
			// Global trig argument mode: DEG converts sin/cos/tan arguments to
			// radians symbolically and scales asin/acos/atan by 180/pi.
			cas_angle_mode_set(s_line[1] == 'd' ? CAS_ANGLE_DEG : CAS_ANGLE_RAD);
			printf("\n  angle mode     : %s\n",
				cas_angle_mode_get() == CAS_ANGLE_DEG ? "DEG" : "RAD");
		}
		else if (strncmp(s_line, ":timeout", 8) == 0 && (s_line[8] == 0 || s_line[8] == ' ')) {
			// A deadline in ms for every expression submitted from here on; 0 = none.
			if (s_line[8] == ' ')
				cas_service_set_default_timeout((uint32_t) atoi(s_line + 9));
			printf("\n  timeout        : %u ms\n", (unsigned) cas_service_default_timeout());
		}
		else if (strcmp(s_line, ":ls") == 0) {
			ui_file_t f;
			int i = 0, n = 0;

			printf("\n  %-20s %8s", "name", "bytes");
			while (ui_fs_list(i++, &f) == 0) {
				printf("\n  %-20s %8ld", f.name, f.size);
				n++;
			}
			printf("\n  %d file(s), %ld KB free", n, (long) (ui_fs_free() / 1024));
		}
		else if (strncmp(s_line, ":cat ", 5) == 0) {
			static char buf[2048];
			int n = ui_fs_read(s_line + 5, buf, (int) sizeof buf - 1);

			if (n < 0)
				printf("\n  cannot read %s", s_line + 5);
			else {
				buf[n] = 0;
				printf("\n%s", buf);
				if (n == (int) sizeof buf - 1)
					printf("\n  [truncated]");
			}
		}
		else if (strncmp(s_line, ":write ", 7) == 0) {
			char *text = strchr(s_line + 7, ' ');

			if (text == NULL)
				printf("\n  usage: :write NAME TEXT");
			else {
				*text++ = 0;
				printf("\n  %s: %s", s_line + 7,
				       ui_fs_write(s_line + 7, text, (int) strlen(text)) == 0 ? "written" : "cannot write");
			}
		}
		else if (strncmp(s_line, ":run ", 5) == 0) {
			ui_apps_switch(APP_CAS);
			ui_apps_script_start(s_line + 5);
			printf("\n  running %s (ESC on the screen stops it)", s_line + 5);
		}
		else if (strncmp(s_line, ":app ", 5) == 0) {
			// Jump straight to one screen. A REPL line is the only thing the host can send
			// verbatim, so the serial helper's app buttons come through here.
			const char *a = s_line + 5;
			int ok = 1;

			if (strcmp(a, "script") == 0) {
				ui_files_set_mode(1);
				ui_apps_switch(APP_FILES);
			} else if (strcmp(a, "cas") == 0)
				ui_apps_switch(APP_CAS);
			else if (strcmp(a, "home") == 0)
				ui_apps_switch(APP_HOME);
			else if (strcmp(a, "plot") == 0)
				ui_apps_switch(APP_PLOT);
			else if (strcmp(a, "files") == 0) {
				ui_files_set_mode(0);
				ui_apps_switch(APP_FILES);
			} else
				ok = 0;
			if (ok)
				printf("\n  screen: %s", a);
			else
				printf("\n  usage: :app cas|home|plot|files|script");
		}
		else if (strncmp(s_line, ":rm ", 4) == 0) {
			printf("\n  %s: %s", s_line + 4,
			       ui_fs_remove(s_line + 4) == 0 ? "moved to /.trash" : "cannot remove");
		}
		else if (strcmp(s_line, ":khicas") == 0) {
			// Hand the panel to the CE port and start the shell on core 1. From here
			// the serial line is KhiCAS's keypad, exactly as it is the UI's today.
			printf("\n  starting KhiCAS (giac kernel); the screen is now its keypad\n");
			flush_out();
			ce_screen_attach_panel(ui_esp_panel());
			if (ce_screen_init() != ESP_OK)
				printf("\n  screen init failed\n");
			ce_input_init();
			ce_fs_init();
			ui_esp_release_screen();
			s_khicas_owns_keys = true;
			khicas_start();
		}
		else if (strcmp(s_line, ":keys") == 0) {
			// Hand the serial line back to KhiCAS after Ctrl-] took it away.
			if (!ce_screen_owned())
				printf("\n  KhiCAS is not running; start it with :khicas");
			else {
				s_khicas_owns_keys = true;
				printf("\n  [keys -> KhiCAS]");
			}
		}
		else if (strcmp(s_line, ":fb") == 0)
			fb_dump();
		else if (strcmp(s_line, ":uptime") == 0)
			printf("\n  up %lu ms", (unsigned long) (esp_timer_get_time() / 1000));
		else if (strcmp(s_line, ":df") == 0)
			printf("\n  free: %ld KB", (long) (ui_fs_free() / 1024));
		else if (strcmp(s_line, ":reboot") == 0) {
			printf("\n  rebooting\n");
			flush_out();
			esp_restart();
		}
		else if (strncmp(s_line, ":gc", 3) == 0 && (s_line[3] == 0 || s_line[3] == ' ')) {
			// Threshold in atoms since the last collection; ":gc" reports, ":gc N" sets.
			if (s_line[3] == ' ' && atoi(s_line + 4) > 0)
				cas_gc_threshold = atoi(s_line + 4);
			printf("\n  gc threshold   : %d atoms\n", cas_gc_threshold);
		}
		else
			printf("\n  unknown command");
		s_len = 0;
		prompt();
		return;
	}

	if (strncmp(s_line, ":test", 5) == 0) {
		int secs = (s_line[5] == ' ') ? atoi(s_line + 6) : 3;
		printf("\n  colour bars for %d s (:test 0 holds, :ui gives the screen back)", secs);
		ui_esp_test_pattern(secs > 0 ? secs * 1000 : 0);
		s_len = 0;
		prompt();
		return;
	}

	if (strcmp(s_line, ":ui") == 0) {
		ui_esp_clear_pattern();
		printf("\n  screen back to the UI");
		s_len = 0;
		prompt();
		return;
	}

	if (cas_service_busy()) {
		printf("\n  busy - type :cancel first");
		s_len = 0;
		prompt();
		return;
	}

	uint32_t id = cas_service_submit(s_line, 0);
	s_len = 0;
	if (id == 0) {
		printf("\n  rejected");
		prompt();
	}
	// Otherwise the result arrives through the callback on the worker task and the
	// prompt follows it, so two results never interleave.
}

// A statement is only complete when every ( and [ is closed and the line does not
// end in an operator. Upstream test files (and long user expressions) wrap
// statements across lines, so the console keeps accumulating until it closes.
static bool needs_more(const char *s, int len)
{
	int depth = 0;
	bool in_string = false;

	for (int i = 0; i < len; i++) {
		char c = s[i];
		if (c == '"') {
			in_string = !in_string;
			continue;
		}
		if (in_string)
			continue;
		if (c == '(' || c == '[')
			depth++;
		else if (c == ')' || c == ']')
			depth--;
	}
	if (depth > 0)
		return true;

	int i = len;
	while (i > 0 && s[i - 1] == ' ')
		i--;
	if (i == 0)
		return false;
	switch (s[i - 1]) {
	case '=': case '+': case '-': case '*': case '/': case '^':
	case ',': case '(': case '[': case '<': case '>': case '!':
		return true;
	default:
		return false;
	}
}

// One character from either input channel: echo it and run the line editor.
static void feed(int ch)
{
	if (s_khicas_owns_keys) {
		// Ctrl-] hands the serial line back to this REPL without stopping the
		// shell: KhiCAS keeps the panel, so :fb can still photograph it.
		if (ch == 0x1D) {
			s_khicas_owns_keys = false;
			printf("\n  [keys -> REPL, KhiCAS still drawing]\n");
			flush_out();
			prompt();
			return;
		}
		ce_input_feed_ascii(ch);
		return;
	}

	// While the screen owns the keys, every byte is a key press: the serial line is
	// the keypad until the real buttons exist. Ctrl-] toggles back to this REPL.
	if (ui_esp_serial_key(ch)) {
		flush_out();
		return;
	}

	if (ch == '\r' || ch == '\n') {
		putchar('\n');
		if (s_len > 0 && needs_more(s_line, s_len)) {
			if (s_len < CONSOLE_LINE_MAX - 1)
				s_line[s_len++] = ' '; // the statement continues on the next line
			printf(PROMPT_MARKER ".. ");
			flush_out();
			return;
		}
		handle_line();
	} else if (ch == 3) { // Ctrl-C
		if (cas_service_cancel()) {
			printf("\n  cancelling...");
		} else if (s_len > 0) {
			s_len = 0; // nothing running: drop the half-typed line
			printf("\n  line cleared");
			prompt();
			return;
		}
	} else if (ch == 8 || ch == 127) { // backspace
		if (s_len > 0) {
			s_len--;
			printf("\b \b");
		}
	} else if (ch >= 32 && s_len < CONSOLE_LINE_MAX - 1) {
		s_line[s_len++] = (char) ch;
		putchar(ch);
	}
	flush_out();
}

static void console_task(void *arg)
{
	(void) arg;
	uint8_t buf[64];

	cas_service_set_callback(on_result, NULL);

	printf("\n\nEigenmath on ESP32-S3 - %d atoms of pool capacity\n",
		cas_maxblocks * cas_blocksize);
	printf("angle mode %s (switch with :deg / :rad)\n",
		cas_angle_mode_get() == CAS_ANGLE_DEG ? "DEG" : "RAD");
	printf("type an expression, :help for commands, :cancel to abort\n");
	prompt();

	for (;;) {
		// UART0: a 10 ms timeout keeps the loop turning when only USB is active.
		int n = uart_read_bytes(UART_NUM_0, buf, sizeof buf, pdMS_TO_TICKS(10));
		for (int i = 0; i < n; i++)
			feed(buf[i]);

		if (s_usj_ready) {
			int m = usb_serial_jtag_read_bytes(buf, sizeof buf, 0);
			for (int i = 0; i < m; i++)
				feed(buf[i]);
		}
	}
}

void console_start(void)
{
	// The REPL owns UART0; install the driver with a receive buffer so that a whole
	// pasted expression arrives even while the CAS is busy on the other core.
	const uart_config_t cfg = {
		.baud_rate = 115200,
		.data_bits = UART_DATA_8_BITS,
		.parity = UART_PARITY_DISABLE,
		.stop_bits = UART_STOP_BITS_1,
		.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
		.source_clk = UART_SCLK_DEFAULT,
	};
	ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 1024, 0, 0, NULL, 0));
	ESP_ERROR_CHECK(uart_param_config(UART_NUM_0, &cfg));

	// The native USB port. The secondary console writes through the ROM, so nothing
	// drains the receiver: install the USB-Serial-JTAG driver for interrupt-driven
	// reads. The driver is only asked for input here; output still goes through the
	// ROM console writer on the same port.
	usb_serial_jtag_driver_config_t usj_cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
	usj_cfg.rx_buffer_size = 1024;
	usj_cfg.tx_buffer_size = 256;
	esp_err_t usj_err = usb_serial_jtag_driver_install(&usj_cfg);
	s_usj_ready = (usj_err == ESP_OK);
	if (!s_usj_ready)
		ESP_LOGW(TAG, "usb serial/jtag driver: %s, UART0 only", esp_err_to_name(usj_err));
	else
		ESP_LOGI(TAG, "input on UART0 and native USB");

	xTaskCreatePinnedToCore(console_task, "console", 6144, NULL, 3, NULL, 0);
	ESP_LOGI(TAG, "REPL on UART0");
}
