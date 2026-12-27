// SPDX-License-Identifier: GPL-3.0-or-later
#include "check.h"

int main()
{
	int failed = 0;
	for (const TestCase& t : test_cases())
	{
		const int before = g_failures;
		t.run();
		const bool ok = g_failures == before;
		failed += !ok;
		std::printf("[%s] %s\n", ok ? " ok " : "FAIL", t.name);
	}
	std::printf("%zu tests, %d failed\n", test_cases().size(), failed);
	return failed != 0;
}
