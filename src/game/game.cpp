#include <std_include.hpp>
#include "game.hpp"

#include <identification/game.hpp>

#include <utils/flags.hpp>
#include <utils/string.hpp>

namespace game
{
	namespace
	{
		bool is_client(const std::string_view name)
		{
			static const auto client_name = identification::game::get_target_game().client_name;
			return client_name == name;
		}
	}

	bool is_jup()
	{
		return is_client("jup-mod");
	}

	bool is_t10()
	{
		return is_client("t10-mod");
	}

	bool is_sat()
	{
		return is_client("sat-mod");
	}

	uint64_t base_address;

	void load_base_address()
	{
		const auto module = GetModuleHandle(NULL);
		base_address = uint64_t(module);
	}

	DvarValue* get_current(game::dvar_t_IW9* dvar) {
		if (!dvar) 
			return nullptr;

		auto dvar_ship_IW9 = reinterpret_cast<game::dvar_t_IW9*>(dvar);
		return &dvar_ship_IW9->current;
	}

	bool dvar_is_enabled_safe(game::dvar_t_IW9* dvar)
	{
		if (!dvar)
			return false;

		auto current = get_current(dvar);
		if (!current)
			return false;

		return current->enabled;
	}

	// meme
	dvar_t_IW9* Dvar_RegisterString(const char* name, const char* str, game::DvarFlags flags, const char* desc)
	{
		game::DvarLimits domain{};
		game::DvarValue value{};
		value.string = utils::memory::duplicate_string(str); // not sure if needed lmao
		auto hash = game::iw9::hash_dvar(name);
		return game::Dvar_RegisterVariant_IW9(hash, DVAR_TYPE_STRING, flags, &value, &domain, desc);
	}

	dvar_t_IW9* Dvar_RegisterBool(const char* name, bool val, DvarFlags flags, const char* desc)
	{
		game::DvarLimits domain{};
		game::DvarValue value{};
		value.enabled = val;
		auto hash = game::iw9::hash_dvar(name);
		return game::Dvar_RegisterVariant_IW9(hash, DVAR_TYPE_BOOL, flags, &value, &domain, desc);
	}

	dvar_t_IW9* Dvar_RegisterInt(const char* name, int val, int min, int max, DvarFlags flags, const char* desc)
	{
		game::DvarLimits domain{};
		domain.integer.min = min;
		domain.integer.max = max;

		game::DvarValue value{};
		value.integer = val;

		auto hash = game::iw9::hash_dvar(name);
		return game::Dvar_RegisterVariant_IW9(hash, DVAR_TYPE_INT, flags, &value, &domain, desc);
	}

	int Cmd_Argc()
	{
		return cmd_args->argc[cmd_args->nesting];
	}

	const char* Cmd_Argv(int argIndex)
	{
		if (argIndex >= cmd_args->argc[cmd_args->nesting])
			return nullptr;
		else
			return cmd_args->argv[cmd_args->nesting][argIndex];
	}
}

size_t operator"" _b(const size_t ptr)
{
	return game::base_address + ptr;
}

size_t reverse_b(const size_t ptr)
{
	return ptr - game::base_address;
}

size_t reverse_b(const void* ptr)
{
	return reverse_b(reinterpret_cast<size_t>(ptr));
}
