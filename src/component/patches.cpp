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

	std::string gscBuffer{};

	// forward decl; full definition is below (only a pointer is needed here)
	struct GscObj23;

	// XAsset layout the engine expects for asset type 69 (GscObj/ScriptFile).
	// GetGscObj reads the pointer at header+0x10 and magic-checks it.
	struct GscObjAsset
	{
		uint64_t name;      // script name hash
		uint32_t len;       // gscobj buffer size
		GscObj23* buffer;   // offset 0x10 - engine reads this pointer
	};
	static_assert(offsetof(GscObjAsset, buffer) == 0x10);
	static_assert(sizeof(GscObjAsset) == 24);

	struct custom_gsc_script
	{
		std::string data;        // raw .gscc bytes (keeps buffer source alive; optional after copy)
		GscObjAsset* asset;      // synthetic header, allocated from `allocator`
	};
	static std::unordered_map<std::uint64_t, custom_gsc_script> custom_gsc_scripts; // key: name hash (63-bit masked)

	// Dedicated allocator for synthetic custom GSC headers. Kept separate from the
	// shared `allocator` so a link-cycle reset never disturbs other systems.
	static utils::memory::allocator custom_gsc_allocator;

	// Reset once per script-load cycle by link_forced_includes_stub.
	static bool gsc_injected = false;

	// Custom script region carved from the TAIL of the engine's reserved script
	// memory. Pages there are reserved-but-uncommitted at boot, so we commit them
	// ourselves. Any pointer inside [base, base+reserved) passes the VM's codepos
	// validator, which is why placing custom bytecode here is safe.
	static uint8_t* custom_region_base = nullptr;
	static uint8_t* custom_region_cursor = nullptr;
	constexpr size_t custom_region_size = 0x400000; // 4MB

	bool ensure_custom_region()
	{
		if (custom_region_base)
		{
			return true;
		}

		const auto base = *reinterpret_cast<uint64_t*>(0xF574FE8_b);
		const auto pages = *reinterpret_cast<uint32_t*>(0xF574FE0_b);
		if (base == 0 || pages == 0)
		{
			printf("gsc region: script memory not initialized (base=%p pages=%u)\n",
				reinterpret_cast<void*>(base), pages);
			return false;
		}

		const auto reserved = static_cast<uint64_t>(pages) << 16;
		const auto region_end = base + reserved;
		custom_region_base = reinterpret_cast<uint8_t*>(region_end - custom_region_size);

		if (!VirtualAlloc(custom_region_base, custom_region_size, MEM_COMMIT, PAGE_READWRITE))
		{
			const auto err = GetLastError();
			MEMORY_BASIC_INFORMATION mbi{};
			VirtualQuery(custom_region_base, &mbi, sizeof(mbi));
			printf("gsc region: VirtualAlloc(COMMIT) failed at %p err=%lu "
				"(State=0x%lx Protect=0x%lx AllocationBase=%p)\n",
				custom_region_base, err,
				mbi.State, mbi.Protect, mbi.AllocationBase);
			custom_region_base = nullptr;
			return false;
		}

		custom_region_cursor = custom_region_base;
		printf("gsc region: base=%p size=0x%zx (script mem base=%p reserved=0x%llx)\n",
			custom_region_base, custom_region_size,
			reinterpret_cast<void*>(base), reserved);
		return true;
	}

	utils::hook::detour db_find_x_asset_header_hook;
	game::RawFile_IW9_test* db_find_x_asset_header_stub(game::XAssetType type, uint64_t name, __int64 a3, int createDefault)
	{
		auto* asset_header = db_find_x_asset_header_hook.invoke<game::RawFile_IW9_test*>(
			type, name, a3, createDefault);

		if (type != 69)
		{
			return asset_header;
		}

		//printf("db_find_x_asset_header_stub: checking loaded script for %llu\n", name);

		// Serve any custom script we placed in the committed script-memory region.
		const auto masked = name & 0x7FFFFFFFFFFFFFFF;
		const auto custom_itr = custom_gsc_scripts.find(masked);
		if (custom_itr != custom_gsc_scripts.end())
		{
			return reinterpret_cast<game::RawFile_IW9_test*>(custom_itr->second.asset);
		}

		// Debug aid: when the game requests a type69 asset we don't have and the
		// stock lookup came back empty, print the masked hash so the user can learn
		// the include-hash the engine linker wants for their #using line.
		{
			auto* miss_asset = reinterpret_cast<GscObjAsset*>(asset_header);
			if (!miss_asset || !miss_asset->buffer)
			{
				printf("type69 miss: %llx\n", masked);
			}
		}

		// The script VM addresses bytecode via 32-bit codepos offsets relative to
		// the global script-memory region base. Any GscObj buffer that lives
		// OUTSIDE that region overflows/wraps those offsets and crashes with
		// assert 11097 when autoexec threads spawn. The stock buffer returned by
		// the original DB_FindXAssetHeader already lives inside script memory, so
		// we must overwrite the custom bytecode INTO that stock buffer in place
		// rather than hand back a buffer from our own heap.
		if ((name & 0x7FFFFFFFFFFFFFFF) == 0x31FCFD26E002B5AD)
		{
			printf("oh boy hi\n");

			auto* asset = reinterpret_cast<GscObjAsset*>(asset_header);
			if (!asset || !asset->buffer)
			{
				printf("gsc inject: stock asset/buffer is null, not injecting\n");
				return asset_header;
			}

			/*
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
			*/

			// copy the custom bytecode over the stock buffer only once per run
			if (!gsc_injected)
			{
				if (!utils::io::read_file("neura/31FCFD26E002B5AD.gscc",
					&gscBuffer))
				{
					printf("gsc inject: failed to read neura/31FCFD26E002B5AD.gscc\n");
					return asset_header;
				}

				printf("yay!\n");

				if (gscBuffer.size() <= asset->len)
				{
					// overwrite the stock buffer in place - the linker reads every
					// structural field from inside the buffer, and the header's len is
					// only used at fastfile stream time so it can stay the stock value
					std::memcpy(asset->buffer, gscBuffer.data(), gscBuffer.size());

					printf("gsc inject: overwrote stock buffer (len %u) with custom gsc (%zu bytes)\n",
						asset->len, gscBuffer.size());
				}
				else if (ensure_custom_region())
				{
					// Override does not fit the donor. Place it in our committed
					// region and repoint the stock header at it. asset->len is left
					// untouched (only used at stream time).
					custom_region_cursor = reinterpret_cast<uint8_t*>(
						(reinterpret_cast<uintptr_t>(custom_region_cursor) + 7) & ~uintptr_t(7));

					std::memcpy(custom_region_cursor, gscBuffer.data(), gscBuffer.size());
					asset->buffer = reinterpret_cast<GscObj23*>(custom_region_cursor);

					printf("gsc inject: override too large for donor, placed in region @ %p (%zu bytes)\n",
						custom_region_cursor, gscBuffer.size());

					custom_region_cursor += gscBuffer.size();
				}
				else
				{
					printf("gsc inject: custom gsc too large (%zu > %u), not injecting\n",
						gscBuffer.size(), asset->len);
					return asset_header;
				}

				// Place completely custom scripts into our committed region so their
				// bytecode also lives inside script memory (required by the VM codepos
				// validator). We never touch any asset->len here.
				const auto custom_dir = std::string("neura/custom_scripts");
				if (utils::io::directory_exists(custom_dir))
				{
					if (!ensure_custom_region())
					{
						printf("gsc inject: custom region unavailable, skipping all custom scripts\n");
					}
					else
					{
						const auto region_end = custom_region_base + custom_region_size;
						const auto custom_files = utils::io::list_files(custom_dir);

						std::error_code ec;
						for (const auto& entry : custom_files)
						{
							if (std::filesystem::is_directory(entry, ec))
							{
								continue;
							}

							if (entry.extension() != ".gscc")
							{
								continue;
							}

							const auto stem = entry.stem().string();
							if (stem.size() != 16 ||
								stem.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
							{
								continue;
							}

							std::uint64_t hash = 0;
							try
							{
								hash = std::stoull(stem, nullptr, 16);
							}
							catch (const std::exception&)
							{
								printf("custom gsc '%s' has an invalid hex stem, skipping\n", stem.data());
								continue;
							}

							std::string data;
							const auto file_path = entry.generic_string();
							if (!utils::io::read_file(file_path, &data))
							{
								printf("custom gsc '%s' failed to read, skipping\n", stem.data());
								continue;
							}

							// 8-byte align the cursor before placing this script.
							custom_region_cursor = reinterpret_cast<uint8_t*>(
								(reinterpret_cast<uintptr_t>(custom_region_cursor) + 7) & ~uintptr_t(7));

							if (custom_region_cursor + data.size() > region_end)
							{
								printf("custom gsc '%s' does not fit in region (%zu needed, %zu free), skipping\n",
									stem.data(), data.size(),
									static_cast<size_t>(region_end - custom_region_cursor));
								continue;
							}

							std::memcpy(custom_region_cursor, data.data(), data.size());

							auto* custom_asset = custom_gsc_allocator.allocate<GscObjAsset>();
							custom_asset->name = hash;
							custom_asset->len = static_cast<uint32_t>(data.size());
							custom_asset->buffer = reinterpret_cast<GscObj23*>(custom_region_cursor);

							const auto size = data.size();
							printf("custom gsc '%llx' placed in region (%zu bytes @ %p)\n",
								hash, size, custom_region_cursor);

							custom_gsc_scripts[hash & 0x7FFFFFFFFFFFFFFF] = { std::move(data), custom_asset };

							custom_region_cursor += size;
						}
					}
				}

				gsc_injected = true;
				printf("oh boy here we go\n");
			}

			return asset_header;
		}

		return asset_header;
	}

	// ScrLinker::LinkForcedIncludes runs once per script-load cycle (every map
	// load / map restart). Reset our custom state here so each cycle re-reads all
	// .gscc from disk - new script versions without a game restart.
	utils::hook::detour link_forced_includes_hook;
	__int64 link_forced_includes_stub(void* linker, bool errors_are_fatal)
	{
		gsc_injected = false;
		custom_gsc_scripts.clear();
		custom_gsc_allocator.clear();
		custom_region_cursor = custom_region_base; // ok if both null
		printf("gsc: link cycle begin, custom state reset\n");
		return link_forced_includes_hook.invoke<__int64>(linker, errors_are_fatal);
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

	utils::hook::detour db_get_raw_buffer_hook;
	void db_get_raw_buffer_stub_iw9(game::RawFile_IW9* rawfile, char* buf, __int64 size)
	{
		if (rawfile->len > 0 && rawfile->compressedLen == 0)
		{
			printf("db_get_raw_buffer_stub_iw9: returning uncompressed buffer for %llu (ret address: %p)\n", rawfile->name, (void*)_ReturnAddress());
			std::memset(buf, 0, size);
			std::memcpy(buf, rawfile->buffer, std::min(rawfile->len, size));
			return;
		}

		db_get_raw_buffer_hook.invoke<void>(rawfile, buf, size);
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

			//batch.add(SETUP_POINTER(DB_GetRawBuffer_call), "E8 ? ? ? ? 48 8B 8D ? ? 00 00 33 D2 E8 ? ? ? ? 4C 8D ? ? 4C 8D");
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
			// load scripts with uncompressed stack
			db_get_raw_buffer_hook.create(game::DB_GetRawBuffer, db_get_raw_buffer_stub_iw9);

			// Return custom or overrided scripts if found
			db_find_x_asset_header_hook.create(0x3BB5220_b, db_find_x_asset_header_stub);

			// Hot reload: reset custom GSC state at the start of every script-load
			// cycle so map (re)loads re-read all .gscc from disk (no game restart).
			link_forced_includes_hook.create(0x3040110_b, link_forced_includes_stub);

			// gscBuffer

			// Free our scripts when the game ends
			//g_main_mp_shutdowngame_hook.create(game::G_MainMP_ShutdownGame, g_main_mp_shutdowngame_stub);

			// Load our custom/overriding scripts (TODO multi version)
			//utils::hook::call(0x8215AD9_b, begin_load_scripts_stub);
			//utils::hook::call(0x8871D72_b, begin_load_scripts_stub);

			// t
			//test_hook.create(0x30401F0_b, test_stub);

			// Force GSC checksums to be valid
			//utils::hook::call(game::select(0x1408F2E5D, 0x1400E2D22), server_script_checksum_stub);
		}
	};
}

REGISTER_COMPONENT(patches::component)
