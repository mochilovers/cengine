#pragma once

#include <cstdio>

namespace utils::console_log
{
	int print(const char* format, ...);
}

#define printf utils::console_log::print
