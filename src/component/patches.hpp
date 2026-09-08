#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace patches
{
	std::optional<std::string> describe_script_address(std::uint64_t address);
}
