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
		struct vm_layout
		{
			std::uint32_t stack_top;
			bool stack_top_indirect;
			std::uint32_t param_count;
			std::uint32_t function_count;
			std::uint32_t method_count;
			std::uint32_t max_functions;
			std::uint32_t max_methods;
			std::uint32_t handler_context_offset;
			std::uint8_t var_string;
			std::uint8_t var_vector;
			std::uint8_t var_float;
			std::uint8_t var_integer;
			std::uint8_t var_dvar_hash;
			std::uint64_t (*hash_name)(std::string_view name);
		};

		constexpr vm_layout jup_layout{ 0xC288, false, 0xC294, 0x14500, 0x14504, 2000, 3200, 0, 2, 4, 5, 6, 10, hash_scr_jup };
		constexpr vm_layout t10_layout{ 0xC478, false, 0xC484, 0x16A80, 0x16A84, 2500, 3300, 0x30, 2, 4, 6, 7, 12, hash_scr_t10 };
		constexpr vm_layout sat_layout{ 0x688, true, 0x694, 0x18380, 0x18384, 2700, 3500, 0x10, 2, 4, 6, 7, 12, hash_scr_t10 };

		const vm_layout* layout = &jup_layout;

		const void* adapt_handler(const void* handler)
		{
			const auto offset = layout->handler_context_offset;
			if (!offset)
			{
				return handler;
			}

			return utils::hook::assemble([&](utils::hook::assembler& a)
			{
				a.add(rcx, offset);
				a.jmp(const_cast<void*>(handler));
			});
		}

		std::recursive_mutex builtins_mutex;
		void* active_api = nullptr;

		utils::hook::detour find_function_hook;
		utils::hook::detour find_method_hook;
		utils::hook::detour finalize_hook;

		game::BuiltinDef make_builtin(const std::string_view name, const void* handler)
		{
			return { hash_scr(name), adapt_handler(handler), false, 0, std::numeric_limits<std::uint8_t>::max() };
		}

		std::deque<game::BuiltinDef>& custom_functions()
		{
			static std::deque<game::BuiltinDef> functions;
			return functions;
		}

		std::deque<game::BuiltinDef>& custom_methods()
		{
			static std::deque<game::BuiltinDef> methods;
			return methods;
		}

		std::uint32_t* function_count(void* api)
		{
			return reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(api) + layout->function_count);
		}

		std::uint32_t* method_count(void* api)
		{
			return reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(api) + layout->method_count);
		}

		std::vector<const game::BuiltinDef*> find_missing(void* api, const std::deque<game::BuiltinDef>& defs, utils::hook::detour& find_hook)
		{
			std::vector<const game::BuiltinDef*> missing;
			for (const auto& def : defs)
			{
				if (!find_hook.invoke<std::uint16_t>(api, def.name))
				{
					missing.push_back(&def);
				}
			}

			return missing;
		}

		bool add_collections(void* api)
		{
			const auto functions = find_missing(api, custom_functions(), find_function_hook);
			const auto methods = find_missing(api, custom_methods(), find_method_hook);

			if (functions.empty() && methods.empty())
			{
				return false;
			}

			if (*function_count(api) + functions.size() > layout->max_functions ||
				*method_count(api) + methods.size() > layout->max_methods)
			{
				return false;
			}

			for (const auto* def : functions)
			{
				const game::BuiltinTable table{ def, 1 };
				game::ScrAPI_AddFunctionCollection(api, &table);
			}

			for (const auto* def : methods)
			{
				const game::BuiltinTable table{ def, 1 };
				game::ScrAPI_AddMethodCollection(api, &table);
			}

			return true;
		}

		void finalize_stub(void* api)
		{
			std::lock_guard lock(builtins_mutex);
			add_collections(api);
			finalize_hook.invoke<void>(api);
		}

		void register_builtins(void* api)
		{
			std::lock_guard lock(builtins_mutex);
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
			return 0;

		register_builtins(active_api);

		return method
			? find_method_hook.invoke<std::uint16_t>(active_api, name)
			: find_function_hook.invoke<std::uint16_t>(active_api, name);
	}

	std::uint64_t hash_scr(const std::string_view name)
	{
		return layout->hash_name(name);
	}

	void add_function(const std::string_view name, const function_t handler)
	{
		std::lock_guard lock(builtins_mutex);
		custom_functions().push_back(make_builtin(name, reinterpret_cast<const void*>(handler)));
	}

	void add_method(const std::string_view name, const method_t handler)
	{
		std::lock_guard lock(builtins_mutex);
		custom_methods().push_back(make_builtin(name, reinterpret_cast<const void*>(handler)));
	}

	std::uint32_t get_param_count(game::scrContext_t* context)
	{
		auto* base = reinterpret_cast<std::uint8_t*>(context);
		return *reinterpret_cast<std::uint32_t*>(base + layout->param_count);
	}

	const game::VariableValue* get_param(game::scrContext_t* context, const std::uint32_t index)
	{
		if (index >= get_param_count(context))
		{
			return nullptr;
		}

		auto* stack_top = reinterpret_cast<std::uint8_t*>(context) + layout->stack_top;
		if (layout->stack_top_indirect)
		{
			stack_top = *reinterpret_cast<std::uint8_t**>(stack_top);
		}

		return *reinterpret_cast<game::VariableValue**>(stack_top) - index;
	}

	value_type get_type(const game::VariableValue& value)
	{
		const auto type = static_cast<std::uint8_t>(value.type);

		if (type == layout->var_integer) return value_type::integer;
		if (type == layout->var_float) return value_type::floating;
		if (type == layout->var_string) return value_type::string;
		if (type == layout->var_vector) return value_type::vector;
		if (type == layout->var_dvar_hash) return value_type::dvar_hash;
		return value_type::other;
	}

	std::optional<int> get_param_int(game::scrContext_t* context, const std::uint32_t index)
	{
		const auto* value = get_param(context, index);
		if (!value)
		{
			return std::nullopt;
		}

		switch (get_type(*value))
		{
		case value_type::integer:
			return value->u.intValue;
		case value_type::floating:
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

		switch (get_type(*value))
		{
		case value_type::integer:
			return static_cast<float>(value->u.intValue);
		case value_type::floating:
			return value->u.floatValue;
		default:
			return std::nullopt;
		}
	}

	bool can_read_strings()
	{
		return game::Scr_GetString || game::SL_ConvertToString;
	}

	const char* get_string(game::scrContext_t* context, const std::uint32_t index)
	{
		if (game::Scr_GetString)
		{
			return game::Scr_GetString(context, index);
		}

		const auto* value = get_param(context, index);
		if (!value || get_type(*value) != value_type::string || !game::SL_ConvertToString)
		{
			return nullptr;
		}

		return game::SL_ConvertToString(static_cast<game::scr_string_t>(value->u.stringValue));
	}

	std::optional<std::string> get_param_string(game::scrContext_t* context, const std::uint32_t index)
	{
		const auto* value = get_param(context, index);
		if (!value || get_type(*value) != value_type::string)
		{
			return std::nullopt;
		}

		const auto* string = get_string(context, index);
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
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{

			if (game::is_sat())
			{
				layout = &sat_layout;

				batch.add(SETUP_POINTER(game::ScrAPI_AddFunctionCollection),
					"4C 8B 02 0F 1F 40 00 49 8B 00 8B 91 80 83 01 00", SETUP_MOD(sub(9)));

				batch.add(SETUP_POINTER(game::ScrAPI_AddMethodCollection),
					"4C 8B 02 0F 1F 40 00 49 8B 00 8B 91 84 83 01 00", SETUP_MOD(sub(9)));

				batch.add(SETUP_POINTER(game::ScrAPI_Finalize),
					"80 BB 89 83 01 00 00 75 ? 8B 93 84 83 01 00 48 8D 8B C0 A8 00 00", SETUP_MOD(sub(0x32)));

				batch.add(SETUP_POINTER(game::ScrAPI_FindFunction),
					"44 8B 83 80 83 01 00 48 8D 05 ? ? ? ? 41 B9 10 00 00 00 48 89 44 24 20 48 8B D3", SETUP_MOD(sub(0x3B)));

				batch.add(SETUP_POINTER(game::ScrAPI_FindMethod),
					"44 8B 83 84 83 01 00 48 8D 05 ? ? ? ? 48 8D 93 C0 A8 00 00", SETUP_MOD(sub(0x36)));

				batch.add(SETUP_POINTER(game::Scr_AddInt),
					"48 63 FA 48 8B D9 E8 ? ? ? ? 48 8B 8B ? ? ? ? 48 8B 83 ? ? ? ? 48 39 01 74 ? FF 83 ? ? ? ? "
					"48 83 01 10 48 8B 83 ? ? ? ? 48 8B 5C 24 30 48 8B 08 C6 41 08 07", SETUP_MOD(sub(0xA)));

				batch.add(SETUP_POINTER(game::Scr_AddFloat),
					"C5 F8 28 F1 48 8B D9 E8 ? ? ? ? 48 8B 8B ? ? ? ? 48 8B 83 ? ? ? ? 48 39 01 74 ? FF 83 ? ? ? ? "
					"48 83 01 10 48 8B 83 ? ? ? ? 48 8B 08 C5 FA 11 31", SETUP_MOD(sub(0xC)));

				batch.add(SETUP_POINTER(game::Scr_AddString),
					"48 8B FA 48 8B D9 E8 ? ? ? ? 48 8B 8B ? ? ? ? 48 8B 83 ? ? ? ? 48 39 01 74 ? FF 83 ? ? ? ? "
					"41 B1 01 48 83 01 10 45 33 C0", SETUP_MOD(sub(0xA)));
				return;
			}

			if (game::is_t10())
			{
				layout = &t10_layout;

				batch.add(SETUP_POINTER(game::ScrAPI_AddFunctionCollection),
					"4C 8B 4A 08 4D 85 C9 74 ? 4C 8B 02 ? ? ? ? 49 8B 00 8B 91 80 6A 01 00");

				batch.add(SETUP_POINTER(game::ScrAPI_AddMethodCollection),
					"4C 8B 4A 08 4D 85 C9 74 ? 4C 8B 02 ? ? ? ? 49 8B 00 8B 91 84 6A 01 00");

				batch.add(SETUP_POINTER(game::ScrAPI_Finalize),
					"40 53 48 83 EC 20 80 B9 88 6A 01 00 00 48 8B D9 75 ? 8B 91 80 6A 01 00 4C 8D 0D");

				batch.add(SETUP_POINTER(game::ScrAPI_FindFunction),
					"48 89 5C 24 08 48 89 54 24 10 57 48 83 EC 30 80 B9 88 6A 01 00 00 48 8B D9 75");

				batch.add(SETUP_POINTER(game::ScrAPI_FindMethod),
					"48 89 54 24 10 53 48 83 EC 30 80 B9 89 6A 01 00 00 48 8B D9 75");

				batch.add(SETUP_POINTER(game::Scr_AddInt),
					"48 89 5C 24 08 57 48 83 EC 20 48 8B FA 48 8B D9 E8 ? ? ? ? 48 8B 8B ? ? ? ? 48 3B 8B ? ? ? ? "
					"74 ? 48 8D 83 ? ? ? ? 48 3B C8 74 ? FF 83 ? ? ? ? 48 8D 41 10 48 89 83 ? ? ? ? "
					"48 8B 5C 24 30 C6 40 08 07");

				batch.add(SETUP_POINTER(game::Scr_AddFloat),
					"40 53 48 83 EC 30 C5 F8 29 74 24 20 C5 F8 28 F1 48 8B D9 E8 ? ? ? ? 48 8B 8B ? ? ? ? "
					"48 3B 8B ? ? ? ? 74 ? 48 8D 83 ? ? ? ? 48 3B C8 74 ? FF 83 ? ? ? ? 48 8D 41 10 "
					"48 89 83 ? ? ? ? C5 FA 11 30 C5 F8 28 74 24 20 C6 40 08 06");

				batch.add(SETUP_POINTER(game::Scr_AddString),
					"48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B F2 48 8B F9 E8 ? ? ? ? 48 8B 9F ? ? ? ? "
					"48 3B 9F ? ? ? ? 74 ? 48 8D 87 ? ? ? ? 48 3B D8 74 ? FF 87 ? ? ? ? 48 8D 4C 24 30 "
					"48 83 C3 10 41 B1 01 48 89 9F ? ? ? ? 45 33 C0 48 8B D6 C6 43 08 02");
				return;
			}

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

			add_function("nengine_mr", [](game::scrContext_t*)
			{
				game::SV_CmdsMP_RequestMapRestart(true, false, false);
			});

			add_method("nengine_set_anim", [](game::scrContext_t* context, game::scr_entref_t)
			{
				const auto anim = get_param_int(context, 0);
				if (!anim)
				{
					return;
				}

				weapon::set_forced_weapon_anim(*anim, get_param_int(context, 1).value_or(0) != 0);
			});

			find_function_hook.create(game::ScrAPI_FindFunction, find_function_stub);
			find_method_hook.create(game::ScrAPI_FindMethod, find_method_stub);
			finalize_hook.create(game::ScrAPI_Finalize, finalize_stub);
		}
	};
}

REGISTER_COMPONENT(gsc_builtins::component)
