#pragma once

#include "game/game.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace gsc_builtins
{
	using function_t = void(*)(game::scrContext_t* context);
	using method_t = void(*)(game::scrContext_t* context, game::scr_entref_t entref);

	// HashJupScr: FNV1a over the lowercased identifier, unmasked
	constexpr std::uint64_t hash_scr(const std::string_view str)
	{
		std::uint64_t hash = 0x79D6530B0BB9B5D1;
		for (const auto c : str)
		{
			const auto lower = static_cast<std::uint8_t>(c >= 'A' && c <= 'Z' ? c + 32 : c);
			hash = (hash ^ lower) * 0x10000000233;
		}
		return hash;
	}

	void add_function(std::string_view name, function_t handler);
	void add_method(std::string_view name, method_t handler);

	bool builtins_ready();
	std::uint16_t find_builtin(std::uint64_t name, bool method);

	std::uint32_t get_param_count(game::scrContext_t* context);
	const game::VariableValue* get_param(game::scrContext_t* context, std::uint32_t index);

	std::optional<int> get_param_int(game::scrContext_t* context, std::uint32_t index);
	std::optional<float> get_param_float(game::scrContext_t* context, std::uint32_t index);
	std::optional<std::string> get_param_string(game::scrContext_t* context, std::uint32_t index);

	void push_int(game::scrContext_t* context, int value);
	void push_float(game::scrContext_t* context, float value);
	void push_string(game::scrContext_t* context, const char* value);
}
