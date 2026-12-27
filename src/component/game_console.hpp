#pragma once

#include <deque>
#include <string>
#include <vector>

namespace game_console
{
	struct match
	{
		std::string name;
		std::string value;
	};

	struct ingame_console
	{
		std::string input;
		std::size_t cursor{};
		std::string matched_input;
		std::vector<match> matches;
		std::deque<std::string> history;
		int history_index = -1;
		std::deque<std::string> output;
		std::size_t scroll{};
		bool output_visible{};
	};

	void print(const std::string& text);
}
