/* ce_examples.c - built-in example scripts stored as KhiCAS AppVars. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "ui_internal.h"

typedef struct {
	ce_example_info_t info;
	const char *code;
} example_t;

static const example_t k_examples[] = {
	{{"quad", "xw", "Quadratic solver", "Algebra",
	  "Solve 2x^2 - 5x + 2 = 0"},
	 "// Solve 2*x^2 - 5*x + 2 = 0\nsolve(2*x^2-5*x+2=0,x)\n"},
	{{"deriv", "xw", "Differentiate", "Calculus",
	  "d/dx of sin(x)*exp(-x^2)"},
	 "// Differentiate sin(x)*exp(-x^2)\nsimplify(diff(sin(x)*exp(-x^2),x))\n"},
	{{"integ", "xw", "Definite integral", "Calculus",
	  "Integral of sin^2(x) from 0 to pi"},
	 "// Definite integral of sin(x)^2 on [0, pi]\nintegrate(sin(x)^2,x,0,pi)\n"},
	{{"matrix", "xw", "3x3 determinant", "Linear algebra",
	  "Determinant of a small matrix"},
	 "// Determinant of a 3x3 matrix\ndet([[1,2,3],[0,4,5],[1,0,6]])\n"},
	{{"stats", "xw", "Mean of data", "Statistics",
	  "Arithmetic mean of a list"},
	 "// Mean of a data list\nmean([12,15,18,22,25])\n"},
	{{"plot", "xw", "Damped sine plot", "Graphics",
	  "Plot sin(x)*exp(-x/5)"},
	 "// Plot a damped sine wave\nplot(sin(x)*exp(-x/5),x=-2..12)\n"},
	{{"limit", "xw", "Limit to e", "Calculus",
	  "(1 + 1/n)^n as n -> infinity"},
	 "// (1 + 1/n)^n as n -> infinity\nlimit((1+1/n)^n,n,infinity)\n"},
	{{"seq", "xw", "Sequence of squares", "Lists",
	  "seq(k^2, k, 1, 10)"},
	 "// Squares 1..10\nseq(k^2,k,1,10)\n"},
	{{"prime", "xw", "Primality check", "Number theory",
	  "Test 2147483647 (a Mersenne prime)"},
	 "// Check a Mersenne prime\nisprime(2147483647)\n"},
	{{"pylist", "py", "Python comprehension", "Python",
	  "[i*i for i in range(10)]"},
	 "# Python-style list comprehension\n[i*i for i in range(10)]\n"},
	{{"pyvars", "py", "Python variables", "Python",
	  "Assign a and b, then compute a**b"},
	 "# Python-style variables and power\na=2\nb=3\na**b\n"},
	{{"field", "xw", "ODE direction field", "Differential equations",
	  "Direction field of y' = y - x"},
	 "// Direction field of y' = y - x\nplotfield(y-x,[x,y])\n"},
	{{"filled", "xw", "Filled 3D contours", "Graphics",
	  "Color-filled elevation bands with colorbar"},
	 "// Filled contours with colorbar and ticks\nplotcontour3d(sin(x)*cos(y),x=-3..3,y=-3..3,levels=8,fill=1,grid=25)\n"},
	{{"random", "xw", "Random permutation", "Probability",
	  "Seed, permutation and sample without replacement"},
	 "// Reproducible random permutation and sample\nsrand(12345)\nrandperm(6)\nsample([2,4,6,8],2,false)\n"},
	{{"hprec", "xw", "Complex high precision", "Numerics",
	  "Complex LambertW to 20 significant digits"},
	 "// Complex LambertW to 20 significant digits\nevalf(LambertW(-1/2),20)\n"},
};

#define EXAMPLE_COUNT ((int) (sizeof k_examples / sizeof k_examples[0]))

int ce_examples_count(void) { return EXAMPLE_COUNT; }

const ce_example_info_t *ce_examples_get(int idx)
{
	if (idx < 0 || idx >= EXAMPLE_COUNT)
		return NULL;
	return &k_examples[idx].info;
}

int ce_examples_read(int idx, char *out, size_t cap)
{
	if (idx < 0 || idx >= EXAMPLE_COUNT || out == NULL || cap == 0)
		return 0;
	snprintf(out, cap, "%.*s", (int) cap - 1, k_examples[idx].code);
	return 1;
}

int ce_examples_install(bool overwrite)
{
	int written = 0;

	for (int i = 0; i < EXAMPLE_COUNT; i++) {
		char path[64];
		struct stat st;

		snprintf(path, sizeof path, "/storage/%s", k_examples[i].info.id);
		if (!overwrite && stat(path, &st) == 0)
			continue;
		/* KhiCAS may still hold the old bytes in its AppVar cache. */
		ce_fs_forget(k_examples[i].info.id);
		FILE *fp = fopen(path, "wb");
		if (fp == NULL)
			continue;
		/* KhiCAS's read_file() strips the 4-byte subtype and the 0 length byte;
		 * XCAS marks an Xcas script, PYCD a Python-compatible script. */
		const char *subtype = strcmp(k_examples[i].info.ext, "py") == 0 ? "PYCD" : "XCAS";
		fwrite(subtype, 1, 4, fp);
		fputc(0, fp);
		fputs(k_examples[i].code, fp);
		if (fclose(fp) == 0)
			written++;
	}
	return written;
}
