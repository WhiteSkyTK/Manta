// SPDX-License-Identifier: GPL-3.0-or-later
// Tiny test runner, so the project has no dependencies to download.
#pragma once
#include <cstdio>
#include <functional>
#include <vector>

struct TestCase
{
	const char* name;
	std::function<void()> run;
};
inline std::vector<TestCase>& test_cases()
{
	static std::vector<TestCase> v;
	return v;
}
inline int g_failures = 0;
struct Register
{
	Register(const char* n, std::function<void()> f) { test_cases().push_back({n, std::move(f)}); }
};
#define TEST(name) \
	static void name(); \
	static const Register reg_##name(#name, name); \
	static void name()
#define CHECK(cond) \
	do \
	{ \
		if (!(cond)) \
		{ \
			g_failures++; \
			std::fprintf(stderr, "  %s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
		} \
	} while (0)
