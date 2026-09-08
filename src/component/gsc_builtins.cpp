#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "game/game.hpp"

#include "gsc_builtins.hpp"
#include "weapon.hpp"
#include "scheduler.hpp"

#include <utils/hook.hpp>

namespace gsc_builtins
{
	namespace
	{
		constexpr std::uint32_t max_functions = 2000;
		constexpr std::uint32_t max_methods = 3200;

		constexpr std::uint32_t scr_stack_top_offset = 49800;
		constexpr std::uint32_t scr_param_count_offset = 49812;

		std::vector<game::BuiltinDef>& custom_functions()
		{
			static std::vector<game::BuiltinDef> functions;
			return functions;
		}

		std::vector<game::BuiltinDef>& custom_methods()
		{
			static std::vector<game::BuiltinDef> methods;
			return methods;
		}

		bool registered = false;
		void* active_api = nullptr;

		void nengine_func(game::scrContext_t* /*context*/)
		{
			printf("gsc-builtins: nengine_func() called\n");
		}

		void nengine_mr(game::scrContext_t* /*context*/)
		{
			game::SV_CmdsMP_RequestMapRestart(1, 0);
		}

		void nengine_ping(game::scrContext_t* /*context*/, game::scr_entref_t entref)
		{
			printf("gsc-builtins: nengine_ping() called on ent %u:%u\n", entref.entnum, entref.classnum);
		}

		void nengine_set_anim(game::scrContext_t* context, game::scr_entref_t /*entref*/)
		{
			const auto anim = get_param_int(context, 0);
			if (!anim)
			{
				return;
			}

			weapon::set_forced_weapon_anim(*anim, get_param_int(context, 1).value_or(0) != 0);
		}

		std::uint32_t* function_count(void* api)
		{
			return reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(api) + 83200);
		}

		std::uint32_t* method_count(void* api)
		{
			return reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(api) + 83204);
		}

		utils::hook::detour find_function_hook;
		utils::hook::detour find_method_hook;
		utils::hook::detour finalize_hook;

		bool builtins_present(void* api)
		{
			for (const auto& def : custom_functions())
			{
				if (!find_function_hook.invoke<std::uint16_t>(api, def.name))
				{
					return false;
				}
			}

			for (const auto& def : custom_methods())
			{
				if (!find_method_hook.invoke<std::uint16_t>(api, def.name))
				{
					return false;
				}
			}

			return true;
		}

		bool add_collections(void* api)
		{
			if (custom_functions().empty() && custom_methods().empty())
			{
				return false;
			}

			if (builtins_present(api))
			{
				return false;
			}

			if (*function_count(api) + custom_functions().size() > max_functions ||
				*method_count(api) + custom_methods().size() > max_methods)
			{
				return false;
			}

			const game::BuiltinTable functions{ custom_functions().data(), custom_functions().size() };
			const game::BuiltinTable methods{ custom_methods().data(), custom_methods().size() };

			game::ScrAPI_AddFunctionCollection(api, &functions);
			game::ScrAPI_AddMethodCollection(api, &methods);
			registered = true;
			return true;
		}

		void finalize_stub(void* api)
		{
			add_collections(api);
			finalize_hook.invoke<void>(api);
		}

		void register_builtins(void* api)
		{
			// FindMethod's lazy sort only re-sorts the function region, so a runtime
			// AddMethodCollection must be followed by Finalize or method lookup breaks
			if (add_collections(api))
			{
				finalize_hook.invoke<void>(api);
			}
		}

		std::uint16_t find_function_stub(void* api, std::uint64_t name)
		{
			active_api = api;
			register_builtins(api);
			return find_function_hook.invoke<std::uint16_t>(api, name);
		}

		std::uint16_t find_method_stub(void* api, std::uint64_t name)
		{
			active_api = api;
			register_builtins(api);
			return find_method_hook.invoke<std::uint16_t>(api, name);
		}
	}

	bool builtins_ready()
	{
		return active_api != nullptr;
	}

	std::uint16_t find_builtin(const std::uint64_t name, const bool method)
	{
		if (!active_api)
		{
			return 0;
		}

		register_builtins(active_api);

		return method
			? find_method_hook.invoke<std::uint16_t>(active_api, name)
			: find_function_hook.invoke<std::uint16_t>(active_api, name);
	}

	void add_function(const std::string_view name, const function_t handler)
	{
		if (registered)
		{
			printf("gsc-builtins: '%.*s' added after link, ignored\n", static_cast<int>(name.size()), name.data());
			return;
		}

		custom_functions().emplace_back(game::BuiltinDef{ hash_scr(name), reinterpret_cast<const void*>(handler), 0 });
	}

	void add_method(const std::string_view name, const method_t handler)
	{
		if (registered)
		{
			printf("gsc-builtins: '%.*s' added after link, ignored\n", static_cast<int>(name.size()), name.data());
			return;
		}

		custom_methods().emplace_back(game::BuiltinDef{ hash_scr(name), reinterpret_cast<const void*>(handler), 0 });
	}

	std::uint32_t get_param_count(game::scrContext_t* context)
	{
		auto* base = reinterpret_cast<std::uint8_t*>(context);
		return *reinterpret_cast<std::uint32_t*>(base + scr_param_count_offset);
	}

	const game::VariableValue* get_param(game::scrContext_t* context, const std::uint32_t index)
	{
		if (index >= get_param_count(context))
		{
			return nullptr;
		}

		auto* base = reinterpret_cast<std::uint8_t*>(context);
		return *reinterpret_cast<game::VariableValue**>(base + scr_stack_top_offset) - index;
	}

	std::optional<int> get_param_int(game::scrContext_t* context, const std::uint32_t index)
	{
		const auto* value = get_param(context, index);
		if (!value)
		{
			return std::nullopt;
		}

		switch (value->type)
		{
		case game::VAR_INTEGER:
			return value->u.intValue;
		case game::VAR_FLOAT:
			return static_cast<int>(value->u.floatValue);
		default:
			return std::nullopt;
		}
	}

	std::optional<float> get_param_float(game::scrContext_t* context, const std::uint32_t index)
	{
		const auto* value = get_param(context, index);
		if (!value)
		{
			return std::nullopt;
		}

		switch (value->type)
		{
		case game::VAR_INTEGER:
			return static_cast<float>(value->u.intValue);
		case game::VAR_FLOAT:
			return value->u.floatValue;
		default:
			return std::nullopt;
		}
	}

	std::optional<std::string> get_param_string(game::scrContext_t* context, const std::uint32_t index)
	{
		const auto* value = get_param(context, index);
		if (!value || value->type != game::VAR_STRING || !game::Scr_GetString)
		{
			return std::nullopt;
		}

		const auto* string = game::Scr_GetString(context, index);
		if (!string)
		{
			return std::nullopt;
		}

		return std::string(string);
	}

	void push_int(game::scrContext_t* context, const int value)
	{
		if (game::Scr_AddInt)
		{
			game::Scr_AddInt(context, value);
		}
	}

	void push_float(game::scrContext_t* context, const float value)
	{
		if (game::Scr_AddFloat)
		{
			game::Scr_AddFloat(context, value);
		}
	}

	void push_string(game::scrContext_t* context, const char* value)
	{
		if (game::Scr_AddString)
		{
			game::Scr_AddString(context, value);

			auto* base = reinterpret_cast<std::uint8_t*>(context);
			const auto* top = *reinterpret_cast<game::VariableValue**>(base + scr_stack_top_offset);
			printf("gsc-builtins: push_string('%s') slot type=%d index=%u\n", value, top->type, top->u.stringValue);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			batch.add(SETUP_POINTER(game::ScrAPI_AddFunctionCollection),
				"4C 8B 4A 08 4D 85 C9 74 ? 4C 8B 02 ? ? ? ? 49 8B 00 8B 91 00 45 01 00");

			batch.add(SETUP_POINTER(game::ScrAPI_AddMethodCollection),
				"4C 8B 4A 08 4D 85 C9 74 ? 4C 8B 02 ? ? ? ? 49 8B 00 8B 91 04 45 01 00");

			batch.add(SETUP_POINTER(game::ScrAPI_Finalize),
				"40 53 48 83 EC 20 80 B9 08 45 01 00 00 48 8B D9 75 ? 8B 91 00 45 01 00 4C 8D 0D");

			batch.add(SETUP_POINTER(game::ScrAPI_FindFunction),
				"48 89 5C 24 08 48 89 54 24 10 57 48 83 EC 30 80 B9 08 45 01 00 00 48 8B D9 75");

			batch.add(SETUP_POINTER(game::ScrAPI_FindMethod),
				"48 89 54 24 10 53 48 83 EC 30 80 B9 09 45 01 00 00 48 8B D9 75");

			batch.add(SETUP_POINTER(game::Scr_AddInt),
				"40 53 48 83 EC 20 48 8B DA E8 ? ? ? ? C6 40 08 06 48 89 18 48 83 C4 20 5B C3");

			batch.add(SETUP_POINTER(game::Scr_AddFloat),
				"48 83 EC 38 C5 F8 29 74 24 20 C5 F8 28 F1 E8 ? ? ? ? C5 FA 11 30 "
				"C5 F8 28 74 24 20 C6 40 08 05 48 83 C4 38 C3");

			batch.add(SETUP_POINTER(game::Scr_AddString),
				"48 89 5C 24 08 57 48 83 EC 30 48 8B DA E8 ? ? ? ? 41 B1 07 "
				"C6 44 24 20 01 45 33 C0 48 8D 4C 24 50 48 8B D3 48 8B F8 C6 ? 08 02");
		}

		void post_unpack() override
		{
			if (!game::ScrAPI_AddFunctionCollection || !game::ScrAPI_AddMethodCollection ||
				!game::ScrAPI_Finalize || !game::ScrAPI_FindFunction || !game::ScrAPI_FindMethod)
			{
				return;
			}

			add_function("nengine_func", nengine_func);
			add_function("nengine_mr", nengine_mr);
			add_method("nengine_ping", nengine_ping);
			add_method("nengine_set_anim", nengine_set_anim);

			find_function_hook.create(game::ScrAPI_FindFunction, find_function_stub);
			find_method_hook.create(game::ScrAPI_FindMethod, find_method_stub);
			finalize_hook.create(game::ScrAPI_Finalize, finalize_stub);
		}
	};
}

REGISTER_COMPONENT(gsc_builtins::component)
