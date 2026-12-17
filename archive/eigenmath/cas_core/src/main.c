// PORT: the upstream command line front end is replaced by a library-style API.
// The calculator (firmware/main) and the host regression runner (host/) call these.

void
cas_run(char *buf)
{
	run(buf);
}

void
cas_display(void)
{
	fmt();
}

// The engine calls display() and printbuf() through prototypes.h; keep the names.
void
display(void)
{
	cas_display();
}

void
printbuf(char *s, int color)
{
	cas_out_write(s, color);
}

void
eval_draw(struct atom *p1)
{
	(void) p1; // plotting is a UI concern on the calculator
	push_symbol(NIL);
}

void
eval_exit(struct atom *p1)
{
	(void) p1;
	push_symbol(NIL); // the UI decides what "exit" means
}

// The result of the last successful run(), still live in the atom pool. The display
// layer lays it out directly instead of re-parsing the formatted character grid.
struct atom *
cas_last_result(void)
{
	return get_binding(symbol(LAST));
}

// expand(f): upstream keeps expansion in a global mode flag (run() turns it on,
// noexpand() turns it off), so expand(f) used to be an undefined call that printed
// the already-expanded argument inside a wrapper. HP Prime has EXPAND(), so make it
// a real keyword: evaluate the argument with the flag forced on.
void
eval_expand(struct atom *p1)
{
	int t = expanding;
	expanding = 1;
	push(cadr(p1));
	evalf();
	expanding = t;
}
