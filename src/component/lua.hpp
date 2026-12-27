#pragma once

namespace lua
{
	bool is_available();
	bool execute(const std::string& code, std::string* result = nullptr);
}
