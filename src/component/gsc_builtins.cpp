#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "game/game.hpp"

#include "weapon.hpp"
#include "scheduler.hpp"

#include <utils/hook.hpp>

namespace gsc_builtins
{
	namespace
	{
		constexpr std::uint32_t max_functions = 2000;
		constexpr std::uint32_t max_methods = 3200;

		constexpr std::uint64_t hash_iv = 0x10000000233;
		constexpr std::uint64_t hash_start_scr = 0x79D6530B0BB9B5D1;

		constexpr std::uint64_t hash_scr(const std::string_view str)
		{
			std::uint64_t hash = hash_start_scr;
			for (const auto c : str)
			{
				const auto lower = static_cast<std::uint8_t>(c >= 'A' && c <= 'Z' ? c + 32 : c);
				hash = (hash ^ lower) * hash_iv;
			}
			return hash;
		}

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

		constexpr std::uint32_t scr_stack_top_offset = 49800;
		constexpr std::uint32_t scr_param_count_offset = 49812;

		const game::VariableValue* get_param(game::scrContext_t* context, std::uint32_t index)
		{
			auto* base = reinterpret_cast<std::uint8_t*>(context);
			if (index >= *reinterpret_cast<std::uint32_t*>(base + scr_param_count_offset))
			{
				return nullptr;
			}

			return *reinterpret_cast<game::VariableValue**>(base + scr_stack_top_offset) - index;
		}

		std::optional<int> get_param_int(game::scrContext_t* context, std::uint32_t index)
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

		void nengine_set_anim(game::scrContext_t* context, game::scr_entref_t /*entref*/)
		{
			const auto anim = get_param_int(context, 0);
			if (!anim)
			{
				return;
			}

			weapon::set_forced_weapon_anim(*anim, get_param_int(context, 1).value_or(0) != 0);
		}

		const game::BuiltinDef custom_functions[]
		{
			{ hash_scr("nengine_func"), reinterpret_cast<const void*>(&nengine_func), 0 },
			{ hash_scr("nengine_mr"), reinterpret_cast<const void*>(&nengine_mr), 0 },
		};

		const game::BuiltinDef custom_methods[]
		{
			{ hash_scr("nengine_ping"), reinterpret_cast<const void*>(&nengine_ping), 0 },
			{ hash_scr("nengine_set_anim"), reinterpret_cast<const void*>(&nengine_set_anim), 0 },
		};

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
			for (const auto& def : custom_functions)
			{
				if (!find_function_hook.invoke<std::uint16_t>(api, def.name))
				{
					return false;
				}
			}

			for (const auto& def : custom_methods)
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
			if (builtins_present(api))
			{
				return false;
			}

			if (*function_count(api) + std::size(custom_functions) > max_functions ||
				*method_count(api) + std::size(custom_methods) > max_methods)
			{
				return false;
			}

			const game::BuiltinTable functions{ custom_functions, std::size(custom_functions) };
			const game::BuiltinTable methods{ custom_methods, std::size(custom_methods) };

			game::ScrAPI_AddFunctionCollection(api, &functions);
			game::ScrAPI_AddMethodCollection(api, &methods);
			return true;
		}

		void finalize_stub(void* api)
		{
			add_collections(api);
			finalize_hook.invoke<void>(api);
		}

		void register_builtins(void* api)
		{
			if (add_collections(api))
			{
				finalize_hook.invoke<void>(api);
			}
		}

		std::uint16_t find_function_stub(void* api, std::uint64_t name)
		{
			register_builtins(api);
			return find_function_hook.invoke<std::uint16_t>(api, name);
		}

		std::uint16_t find_method_stub(void* api, std::uint64_t name)
		{
			register_builtins(api);
			return find_method_hook.invoke<std::uint16_t>(api, name);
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
		}

		void post_unpack() override
		{
			if (!game::ScrAPI_AddFunctionCollection || !game::ScrAPI_AddMethodCollection ||
				!game::ScrAPI_Finalize || !game::ScrAPI_FindFunction || !game::ScrAPI_FindMethod)
			{
				return;
			}

			find_function_hook.create(game::ScrAPI_FindFunction, find_function_stub);
			find_method_hook.create(game::ScrAPI_FindMethod, find_method_stub);
			finalize_hook.create(game::ScrAPI_Finalize, finalize_stub);
		}
	};
}

REGISTER_COMPONENT(gsc_builtins::component)
