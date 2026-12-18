/* ce_input.c - the keyboard on an ESP32-S3.
 *
 * KhiCAS reads keys in two layers:
 *
 *   os_GetCSC()  non-blocking, returns a CE scan code (sk_*)
 *   getkey()     blocking, translates that scan code into a KEY_* code
 *
 * The translation table lives in the shell (k_csdk.c) and covers a full
 * calculator keypad. A serial terminal cannot express a scan code, but it can
 * express a KEY_* code directly: ce_input_key() hands getkey() the next one and
 * the shell returns it without consulting the table (patches/_p15.py).
 *
 * So there are two queues: scan codes for the physical matrix that will land
 * later, and ready-made key codes for the serial line. A serial byte feeds only
 * the KEY_* queue - feeding both made getkey() see every character twice.
 */
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"

#include "ce_port.h"

#include "k_defs.h"
#include "ti/getcsc.h"
#include "ti/getkey.h"

static const char *TAG = "ce_input";

static QueueHandle_t s_keys;   /* scan codes, for os_GetCSC() */
static QueueHandle_t s_ckey;   /* KEY_* codes, for getkey()  */

/* The CE code reads the keypad matrix directly (k_csdk.c:268, :347). There is no
 * such matrix on this board, so this array stands in for it: it holds the scan
 * code most recently pressed, which is what iskeydown() compares against. */
uint8_t kb_Data[7];

/* ASCII -> KEY_* code. Printable characters are their own code (Console_GetKey
 * accepts 32..126 directly), so only the control keys need a table. */
static int ascii_to_key(int ch)
{
	switch (ch) {
	case '\r':
	case '\n': return KEY_CTRL_EXE;
	case 8:
	case 127:  return KEY_CTRL_DEL;
	case 3:    return KEY_CTRL_EXIT;   /* Ctrl-C: the ESC/EXIT key */
	case 27:   return KEY_CTRL_EXIT;
	case 9:    return KEY_CTRL_RIGHT;  /* Tab steps right, like the arrow key */
	default: break;
	}
	if (ch >= 32 && ch <= 126)
		return ch;
	return 0;
}

void ce_input_init(void)
{
	s_keys = xQueueCreate(16, sizeof(uint16_t));
	s_ckey = xQueueCreate(16, sizeof(int));
}

void ce_input_feed_ascii(int ch)
{
	int key = ascii_to_key(ch);

	/* Only the KEY_* queue is fed: getkey() consumes that one directly, and it
	 * also polls os_GetCSC() in the same loop, so queueing the scan code too
	 * delivered every character twice ("22" for one press of 2). */
	if (key != 0)
		ce_input_push_key(key);
}

void ce_input_push_key(int key)
{
	if (key < 0)
		return;
	ce_screen_wake();
	if (s_ckey != NULL)
		xQueueSend(s_ckey, &key, 0);
}

/* Returns the next key code, or -1 when the queue is empty.  KEY_CTRL_LEFT is
 * 0, so 0 cannot double as the empty sentinel (it was silently dropping the
 * left-arrow key). */
int ce_input_key(void)
{
	int key = -1;

	if (s_ckey != NULL && !xQueueReceive(s_ckey, &key, 0))
		key = -1;
	return key;
}

void ce_input_push(uint16_t code)
{
	if (code != 0)
		ce_screen_wake();
	if (s_keys != NULL && code != 0)
		xQueueSend(s_keys, &code, 0);
	kb_Data[1] = (uint8_t) code;
}

uint16_t ce_input_pop(void)
{
	uint16_t code = 0;

	if (s_keys != NULL)
		xQueueReceive(s_keys, &code, 0);
	return code;
}

/* --- serial key escape sequences -------------------------------------------
 *
 * The serial line is the only keyboard until the physical matrix is wired.
 * Printable ASCII already covers normal input, but KhiCAS' menus (the bottom
 * labels algebra/calculus/plot/chartab/File) are driven by F1..F5 and the 2D
 * editor by the arrow keys, neither of which has an ASCII code. Parse common
 * terminal escape sequences and feed the matching KEY_* code:
 *
 *   ESC [ A/B/C/D   up/down/right/left
 *   ESC O P..S      F1..F4
 *   ESC [ 15~..24~  F5..F12 (standard xterm numbers)
 *   ESC [ 25~,26~,28~ F13..F15 (the TI-84 CE alpha+top-row keys)
 *   ESC [ 0~        EXIT (clear)
 *   ESC [ 2~ / 3~   INS / DEL
 *   ESC [ 5~ / 6~   PAGEUP / PAGEDOWN
 *   ESC [ a..s      custom keys with no standard xterm sequence:
 *                   a 2nd, b alpha, c AC, d MENU, e SETUP, f VARS, g OPTN,
 *                   h CATALOG, i STO->, j UNDO, k QUIT, l MATRIX,
 *                   m LIST, n SYMB(math), o STATS, p PRGM, q SOLVE,
 *                   r APPS, s ANS
 * A lone ESC (no follow-up within 40 ms) is still KEY_CTRL_EXIT.
 */
enum { ESC_NONE = 0, ESC_SEEN, ESC_CSI, ESC_SS3 };

static struct {
	int state;
	int len;
	char buf[16];
	TickType_t last;
} s_esc;

static void emit_key(int key)
{
	ce_input_push_key(key);
}

static void feed_key_byte(int ch)
{
	int key;

	if (s_esc.state == ESC_NONE) {
		if (ch == 0x1b) {
			s_esc.state = ESC_SEEN;
			s_esc.len = 0;
			s_esc.last = xTaskGetTickCount();
			return;
		}
		key = ascii_to_key(ch);
		if (key != 0)
			emit_key(key);
		return;
	}

	s_esc.last = xTaskGetTickCount();

	if (s_esc.state == ESC_SEEN) {
		s_esc.len = 0;
		if (ch == '[') {
			s_esc.state = ESC_CSI;
			return;
		}
		if (ch == 'O') {
			s_esc.state = ESC_SS3;
			return;
		}
		/* Not a sequence: deliver ESC as EXIT, then the byte normally. */
		s_esc.state = ESC_NONE;
		emit_key(KEY_CTRL_EXIT);
		feed_key_byte(ch);
		return;
	}

	if (s_esc.state == ESC_SS3) {
		s_esc.state = ESC_NONE;
		switch (ch) {
		case 'A': emit_key(KEY_CTRL_UP); break;
		case 'B': emit_key(KEY_CTRL_DOWN); break;
		case 'C': emit_key(KEY_CTRL_RIGHT); break;
		case 'D': emit_key(KEY_CTRL_LEFT); break;
		case 'P': emit_key(KEY_CTRL_F1); break;
		case 'Q': emit_key(KEY_CTRL_F2); break;
		case 'R': emit_key(KEY_CTRL_F3); break;
		case 'S': emit_key(KEY_CTRL_F4); break;
		default: break;
		}
		return;
	}

	/* ESC_CSI: parameters in 0x30..0x3f, intermediates 0x20..0x2f, final
	 * 0x40..0x7e. */
	if (ch >= 0x40 && ch <= 0x7e) {
		s_esc.buf[s_esc.len] = '\0';
		s_esc.state = ESC_NONE;
		if (ch == '~') {
			int n = 0;
			for (int i = 0; i < s_esc.len; ++i) {
				if (s_esc.buf[i] >= '0' && s_esc.buf[i] <= '9')
					n = n * 10 + (s_esc.buf[i] - '0');
				else
					break;
			}
			switch (n) {
			case 0: emit_key(KEY_CTRL_EXIT); break;
			case 2: emit_key(KEY_CTRL_INS); break;
			case 3: emit_key(KEY_CTRL_DEL); break;
			case 5: emit_key(KEY_CTRL_PAGEUP); break;
			case 6: emit_key(KEY_CTRL_PAGEDOWN); break;
			case 15: emit_key(KEY_CTRL_F5); break;
			case 17: emit_key(KEY_CTRL_F6); break;
			case 18: emit_key(KEY_CTRL_F7); break;
			case 19: emit_key(KEY_CTRL_F8); break;
			case 20: emit_key(KEY_CTRL_F9); break;
			case 21: emit_key(KEY_CTRL_F10); break;
			case 23: emit_key(KEY_CTRL_F11); break;
			case 24: emit_key(KEY_CTRL_F12); break;
			case 25: emit_key(KEY_CTRL_F13); break;
			case 26: emit_key(KEY_CTRL_F14); break;
			case 28: emit_key(KEY_CTRL_F15); break;
			default: break;
			}
			return;
		}
		switch (ch) {
		case 'A': emit_key(KEY_CTRL_UP); break;
		case 'B': emit_key(KEY_CTRL_DOWN); break;
		case 'C': emit_key(KEY_CTRL_RIGHT); break;
		case 'D': emit_key(KEY_CTRL_LEFT); break;
		case 'a': emit_key(KEY_CTRL_SHIFT); break;
		case 'b': emit_key(KEY_CTRL_ALPHA); break;
		case 'c': emit_key(KEY_CTRL_AC); break;
		case 'd': emit_key(KEY_CTRL_MENU); break;
		case 'e': emit_key(KEY_CTRL_SETUP); break;
		case 'f': emit_key(KEY_CTRL_VARS); break;
		case 'g': emit_key(KEY_CTRL_OPTN); break;
		case 'h': emit_key(KEY_CTRL_CATALOG); break;
		case 'i': emit_key(KEY_CHAR_STORE); break;
		case 'j': emit_key(KEY_CTRL_UNDO); break;
		case 'k': emit_key(KEY_CTRL_QUIT); break;
		case 'l': emit_key(KEY_CHAR_MAT); break;
		case 'm': emit_key(KEY_CHAR_LIST); break;
		case 'n': emit_key(KEY_CTRL_SYMB); break;
		case 'o': emit_key(KEY_CTRL_STATS); break;
		case 'p': emit_key(KEY_CTRL_PRGM); break;
		case 'q': emit_key(KEY_CTRL_SOLVE); break;
		case 'r': emit_key(KEY_CTRL_APPS); break;
		case 's': emit_key(KEY_CHAR_ANS); break;
		default: break;
		}
		return;
	}
	if (ch >= 0x20 && ch <= 0x3f) {
		if (s_esc.len < (int) sizeof(s_esc.buf) - 1)
			s_esc.buf[s_esc.len++] = (char) ch;
		return;
	}
	/* Malformed sequence: drop it. */
	s_esc.state = ESC_NONE;
}

static void flush_escape(void)
{
	if (s_esc.state == ESC_NONE)
		return;
	if ((xTaskGetTickCount() - s_esc.last) >= pdMS_TO_TICKS(40)) {
		int was_esc = s_esc.state == ESC_SEEN;
		s_esc.state = ESC_NONE;
		if (was_esc)
			emit_key(KEY_CTRL_EXIT);
	}
}

/* --- the CE entry points --------------------------------------------------- */

/* Non-blocking: 0 when nothing is pending, which is what the shell's poll loop
 * expects. */
uint8_t os_GetCSC(void)
{
	return (uint8_t) ce_input_pop();
}

/* GetKey() itself belongs to the shell (k_csdk.c:334): it wraps os_GetCSC with
 * its own repeat/alpha handling. Only the scan-code source is ours. */
/* --- serial input ----------------------------------------------------------
 *
 * The board has no physical keypad yet, so the serial line is the keyboard:
 * every byte the host types becomes the key the real keypad would send. UART0
 * and the native USB port are both read, because the console may be attached to
 * either one.
 *
 * Ctrl-] is not a key KhiCAS uses, so it is reserved for the screenshot dump:
 * with no REPL left to type a command into, that is the only way to see the
 * screen from the host (tools/fb_conv.py decodes the stream).
 */
/* Serial control bytes (not keypad keys):
 *   0x1d Ctrl-] : PNG screenshot dump
 *   0x1c Ctrl-\ : force 1-D linear input (2D history off)
 *   0x1e Ctrl-^ : restore 2D history (2D editor on first key)
 */
extern void khicas_set_linear_mode(int linear);

/* Host time sync: Ctrl-_ (0x1f) followed by 8 little-endian bytes of Unix
 * epoch seconds. Consumed here instead of becoming keypad input. */
static int s_time_len = -1;
static uint8_t s_time_buf[8];

static void handle_input_byte(uint8_t ch)
{
	if (s_time_len >= 0) {
		s_time_buf[s_time_len++] = ch;
		if (s_time_len == 8) {
			uint64_t epoch = 0;

			for (int i = 7; i >= 0; i--)
				epoch = (epoch << 8) | s_time_buf[i];
			ce_time_set_epoch((time_t) epoch);
			s_time_len = -1;
		}
		return;
	}
	if (ch == 0x1f) {
		ce_screen_wake();
		s_time_len = 0;
		return;
	}
	if (ch == 0x1d) {
		ce_screen_wake();
		ce_screen_dump();
	} else if (ch == 0x1c) {
		ce_screen_wake();
		khicas_set_linear_mode(1);
	} else if (ch == 0x1e) {
		ce_screen_wake();
		khicas_set_linear_mode(0);
	} else {
		feed_key_byte(ch);
	}
}

static void serial_key_task(void *arg)
{
	uint8_t buf[64];
	int usj_ready = (int) (intptr_t) arg;

	for (;;) {
		int n = uart_read_bytes(UART_NUM_0, buf, sizeof buf, pdMS_TO_TICKS(10));

		for (int i = 0; i < n; i++)
			handle_input_byte(buf[i]);
		if (usj_ready) {
			int m = usb_serial_jtag_read_bytes(buf, sizeof buf, 0);

			for (int i = 0; i < m; i++)
				handle_input_byte(buf[i]);
		}
		flush_escape();
	}
}

void ce_input_start(void)
{
	/* The host talks to us over the native USB port, whose baud rate is ignored.
	 * UART0 is still the primary ESP-IDF console and stdout fans out to both;
	 * its writes are paced by the line rate, so at 115200 every screenshot or
	 * long result mirror crawled (a 5 KB base64 dump took ~0.45 s just in UART0).
	 * Raise it so the unused UART0 sink drains ~17x faster. */
	const uart_config_t cfg = {
		.baud_rate = 2000000,
		.data_bits = UART_DATA_8_BITS,
		.parity = UART_PARITY_DISABLE,
		.stop_bits = UART_STOP_BITS_1,
		.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
		.source_clk = UART_SCLK_DEFAULT,
	};
	int usj_ready = 0;

	ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 1024, 0, 0, NULL, 0));
	ESP_ERROR_CHECK(uart_param_config(UART_NUM_0, &cfg));
	/* UART0 is only a stdout sink on this board; its RX (GPIO44 on S3) can be
	 * left floating and generate phantom bytes that wake the backlight / feed
	 * random keys. Hold the line idle-high with the internal pull-up. */
#ifdef CONFIG_IDF_TARGET_ESP32S3
	gpio_set_pull_mode(GPIO_NUM_44, GPIO_PULLUP_ONLY);
#endif

	/* The native USB port: the ROM console writer does not drain the receiver, so
	 * install the driver for interrupt-driven reads. Output still goes through the
	 * ROM writer on the same port. */
	usb_serial_jtag_driver_config_t usj_cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();

	usj_cfg.rx_buffer_size = 1024;
	usj_cfg.tx_buffer_size = 256;
	if (usb_serial_jtag_driver_install(&usj_cfg) == ESP_OK)
		usj_ready = 1;

	xTaskCreatePinnedToCore(serial_key_task, "keys", 8192,
	                        (void *) (intptr_t) usj_ready, 3, NULL, 0);
	ESP_LOGI(TAG, "keys on UART0%s, Ctrl-] dumps the screen",
	         usj_ready ? " and native USB" : "");
}
