#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "scheduler.hpp"

#include "game/game.hpp"
#include <identification/game.hpp>

#include <utils/hook.hpp>
#include <utils/memory.hpp>
#include <utils/string.hpp>
#include <utils/io.hpp>

#include <inttypes.h>

namespace patches
{
	namespace
	{
		utils::memory::allocator allocator{};

		std::unordered_map<std::uint64_t, std::string> script_hashes;

		void* GameMessageVA_Stub{};
		void* DB_GetRawBuffer_call{};
	}

	utils::hook::detour sv_kick_client_num_hook;
	void sv_kick_client_num_stub(const int client_num, const char* reason, bool kicked_for_inactivity)
	{
		printf("%s\n", reason);
		if (!strcmp(reason, "EXE/PLAYERKICKED_BOT_BALANCE"))
		{
			return;
		}

		sv_kick_client_num_hook.invoke<void>(client_num, reason, kicked_for_inactivity);
	}

	utils::hook::detour make_game_message_hook;
	char* make_game_message_stub_iw9(char* a1, char* a2, int a3, const char* a4)
	{
		printf("[GScr_MakeGameMessage] %s\n", a4);
		return game::Core_strcpy_va(a1, a2, a3, a4);
	}

	std::unordered_map<std::string, game::RawFile*> loaded_scripts;

	game::RawFile* get_loaded_script(const std::string& name)
	{
		const auto itr = loaded_scripts.find(name);
		return (itr == loaded_scripts.end()) ? nullptr : itr->second;
	}

	void print_loading_script(const std::string& name)
	{
		printf("Loading GSC script '%s'\n", name.data());
	}

	void load_script(std::string& name, const std::string& data, const bool is_custom)
	{
		const auto host_path = (utils::nt::library{}.get_folder() / "neura/").generic_string();
		printf("host_path: %s\n", host_path.data());

		auto i = name.find(host_path);
		if (i != std::string::npos)
		{
			name.erase(i, host_path.length());
		}

		auto base_name = name;
		if (!utils::string::ends_with(name, ".gsc"))
		{
			printf("GSC script '%s' failed to load due to invalid suffix.\n", name.data());
			return;
		}

		if (is_custom)
		{
			// .gsc suffix will be added back by Scr_LoadScript
			base_name = name.substr(0, name.size() - 4);
			if (base_name.empty())
			{
				printf("GSC script '%s' failed to load due to invalid name.\n", name.data());
				return;
			}
		}

		auto* raw_file = allocator.allocate<game::RawFile>();
		// use script name with .gsc suffix for DB_FindXAssetHeader hook
		raw_file->name = allocator.duplicate_string(name);
		raw_file->buffer = allocator.duplicate_string(data);
		raw_file->len = static_cast<int>(data.length());

		printf("adding \"%s\" to loaded scripts\n", name.data());
		loaded_scripts[name] = raw_file;

		if (is_custom)
		{
			auto script_hash = game::iw9::hash_asset(name);
			script_hashes.insert_or_assign(script_hash, name);
			game::Scr_LoadScript_JUP(game::ScriptContext_Server(), script_hash, false);
			printf("2 \n");
		}
	}

	void load_scripts_folder(const std::string& script_dir, const bool is_custom)
	{
		if (!utils::io::directory_exists(script_dir))
		{
			return;
		}

		const auto scripts = utils::io::list_files(script_dir);

		std::error_code e;
		for (const auto& script : scripts)
		{
			std::string data;
			auto script_file = script.generic_string();
			if (!std::filesystem::is_directory(script, e) && utils::io::read_file(script_file, &data))
			{
				print_loading_script(script_file);
				load_script(script_file, data, is_custom);
				continue;
			}

			// Do not traverse directories for custom scripts.
			if (std::filesystem::is_directory(script, e) && !is_custom)
			{
				load_scripts_folder(script_file, is_custom);
			}
		}
	}

	void load_scripts()
	{
		printf("load_scripts\n");

		const utils::nt::library host{};

		const auto neura_folder = host.get_folder() / "neura";
		printf("neura_folder: %s\n", neura_folder.generic_string().data());

		const auto load = [&neura_folder](const std::filesystem::path& folder, const bool is_custom)
		{
			load_scripts_folder((neura_folder / folder).string(), is_custom);
		};

		// scripts folder is for overriding stock scripts the game uses
		load("scripts", false);

		// custom_scripts is for loading completely custom scripts the game doesn't use
		load("custom_scripts", true);
	}

	utils::hook::detour db_find_x_asset_header_hook;
	game::RawFile* db_find_x_asset_header_stub(game::XAssetType type, uint64_t name, int a3, int createDefault)
	{
		//printf("db_find_x_asset_header_stub: type=%d, name=%llu\n", type, name);
		auto* asset_header = db_find_x_asset_header_hook.invoke<game::RawFile*>(
			type, name, a3, createDefault);

		if (type != 69)
		{
			return asset_header;
		}

		//printf("db_find_x_asset_header_stub: checking loaded script for %llu\n", name);

		if (script_hashes.contains(name))
		{
			auto cached_name = utils::memory::duplicate_string(script_hashes[name]);
			auto* script = get_loaded_script(cached_name);
			if (script)
			{
				printf("found loaded script for '%s'\n", cached_name);

				// print callstack for debugging
				{
					void* stack[62];
					const auto frames = CaptureStackBackTrace(0, 62, stack, nullptr);
					printf("callstack:\n");
					for (size_t i = 0; i < frames; i++)
					{
						// remove the game::base_address from the result to get cleaner output, and show the module?
						//void* dud = stack[i];
						uint64_t offset = reinterpret_cast<uint64_t>(stack[i]) - game::base_address;
						printf("  0x%016llx\n", offset);
					}
				}

				return script;
			}
		}

		return asset_header;
	}

	void clear_script_memory()
	{
		loaded_scripts.clear();
		allocator.clear();
	}

	utils::hook::detour g_main_mp_shutdowngame_hook;
	void g_main_mp_shutdowngame_stub(bool full_clear)
	{
		g_main_mp_shutdowngame_hook.invoke<void>(full_clear);
		if (full_clear)
			clear_script_memory();
	}

	void begin_load_scripts_stub(game::scrContext_t* ctx)
	{
		game::Scr_BeginLoadScripts(ctx);

		if (!game::Com_FrontEnd_IsInFrontEnd())
		{
			load_scripts();
		}
	}

	void db_get_raw_buffer_stub_iw9(game::RawFile* rawfile, char* buf, const int size)
	{
		if (rawfile->len > 0 && rawfile->compressedLen == 0)
		{
			printf("db_get_raw_buffer_stub_iw9: returning uncompressed buffer for %s (ret address: %p)\n", rawfile->name, (void*)_ReturnAddress());
			std::memset(buf, 0, size);
			std::memcpy(buf, rawfile->buffer, std::min(rawfile->len, size));
			return;
		}

		game::DB_GetRawBuffer(rawfile, buf, size);
	}

	struct GscObj23 {
		uint8_t magic[8];
		uint64_t name;
		uint16_t unk10;
		uint16_t animtree_use_count;
		uint16_t animtree_count;
		uint16_t unk16;
		uint16_t export_count;
		uint16_t fixup_count;
		uint16_t unk1C;
		uint16_t imports_count;
		uint16_t includes_count;
		uint16_t unk22;
		uint16_t string_count;
		uint16_t unk26;
		uint16_t unk28;
		uint16_t unk2A;
		uint32_t animtree_use_offset;
		uint32_t animtree_offset;
		uint32_t cseg_offset;
		uint32_t cseg_size;
		uint32_t unk3C;
		uint32_t export_offset;
		uint32_t fixup_offset;
		uint32_t size1;
		uint32_t import_table;
		uint32_t include_table;
		uint32_t size2;
		uint32_t string_table;
		uint32_t unk5C;

		uint64_t GetMagic() {
			return *reinterpret_cast<uint64_t*>(magic);
		}
	};

	/*
	utils::hook::detour test_hook;

	std::string gscBuffer{};

	int test_stub(void* ctx, GscObj23* obj, uint32_t* error)
	{
		auto bra = (obj->name & 0x7FFFFFFFFFFFFFFF);

		static const auto bruh = game::iw9::hash_asset("script_13645532f846e433");

		if (bra == 0x3f51a039c4a1a113) {
			printf("\n\n\nATTEMPTING OVERRIDE FOR\n\n\n");
			static bool linking{};
			if (!linking) {
				linking = true;

				if (utils::io::read_file("neura/custom_scripts/compiled.gscc", &gscBuffer))
				{
					printf("Link custom script...\n");
					int errd{};
					auto res = test_hook.invoke<int>(ctx, gscBuffer.data(), &errd);
					printf("End link custom script: %d\n", res);
					linking = false;
					return res;
				}
				else {
					printf("bruh failed bad\n");
				}
			}
		}
		
		printf("test_stub 3\n");

		return test_hook.invoke<int>(ctx, obj, error);
	}
	*/

	struct custom_text_slot
	{
		const char* prefix;       // "MP/NEURA_STR1_"
		unsigned int id;
		std::string value;        // the extracted custom text
		std::string value_copy;   // kept alive for c_str() in the output hook
	};

	static std::array<custom_text_slot, 17> custom_text_slots = { {
		{ "MP/NEURA_TITLE_",	790, "", ""},
		{ "MP/NEURA_INFO_",		791, "", ""},
		{ "MP/NEURA_ADDITIONAL_",	792, "", ""},
		{ "MP/NEURA_STR1_",	787, "", ""},
		{ "MP/NEURA_STR2_",	794, "", ""},
		{ "MP/NEURA_STR3_",	795, "", ""},
		{ "MP/NEURA_STR4_",	796, "", ""},
		{ "MP/NEURA_STR5_",	797, "", ""},
		{ "MP/NEURA_STR6_",	830, "", ""},
		{ "MP/NEURA_STR7_",	831, "", ""},
		{ "MP/NEURA_STR8_",	832, "", ""},
		{ "MP/NEURA_STR9_",	833, "", ""},
		{ "MP/NEURA_STR10_",	834, "", ""},
		{ "MP/NEURA_STR11_",	835, "", ""},
		{ "MP/NEURA_STR12_",	836, "", ""},
		{ "MP/NEURA_STR13_",	837, "", ""},
		{ "MP/NEURA_STR14_",	838, "", ""}
	} };

	utils::hook::detour NetConstStrings_GetIndexPlusOneFromName_hook;
	bool NetConstStrings_GetIndexPlusOneFromName(int type, const char* string, unsigned int* outIndex)
	{
		bool res = NetConstStrings_GetIndexPlusOneFromName_hook.invoke<bool>(type, string, outIndex);
		if (res)
		{
			return res;
		}

		for (auto& slot : custom_text_slots)
		{
			if (strstr(string, slot.prefix))
			{
				size_t base_len = strlen(slot.prefix) + 1;
				slot.value = std::string(string + base_len, strlen(string) - base_len);

				// set the out index to our overrided string, and then return true
				*outIndex = slot.id;
				return true;
			}
		}

		return res;
	}

	utils::hook::detour NetConstStrings_GetNameFromIndexPlusOne_hook;
	bool NetConstStrings_GetNameFromIndexPlusOne(int type, const unsigned int index, const char** outName)
	{
		bool res = NetConstStrings_GetNameFromIndexPlusOne_hook.invoke<bool>(type, index, outName);

		if (res && (type == 7))
		{
			for (auto& slot : custom_text_slots)
			{
				if (index == slot.id)
				{
					slot.value_copy = slot.value;
					*outName = slot.value_copy.c_str();
					break;
				}
			}
		}

		return res;
	}

	std::unordered_map<std::string, uint64_t> cached_names;

	utils::hook::detour Scr_PeekXHashDvar_hook;
	uint64_t* Scr_PeekXHashDvar_stub(uint64_t* a1, __int64 scr_context, unsigned int index)
	{
		if (index < *(uint32_t*)(scr_context + 49812)) // 49732
		{
			auto v6 = *(uint64_t*)(scr_context + 49800) - 16LL * index; // gets the variable at the index (49720)
			char variable_type = *(char*)(v6 + 8);

			// 9 is dvar hash for IW9 (10 JUP, 11 JUP WZ MOBILE), the normal game logic
			if (variable_type == 10)
			{
				*a1 = *(uint64_t*)v6;
				return a1;
			}

			// CastString should be used, but we aren't doing lazy casting and expect only strings
			if (variable_type == 2)
			{
				// get string value easily
				auto dvar_name_raw = std::string(game::Scr_GetString((game::scrContext_t*)scr_context, 0)); // ok
				if (cached_names.contains(dvar_name_raw))
				{
					*a1 = cached_names[dvar_name_raw];
					return a1;
				}

				// convert it to hash, and then store in cache
				auto hash = game::iw9::hash_dvar(dvar_name_raw);
				printf("caching dvar -> hash for \"%s\" (%llx)\n", dvar_name_raw.data(), hash);
				cached_names.insert_or_assign(dvar_name_raw, hash);

				*a1 = hash;
				return a1;
			}
		}

		return Scr_PeekXHashDvar_hook.invoke<uint64_t*>(a1, scr_context, index);
	}

	class component final : public component_interface
	{
	public:
		component()
		{
			/*
			printf("patches::component\n");

			const auto version_dll = GetModuleHandleA("version.dll");
			if (!version_dll)
				return;

			const auto set_output_callback = reinterpret_cast<void(*)(void(*)(const char*))>(
				GetProcAddress(version_dll, "set_output_callback"));

			printf("montioring...\n");

			if (set_output_callback)
			{
				set_output_callback([](const char* msg)
				{
					static bool done = false;
					if (done)
						return;

					// skip past ANSI escape sequences to find the actual text
					const char* p = msg;
					std::string stripped;
					while (*p)
					{
						if (*p == '\x1b')
						{
							while (*p && *p != 'm') p++;
							if (*p) p++;
						}
						else
						{
							stripped += *p++;
						}
					}

					if (strstr(stripped.c_str(), "Found") && strstr(stripped.c_str(), "out of"))
					{
						printf("bruh\n");
						component_loader::find_signatures();
					}

					//if (identification::game::get_target_game().client_name == "iw9-mod"s && strstr(stripped.c_str(), "Created inline hooks for checksums"))
				});
			}
			*/
		}

		void find_signatures(memory::signature_store& batch) override
		{
			batch.add(SETUP_POINTER(GameMessageVA_Stub),
				"E8 ? ? ? ? 48 8B BC 24 ? ? ? ? 48 8B B4 24 ? ? ? ? 48 8B 9C 24 ? ? 00 00 83");

			batch.add(SETUP_POINTER(game::Core_strcpy_va),
				"E8 ? ? ? ? 48 8B BC 24 ? ? ? ? 48 8B B4 24 ? ? ? ? 48 8B 9C 24 ? ? 00 00 83",
				GRAB_CALL);

			// better for IW9 too
			batch.add(SETUP_POINTER(game::G_MainMP_ShutdownGame),
				"48 89 5C 24 10 48 89 6C 24 18 48 89 7C 24 20 41 56 48 83 EC ?? 0F ?? ?? B9 12 00 00 00");
		
			// Scr_LoadScript_JUP
			batch.add(SETUP_POINTER(game::Scr_LoadScript_JUP),
				"48 8B 56 30 41 B0 01 48 63 C7 48 8B CD 48 03 C0 48 8B 14 C2 E8",
				SETUP_MOD(add(21).rip()));

			batch.add(SETUP_POINTER(game::Scr_BeginLoadScripts),
				"48 89 5C 24 08 57 48 83 EC 20 48 8B D9 C6 81 ? ? ? ? 01 E8");

			batch.add(SETUP_POINTER(DB_GetRawBuffer_call), "E8 ? ? ? ? 48 8B 8D ? ? 00 00 33 D2 E8 ? ? ? ? 4C 8D ? ? 4C 8D");
			batch.add(SETUP_POINTER(game::DB_GetRawBuffer), "E8 ? ? ? ? 48 8B 8D ? ? 00 00 33 D2 E8 ? ? ? ? 4C 8D ? ? 4C 8D", GRAB_CALL);

			// from mw2 plz work
			batch.add(SETUP_POINTER(game::Scr_PeekXHashDvar), "48 8D ? ? ? 48 8B D3 E8 ? ? ? ? 48 8B D7 48 8B 08 48",
				SETUP_MOD(add(9).rip()));

			batch.add(SETUP_POINTER(game::Scr_GetString), "48 83 EC ? 44 8B C2 48 8B D1 48 ? ? ? ? E8 ? ? ? ? 8B 08 E8");
		}

		void post_unpack() override
		{
			static const auto& game_ = identification::game::get_target_game().client_name;

			// show iprintln messages in console
			utils::hook::call(GameMessageVA_Stub, make_game_message_stub_iw9);

			// fix settext
			NetConstStrings_GetIndexPlusOneFromName_hook.create(game::NetConstStrings_GetIndexPlusOneFromName, NetConstStrings_GetIndexPlusOneFromName); // return our hardcoded ID we override
			NetConstStrings_GetNameFromIndexPlusOne_hook.create(game::NetConstStrings_GetNameFromIndexPlusOne, NetConstStrings_GetNameFromIndexPlusOne); // return custom name for index

			scheduler::once([]
			{
				static auto version_str = identification::game::get_version(false);
				static auto version_str_full = identification::game::get_version(true);

				// create a simplified version dvar for script to read
				game::Dvar_RegisterString("build_version", version_str.c_str(), game::DVAR_NOFLAG, "");
				game::Dvar_RegisterString("build_version_full", version_str_full.c_str(), game::DVAR_NOFLAG, "");
			
			}, scheduler::main);

			// bruh
			if (game::Scr_PeekXHashDvar)
				Scr_PeekXHashDvar_hook.create(game::Scr_PeekXHashDvar, Scr_PeekXHashDvar_stub);

			// TODO
			/*
			// load scripts with uncompressed stack
			utils::hook::call(DB_GetRawBuffer_call, db_get_raw_buffer_stub_iw9);

			// Return custom or overrided scripts if found
			//db_find_x_asset_header_hook.create(0x3BB5220_b, db_find_x_asset_header_stub);

			// Free our scripts when the game ends
			g_main_mp_shutdowngame_hook.create(game::G_MainMP_ShutdownGame, g_main_mp_shutdowngame_stub);

			// Load our custom/overriding scripts (TODO multi version)
			//utils::hook::call(0x8215AD9_b, begin_load_scripts_stub);
			//utils::hook::call(0x8871D72_b, begin_load_scripts_stub);

			// t
			test_hook.create(0x30401F0_b, test_stub);

			// Force GSC checksums to be valid
			//utils::hook::call(game::select(0x1408F2E5D, 0x1400E2D22), server_script_checksum_stub);
			*/
		}
	};
}

REGISTER_COMPONENT(patches::component)
