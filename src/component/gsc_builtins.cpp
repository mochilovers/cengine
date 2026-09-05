#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "game/game.hpp"

#include <utils/hook.hpp>

namespace gsc_builtins
{
	namespace
	{
		// ScrAPI holds both collections inline: functions at +0 (2000 entries), methods at +32000 (3200),
		// each entry {u64 name, BuiltinDef* def}. Registering past a capacity walks into the next region.
		constexpr std::uint32_t max_functions = 2000;
		constexpr std::uint32_t max_methods = 3200;

		constexpr std::uint64_t hash_iv = 0x10000000233;
		constexpr std::uint64_t hash_start_scr = 0x79D6530B0BB9B5D1;

		// acts hash::HashJupScr - the identifier hash the compiler writes into the import table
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

		void nengine_version(game::scrContext_t* /*context*/)
		{
			printf("gsc-builtins: nengine_version() called\n");
		}

		void nengine_ping(game::scrContext_t* /*context*/, game::scr_entref_t entref)
		{
			printf("gsc-builtins: nengine_ping() called on ent %u:%u\n", entref.entnum, entref.classnum);
		}

		const game::BuiltinDef custom_functions[]
		{
			{ hash_scr("nengine_version"), reinterpret_cast<const void*>(&nengine_version), 0 },
		};

		const game::BuiltinDef custom_methods[]
		{
			{ hash_scr("nengine_ping"), reinterpret_cast<const void*>(&nengine_ping), 0 },
		};

		std::uint32_t* function_count(void* api)
		{
			return reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(api) + 83200);
		}

		std::uint32_t* method_count(void* api)
		{
			return reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(api) + 83204);
		}

		void* registered_api = nullptr;
		std::uint32_t registered_function_count = 0;

		void register_builtins(void* api)
		{
			// the instance can be reconstructed, which drops our entries and rewinds the count
			if (api == registered_api && *function_count(api) >= registered_function_count)
			{
				return;
			}

			if (*function_count(api) + std::size(custom_functions) > max_functions ||
				*method_count(api) + std::size(custom_methods) > max_methods)
			{
				printf("gsc-builtins: no room in the builtin tables (%u functions, %u methods used)\n",
					*function_count(api), *method_count(api));
				return;
			}

			const game::BuiltinTable functions{ custom_functions, std::size(custom_functions) };
			const game::BuiltinTable methods{ custom_methods, std::size(custom_methods) };

			game::ScrAPI_AddFunctionCollection(api, &functions);
			game::ScrAPI_AddMethodCollection(api, &methods);

			// FindMethod's own lazy sort re-sorts the function table instead of the method table, so the
			// method collection must be sorted here while both dirty flags are still set.
			game::ScrAPI_Finalize(api);

			registered_api = api;
			registered_function_count = *function_count(api);

			printf("gsc-builtins: registered %zu function(s) and %zu method(s) (%u/%u, %u/%u used)\n",
				std::size(custom_functions), std::size(custom_methods),
				*function_count(api), max_functions, *method_count(api), max_methods);
		}

		utils::hook::detour find_function_hook;
		std::uint16_t find_function_stub(void* api, std::uint64_t name)
		{
			register_builtins(api);
			return find_function_hook.invoke<std::uint16_t>(api, name);
		}

		utils::hook::detour find_method_hook;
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
				printf("gsc-builtins: ScrAPI signatures missing, custom builtins disabled\n");
				return;
			}

			// the linker hands us the api instance as the first argument, so registration needs no
			// scrContext offset and cannot race the instance's construction
			find_function_hook.create(game::ScrAPI_FindFunction, find_function_stub);
			find_method_hook.create(game::ScrAPI_FindMethod, find_method_stub);
		}
	};
}

REGISTER_COMPONENT(gsc_builtins::component)
