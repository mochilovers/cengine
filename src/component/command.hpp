#pragma once

#include "game/game.hpp"

namespace command
{
	void add_raw(const char* name, void (*callback)());
	void add(const char* name, const std::function<void()>& callback);
	void execute(const std::string& line);
	std::string format_dvar_value(const game::dvar_t_IW9* dvar);

	void ensure_console();
}
