#pragma once

#include "game/game.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace gsc_builtins
{
	enum class value_type
	{
		other,
		integer,
		floating,
		string,
		vector,
		dvar_hash,
	};

	using function_t = void(*)(game::scrContext_t* context);
	using method_t = void(*)(game::scrContext_t* context, game::scr_entref_t entref);

	constexpr std::uint8_t hash_lower(const char c)
	{
		return static_cast<std::uint8_t>(c >= 'A' && c <= 'Z' ? c + 32 : c);
	}

	constexpr std::uint64_t hash_fnv(const std::string_view str, std::uint64_t hash)
	{
		for (const auto c : str)
		{
			hash = (hash ^ hash_lower(c)) * 0x10000000233ull;
		}
		return hash;
	}

	constexpr std::uint64_t hash_scr_jup(const std::string_view str)
	{
		return hash_fnv(str, 0x79D6530B0BB9B5D1ull);
	}

	constexpr std::uint64_t hash_scr_t10(const std::string_view str)
	{
		if (str.empty())
		{
			return 0;
		}

		const auto seed = hash_fnv("zt@f3yp(d[kkd=_@", (0x1C2F2E3C8A257D07ull ^ hash_lower(str.front())) * 0x10000000233ull);
		return hash_fnv(str.substr(1), seed);
	}

	static_assert(hash_scr_t10("iprintlnbold") == 0x970946CC75E015F5);

	std::uint64_t hash_scr(std::string_view name);

	void add_function(std::string_view name, function_t handler);
	void add_method(std::string_view name, method_t handler);

	bool builtins_ready();
	std::uint16_t find_builtin(std::uint64_t name, bool method);

	std::uint32_t get_param_count(game::scrContext_t* context);
	const game::VariableValue* get_param(game::scrContext_t* context, std::uint32_t index);
	value_type get_type(const game::VariableValue& value);

	std::optional<int> get_param_int(game::scrContext_t* context, std::uint32_t index);
	std::optional<float> get_param_float(game::scrContext_t* context, std::uint32_t index);
	bool can_read_strings();
	const char* get_string(game::scrContext_t* context, std::uint32_t index);
	std::optional<std::string> get_param_string(game::scrContext_t* context, std::uint32_t index);

	void push_int(game::scrContext_t* context, int value);
	void push_float(game::scrContext_t* context, float value);
	void push_string(game::scrContext_t* context, const char* value);
}
