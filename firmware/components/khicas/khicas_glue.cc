/* khicas_glue.cc - the platform side of the KhiCAS shell.
 *
 * Everything here is either a CE bootcode symbol with no meaning on this board,
 * a hook the CE build filled in from files this port does not carry, or the
 * entry point that starts the shell's main loop on its own task.
 */
#include "giacPCH.h"
#include "gen.h"
#include "k_csdk.h"
#include "khicas.h"
#include "main.h"
#include "sys/lcd.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

/* --- hooks the CE build provided ----------------------------------------- */

extern "C" {
	/* Types must match the declarations in ti-ce-main/src/main.cc (and its CE
	 * allocator_custom.c): LTO checks them across translation units. */
	void *oom_reserve = nullptr;
	volatile char oom_hit = 0, oom_soft = 0;
	void (*oom_interrupt)(void) = 0;

	/* The shell's python side is not built here; only the flags it shares. */
	int ctrl_c_py = 0;
	int execution_in_progress_py = 0;
}

/* main.h declares the python hooks with C++ linkage; KhiCAS uses them for its
 * Python app, which this port does not carry. */
char *micropy_init(int stack_size, int heap_size)
{
	(void) stack_size;
	(void) heap_size;
	return NULL;
}

int micropy_eval(const char *line)
{
	(void) line;
	return 0;
}

void mp_deinit(void) {}
void mp_stack_ctrl_init(void) {}

/* main.h and textGUI.cc declare these with C++ linkage, so they cannot live in
 * the extern "C" block above. */
void displaylogo(void) {}
int get_free_memory(void) { return 24 * 1024; }

/* The logo (turtle graphics) state the shell keeps in main.cc; nothing here
 * draws a turtle, but main1() touches it at startup. */
logo_turtle &turtle(void)
{
	static logo_turtle t;

	return t;
}

std::vector<logo_turtle> &turtle_stack(void)
{
	static std::vector<logo_turtle> v;

	return v;
}

/* --- entry point ---------------------------------------------------------- */

/* KhiCAS's own main loop, from main.cc. It is a plain C++ function there (no
 * header declares it), so this declaration must not add C linkage. */
int main1(void);

/* What main() (main.cc:1313) does before main1(): sdk_init() and pointing the
 * glyph caches at their storage. Skipping it is not harmless - deletefast()
 * (kgen.cc:198) identifies a pooled object by pointer range against tab11..tab36,
 * so with those left NULL every pooled object went to free() and the heap was
 * corrupt from the very first parse. The tables must stay contiguous: deletefast
 * tests the ranges in order. */
extern "C" void sdk_init(void);

static void khicas_task(void *arg)
{
	(void) arg;
	ESP_LOGI("khicas", "starting the shell");

	sdk_init();
	mp_stack_ctrl_init();

	/* main.cc:1345: the caches live right after the framebuffer, and
	 * ce_screen_init() reserves exactly this tail. */
	giac::tab11 = (giac::char11 *) (((unsigned char *) lcd_Ram) + LCD_WIDTH_PX * LCD_HEIGHT_PX);
	giac::tab16 = (giac::char16 *) (giac::tab11 + giac::ALLOC11);
	giac::tab15 = (giac::char15 *) (giac::tab16 + giac::ALLOC16);
	giac::tab36 = (giac::char36 *) (giac::tab15 + giac::ALLOC15);

	main1();
	ESP_LOGW("khicas", "the shell returned; idling");
	for (;;)
		vTaskDelay(pdMS_TO_TICKS(1000));
}

extern "C" void khicas_start(void)
{
	/* The shell is a deep, blocking loop (menus, 2D editor, evaluation); give it
	 * its own task. 16 KB is what the CE build reserves, but save_console_state_smem
	 * puts a VLA of the whole session (file.cc:203) on this stack, and an overflow
	 * here lands in the neighbouring heap block - which is exactly how the first
	 * "tlsf align_up" panic appeared. 32 KB leaves room for that VLA. */
	xTaskCreatePinnedToCore(khicas_task, "khicas", 32 * 1024, NULL, 5, NULL, 1);
}
