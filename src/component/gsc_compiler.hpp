#pragma once

#include <cinnabar.hpp>

#include <filesystem>
#include <string>

namespace gsc_compiler
{
	struct target
	{
		cinnabar::game game;
		const char* define;
	};

	struct result
	{
		std::string bytecode;
		std::string error;
	};

	std::filesystem::file_time_type build_time();
	result compile(const target& target, const std::filesystem::path& source, const std::string& name);
}
