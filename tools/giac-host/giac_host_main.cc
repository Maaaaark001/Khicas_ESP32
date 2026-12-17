// Host probe for the giac port: the same call the firmware's :giac command makes.
#include <cstdio>
#include <string>

extern "C" int cas_giac_selftest(char *out, int cap);

int main()
{
	char buf[512];

	int rc = cas_giac_selftest(buf, (int) sizeof buf);
	printf("rc=%d out=%s\n", rc, buf);
	return rc;
}
