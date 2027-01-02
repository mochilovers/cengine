#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "command.hpp"
#include "launch.hpp"
#include "scheduler.hpp"

#include "game/game.hpp"

#include <utils/hook.hpp>
#include <utils/string.hpp>

#include <cwctype>
#include <ranges>
#include <shared_mutex>

namespace usermaps
{
	namespace
	{
		struct
		{
			utils::hook::detour create_file_w;
			utils::hook::detour create_file_a;
			utils::hook::detour get_attributes_w;
			utils::hook::detour get_attributes_ex_w;
			utils::hook::detour get_attributes_ex_a;
		} file_hooks;

		utils::hook::detour start_map_cmd_hook;
		utils::hook::detour dvar_set_variant_hook;
		void* dvar_set_variant = nullptr;

		std::string map_override;
		std::string map_before_override;
		std::string game_type_override;

		constexpr auto lobby_settle_time = 20;
		int lobby_settle_ticks = 0;
		int match_start_id = 0;

		std::shared_mutex usermaps_mutex;
		std::unordered_map<std::wstring, std::filesystem::path> usermap_files;
		std::unordered_set<std::wstring> hidden_files;

		std::wstring to_lower(std::wstring text)
		{
			std::ranges::transform(text, text.begin(), [](const wchar_t c)
			{
				return static_cast<wchar_t>(std::towlower(c));
			});

			return text;
		}

		bool is_zone_file(const std::wstring& extension)
		{
			static const std::unordered_set<std::wstring> extensions
			{
				L".ff", L".fp", L".xpak", L".xsub", L".sabl", L".sabs",
			};

			return extensions.contains(extension);
		}

		void index_usermaps()
		{
			std::unordered_map<std::wstring, std::filesystem::path> files;
			std::unordered_set<std::wstring> hidden;

			std::error_code ec;
			const auto root = std::filesystem::current_path(ec) / "usermaps";
			if (std::filesystem::is_directory(root, ec))
			{
				for (const auto& map : std::filesystem::directory_iterator(root, ec))
				{
					if (!map.is_directory(ec))
					{
						continue;
					}

					for (const auto& file : std::filesystem::directory_iterator(map.path(), ec))
					{
						const auto name = to_lower(file.path().filename().wstring());
						if (!file.is_regular_file(ec) || !is_zone_file(to_lower(file.path().extension().wstring())))
						{
							continue;
						}

						if (files.contains(name))
						{
							printf("[usermaps] '%ls' is in more than one map folder, using '%ls'\n", name.data(),
								files[name].parent_path().filename().wstring().data());
							continue;
						}

						files[name] = file.path();
					}
				}
			}

			for (const auto& name : files | std::views::keys)
			{
				if (!name.ends_with(L".ff"))
				{
					continue;
				}

				auto patch = name;
				patch.back() = L'p';
				if (!files.contains(patch))
				{
					hidden.insert(patch);
				}
			}

			std::unique_lock lock(usermaps_mutex);
			usermap_files = std::move(files);
			hidden_files = std::move(hidden);

			printf("[usermaps] %zu files indexed, %zu stock patch files hidden\n", usermap_files.size(), hidden_files.size());
		}

		enum class redirect_result
		{
			none,
			redirected,
			hidden,
		};

		std::optional<std::filesystem::path> find_region_fallback(const std::wstring& name)
		{
			if (!name.ends_with(L".ff") || name.size() < 4 || name[2] != L'_' || name.starts_with(L"ww_")
				|| !std::iswalpha(name[0]) || !std::iswalpha(name[1]))
			{
				return {};
			}

			const auto level = name.substr(3);
			if (!usermap_files.contains(level))
			{
				return {};
			}

			if (const auto file = usermap_files.find(L"ww_" + level); file != usermap_files.end())
			{
				return file->second;
			}

			return {};
		}

		redirect_result find_redirect(const wchar_t* path, std::wstring& target)
		{
			if (!path)
			{
				return redirect_result::none;
			}

			const auto name = to_lower(std::filesystem::path(path).filename().wstring());
			std::shared_lock lock(usermaps_mutex);

			if (const auto file = usermap_files.find(name); file != usermap_files.end())
			{
				target = file->second.wstring();
				return to_lower(target) == to_lower(path) ? redirect_result::none : redirect_result::redirected;
			}

			if (const auto fallback = find_region_fallback(name))
			{
				target = fallback->wstring();
				return redirect_result::redirected;
			}

			if (hidden_files.contains(name))
			{
				return redirect_result::hidden;
			}

			return redirect_result::none;
		}

		HANDLE WINAPI create_file_w_stub(const LPCWSTR file_name, const DWORD access, const DWORD share_mode,
			const LPSECURITY_ATTRIBUTES security, const DWORD disposition, const DWORD flags, const HANDLE template_file)
		{
			std::wstring target;
			switch (find_redirect(file_name, target))
			{
			case redirect_result::redirected:
				printf("[usermaps] open '%ls' from '%ls'\n", to_lower(std::filesystem::path(file_name).filename().wstring()).data(),
					target.data());
				return file_hooks.create_file_w.invoke<HANDLE>(target.data(), access, share_mode, security, disposition, flags, template_file);
			case redirect_result::hidden:
				SetLastError(ERROR_FILE_NOT_FOUND);
				return INVALID_HANDLE_VALUE;
			default:
				return file_hooks.create_file_w.invoke<HANDLE>(file_name, access, share_mode, security, disposition, flags, template_file);
			}
		}

		HANDLE WINAPI create_file_a_stub(const LPCSTR file_name, const DWORD access, const DWORD share_mode,
			const LPSECURITY_ATTRIBUTES security, const DWORD disposition, const DWORD flags, const HANDLE template_file)
		{
			if (file_name)
			{
				const auto wide_name = std::filesystem::path(file_name).wstring();
				std::wstring target;
				if (find_redirect(wide_name.data(), target) != redirect_result::none)
				{
					return create_file_w_stub(wide_name.data(), access, share_mode, security, disposition, flags, template_file);
				}
			}

			return file_hooks.create_file_a.invoke<HANDLE>(file_name, access, share_mode, security, disposition, flags, template_file);
		}

		DWORD WINAPI get_file_attributes_w_stub(const LPCWSTR file_name)
		{
			std::wstring target;
			switch (find_redirect(file_name, target))
			{
			case redirect_result::redirected:
				return file_hooks.get_attributes_w.invoke<DWORD>(target.data());
			case redirect_result::hidden:
				SetLastError(ERROR_FILE_NOT_FOUND);
				return INVALID_FILE_ATTRIBUTES;
			default:
				return file_hooks.get_attributes_w.invoke<DWORD>(file_name);
			}
		}

		BOOL WINAPI get_file_attributes_ex_w_stub(const LPCWSTR file_name, const GET_FILEEX_INFO_LEVELS level, const LPVOID info)
		{
			std::wstring target;
			switch (find_redirect(file_name, target))
			{
			case redirect_result::redirected:
				return file_hooks.get_attributes_ex_w.invoke<BOOL>(target.data(), level, info);
			case redirect_result::hidden:
				SetLastError(ERROR_FILE_NOT_FOUND);
				return FALSE;
			default:
				return file_hooks.get_attributes_ex_w.invoke<BOOL>(file_name, level, info);
			}
		}

		BOOL WINAPI get_file_attributes_ex_a_stub(const LPCSTR file_name, const GET_FILEEX_INFO_LEVELS level, const LPVOID info)
		{
			if (file_name)
			{
				const auto wide_name = std::filesystem::path(file_name).wstring();
				std::wstring target;
				if (find_redirect(wide_name.data(), target) != redirect_result::none)
				{
					return get_file_attributes_ex_w_stub(wide_name.data(), level, info);
				}
			}

			return file_hooks.get_attributes_ex_a.invoke<BOOL>(file_name, level, info);
		}

		void allow_unsigned_fastfiles()
		{
			auto* jump = game::DB_FastfileSignedGate;
			if (!jump)
			{
				printf("[fastfiles] signed gate not found, unsigned fastfiles stay disabled\n");
				return;
			}

			if (jump[0] != 0x74)
			{
				printf("[fastfiles] signed gate has unexpected byte 0x%02X\n", jump[0]);
				return;
			}

			utils::hook::nop(jump, 2);
			printf("[fastfiles] unsigned fastfiles enabled\n");
		}

		void allow_unsigned_zones()
		{
			auto* jump = game::DB_ZoneSignatureRequired;
			if (!jump)
			{
				return;
			}

			if (jump[0] == 0x75)
			{
				utils::hook::set<std::uint8_t>(jump, 0xEB);
			}
			else if (jump[0] == 0x0F && jump[1] == 0x85)
			{
				// nop + jmp rel32 keeps the displacement of jnz rel32 in place
				utils::hook::set<std::uint16_t>(jump, 0xE990);
			}
			else
			{
				printf("[fastfiles] zone signature check has unexpected byte 0x%02X\n", jump[0]);
				return;
			}

			printf("[fastfiles] unsigned zones enabled\n");
		}

		void allow_unsigned_xpaks()
		{
			auto* jump = game::DB_XPakSignatureCheck;
			if (!jump)
			{
				printf("[xpak] signature check not found, unsigned xpaks stay disabled\n");
				return;
			}

			if (jump[0] != 0x75)
			{
				printf("[xpak] signature check has unexpected byte 0x%02X\n", jump[0]);
				return;
			}

			utils::hook::set<std::uint8_t>(jump, 0xEB);
			printf("[xpak] unsigned xpaks enabled\n");
		}

		void load_zone_t10(const char* name)
		{
			if (!game::DB_LoadFastfiles_T10)
			{
				printf("[fastfiles] DB_LoadFastfiles not found\n");
				return;
			}

			game::XZoneInfo_T10 info{};
			info.name = name;
			info.allocFlags = 1;
			info.unknown1C = 0xFFFF;

			printf("[fastfiles] loading '%s'\n", name);
			game::DB_LoadFastfiles_T10(&info, 1, 2);
		}

		void load_zone(const char* name)
		{
			if (game::is_t10() || game::is_sat())
			{
				load_zone_t10(name);
				return;
			}

			if (!game::DB_LoadFastfiles)
			{
				printf("[fastfiles] DB_LoadFastfiles not found\n");
				return;
			}

			game::XZoneInfo info{};
			info.name = name;
			info.allocFlags = 1;
			info.unknown14 = 0xFFFF;

			printf("[fastfiles] loading '%s'\n", name);
			game::DB_LoadFastfiles(&info, 1, 2);
		}

		const char* apply_map_override(const char* map)
		{
			if (map_override.empty() || map_override == map)
			{
				return map;
			}

			printf("[map] starting '%s' instead of '%s'\n", map_override.data(), map);
			return map_override.data();
		}

		void start_map_cmd_stub(const char* map, const char* game_type, const std::uint64_t a3, const std::uint64_t a4,
			const std::uint64_t a5, const std::uint64_t a6, const std::uint64_t a7, const std::uint64_t a8,
			const std::uint64_t a9, const std::uint64_t is_map_preloaded, const std::uint64_t a11, const std::uint64_t a12)
		{
			if (!game_type_override.empty())
			{
				game_type = game_type_override.data();
			}

			start_map_cmd_hook.invoke<void>(apply_map_override(map), game_type, a3, a4, a5, a6, a7, a8, a9, is_map_preloaded, a11, a12);
		}

		// T10 and SAT pass the game type as the asset name hash of its gametype table entry
		template <typename... Args>
		void start_map_cmd_stub_hashed(const char* map, std::uint64_t game_type, Args... args)
		{
			if (!game_type_override.empty())
			{
				game_type = game::iw9::hash_asset(game_type_override);
			}

			start_map_cmd_hook.invoke<void>(apply_map_override(map), game_type, args...);
		}

		template <std::size_t... I>
		void* hashed_start_map_stub(std::index_sequence<I...>)
		{
			return reinterpret_cast<void*>(&start_map_cmd_stub_hashed<decltype(I, std::uint64_t{})...>);
		}

		void* start_map_cmd_detour()
		{
			if (game::is_sat())
			{
				return hashed_start_map_stub(std::make_index_sequence<11>{});
			}

			if (game::is_t10())
			{
				return hashed_start_map_stub(std::make_index_sequence<10>{});
			}

			return reinterpret_cast<void*>(&start_map_cmd_stub);
		}

		void create_file_hooks()
		{
			const utils::nt::library kernel_base("kernelbase.dll");
			file_hooks.create_file_w.create(kernel_base.get_proc<void*>("CreateFileW"), &create_file_w_stub);
			file_hooks.create_file_a.create(kernel_base.get_proc<void*>("CreateFileA"), &create_file_a_stub);
			file_hooks.get_attributes_w.create(kernel_base.get_proc<void*>("GetFileAttributesW"), &get_file_attributes_w_stub);
			file_hooks.get_attributes_ex_w.create(kernel_base.get_proc<void*>("GetFileAttributesExW"), &get_file_attributes_ex_w_stub);
			file_hooks.get_attributes_ex_a.create(kernel_base.get_proc<void*>("GetFileAttributesExA"), &get_file_attributes_ex_a_stub);
		}

		game::dvar_t_IW9* lobby_map_dvar()
		{
			return game::Dvar_FindVarByName_IW9 ? game::Dvar_FindVarByName_IW9(game::iw9::hash_dvar("ui_mapname")) : nullptr;
		}

		std::string lobby_map()
		{
			const auto* dvar = lobby_map_dvar();
			return dvar && dvar->current.string ? dvar->current.string : "";
		}

		void select_lobby_map(const std::string& map)
		{
			scheduler::once([map]
			{
				if (auto* dvar = lobby_map_dvar(); dvar && game::Dvar_SetStringFromSource_IW9)
				{
					game::Dvar_SetStringFromSource_IW9(dvar, map.data(), 0);
					return;
				}

				command::execute("set ui_mapname " + map);
			}, scheduler::main);
		}

		bool is_usermap(const std::string& map)
		{
			std::shared_lock lock(usermaps_mutex);
			return usermap_files.contains(to_lower(utils::string::convert(map)) + L".ff");
		}

		void dvar_set_variant_stub(game::dvar_t_IW9* dvar, game::DvarValue* value, const int source)
		{
			static const auto ui_mapname = game::iw9::hash_dvar("ui_mapname");
			if (!dvar || dvar->hash != ui_mapname || map_override.empty() || !value->string || map_override == value->string)
			{
				dvar_set_variant_hook.invoke<void>(dvar, value, source);
				return;
			}

			auto lobby_value = *value;
			if (map_before_override == value->string)
			{
				lobby_value.string = map_override.data();
			}

			dvar_set_variant_hook.invoke<void>(dvar, &lobby_value, source);
		}

		void override_lobby_map(const std::string& map, const std::string& game_type)
		{
			if (map_override.empty())
			{
				map_before_override = lobby_map();
			}

			map_override = map;
			lobby_settle_ticks = lobby_settle_time;
			game_type_override = game_type;
			select_lobby_map(map_override);
		}

		bool map_exists(const std::string& map)
		{
			std::error_code ec;
			return is_usermap(map) || std::filesystem::is_regular_file("cod24/" + map + ".ff", ec);
		}

		bool is_lobby_host()
		{
			const auto* party = game::Lobby_GetPartyData_T10();
			return party->party_systemActive && party->inParty && party->areWeHost && !party->partyId;
		}

		void request_match_start(const std::string& map)
		{
			auto* party = game::Lobby_GetPartyData_T10();
			game::PartyHost_RequestStartMatch_T10(party, true);
			printf("[map] start of '%s' %s\n", map.data(), party->gameStartRequested ? "requested" : "refused by the lobby");
		}

		void start_match_when_loaded(const std::string& map)
		{
			const auto id = ++match_start_id;
			scheduler::schedule([map, id, ticks = 0, loaded_ticks = 0]() mutable
			{
				if (id != match_start_id || !game::Com_FrontEnd_IsInFrontEnd())
				{
					return scheduler::cond_end;
				}

				if (!is_lobby_host())
				{
					printf("[map] the private match lobby closed, '%s' does not start\n", map.data());
					return scheduler::cond_end;
				}

				const auto loaded = lobby_map() == map && game::Com_FastFile_IsMapPreloaded_T10(map.data());
				loaded_ticks = loaded ? loaded_ticks + 1 : 0;
				if (loaded_ticks == 8)
				{
					request_match_start(map);
					return scheduler::cond_end;
				}

				if (++ticks == 480)
				{
					printf("[map] '%s' did not load in the lobby, lobby map '%s'\n", map.data(), lobby_map().data());
					return scheduler::cond_end;
				}

				return scheduler::cond_continue;
			}, scheduler::main, 250ms);
		}

		void start_map(const std::string& map, const std::string& game_type)
		{
			if (!game::Lobby_GetPartyData_T10 || !game::PartyHost_RequestStartMatch_T10 || !game::Com_FastFile_IsMapPreloaded_T10)
			{
				printf("[map] the map command is not available in this game\n");
				return;
			}

			index_usermaps();
			if (!map_exists(map))
			{
				printf("[map] map '%s' does not exist\n", map.data());
				return;
			}

			if (!game::Com_FrontEnd_IsInFrontEnd() || !is_lobby_host())
			{
				printf("[map] open a private match lobby first\n");
				return;
			}

			override_lobby_map(map, game_type);
			if (!game_type.empty() && !launch::select_game_type(game_type))
			{
				printf("[map] the lobby did not accept game type '%s'\n", game_type.data());
			}

			printf("[map] '%s' starts when the lobby has loaded it, game type '%s'\n", map.data(), launch::active_game_type());
			start_match_when_loaded(map);
		}

		void follow_lobby_map()
		{
			if (!game::Com_FrontEnd_IsInFrontEnd || !game::Com_FrontEnd_IsInFrontEnd())
			{
				lobby_settle_ticks = lobby_settle_time;
				return;
			}

			const auto settling = lobby_settle_ticks > 0;
			if (settling)
			{
				--lobby_settle_ticks;
			}

			const auto current = lobby_map();
			const auto custom = is_usermap(current);
			if (current.empty() || current == map_override || (map_override.empty() && !custom))
			{
				return;
			}

			if (settling && !map_override.empty())
			{
				printf("[map] lobby reset to '%s', selecting '%s' again\n", current.data(), map_override.data());
				select_lobby_map(map_override);
				return;
			}

			printf("[map] '%s' picked in the lobby\n", current.data());
			map_override = custom ? current : "";
			game_type_override.clear();
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			if (game::is_t10() || game::is_sat())
			{
				batch.add(SETUP_POINTER(game::DB_FastfileSignedGate),
					"48 83 EC 28 48 8B 81 B0 00 00 00 4C 8B D1 44 0F B6 40 70 45 84 C0 74",
					SETUP_MOD(add(22)));

				batch.add(SETUP_POINTER(game::DB_XPakSignatureCheck),
					"84 C0 75 ? 48 8D 95 ? ? ? ? 48 8D 8D ? ? ? ? E8 ? ? ? ? 84 C0 0F 84",
					SETUP_MOD(add(2)));

				batch.add(SETUP_POINTER(game::SV_CmdsMP_StartMapCmd),
					"41 8B F0 48 8B DA 48 8B F9 33 D2 41 B8 B8 00 00 00 48 8D 4C 24 20 45 8B F1 E8",
					SETUP_MOD(sub(0x21)));
			}

			if (game::is_sat())
			{
				batch.add(SETUP_POINTER(game::DB_ZoneSignatureRequired),
					"41 38 B7 ? ? ? ? 0F 85 ? ? ? ? 49 8B CE C7 44 24 38 01 00 00 00",
					SETUP_MOD(add(7)));

				batch.add(SETUP_POINTER(game::DB_LoadFastfiles_T10),
					"41 8B F0 44 89 44 24 20 44 8B E2 4C 8B F9 E8 ? ? ? ? E8 ? ? ? ? 8B 05",
					SETUP_MOD(sub(0x2C)));
				return;
			}

			if (game::is_t10())
			{
				// T10 rejects a zone unless its own TAFA or a patch file's TAFA verified (DEV ERROR 0xA330E056)
				batch.add(SETUP_POINTER(game::DB_ZoneSignatureRequired),
					"44 38 B6 ? ? ? ? 75 ? 49 8B CC C7 44 24 38 01 00 00 00",
					SETUP_MOD(add(7)));

				if (game::is_t10())
				{
					batch.add(SETUP_POINTER(game::Lobby_GetPartyData_T10),
						"80 3D ? ? ? ? 00 74 ? 80 3D ? ? ? ? 00 74 ? 48 8D 05 ? ? ? ? C3 E9",
						SETUP_MOD(add(27).rip()));

					batch.add(SETUP_POINTER(game::PartyHost_RequestStartMatch_T10),
						"48 89 5C 24 08 57 48 83 EC 20 0F B6 FA 48 8B D9 E8 ? ? ? ? 84 C0 74 5B 48 8B CB E8 ? ? ? ? 84 C0 74 4F 48 8B CB E8 ? ? ? ? 84 C0 74 43 48 8B CB E8 ? ? ? ? 84 C0 74 37 8B 83 A4 44 00 00 48 8D 54 24 40 83 E0 9F C6 83 AD 44 00 00 01 83 C8 04 C7 83 00 44 00 00 00 00 00 00");

					batch.add(SETUP_POINTER(game::Com_FastFile_IsMapPreloaded_T10),
						"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B F1 48 8D 3D ? ? ? ? 33 DB 48 8D 2D ? ? ? ? 66 0F 1F 84 00 00 00 00 00 0F B6 07 48 69 C8 B0 01 00 00 48 03 CD E8 ? ? ? ? 84 C0 0F 84 ? ? ? ?");
				}

				batch.add(SETUP_POINTER(dvar_set_variant),
					"48 89 5C 24 18 55 56 57 48 83 EC 40 C5 F8 10 41 18 C5 F8 10 0A 0F B6 69 15");

				batch.add(SETUP_POINTER(game::DB_LoadFastfiles_T10),
					"41 8B D8 44 8B E2 89 5C 24 20 4C 8B F9 E8 ? ? ? ? E8 ? ? ? ? B9 01 00 00 00 33 C0 F0 0F B1 0D",
					SETUP_MOD(sub(0x30)));
				return;
			}

			if (!game::is_jup())
			{
				return;
			}

			batch.add(SETUP_POINTER(game::DB_FastfileSignedGate),
				"48 83 EC 28 48 8B 81 B0 00 00 00 4C 8B D1 44 0F B6 40 44 45 84 C0 74",
				SETUP_MOD(add(22)));

			batch.add(SETUP_POINTER(game::DB_XPakSignatureCheck),
				"84 C0 75 ? 48 8D 95 ? ? ? ? 48 8D 8D ? ? ? ? E8 ? ? ? ? 84 C0 0F 84",
				SETUP_MOD(add(2)));

			batch.add(SETUP_POINTER(game::DB_LoadFastfiles),
				"48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 81 EC F0 01 00 00 48 8B 05 ? ? ? ? 48 33 C4 "
				"48 89 84 24 E0 01 00 00 45 8B E8 44 8B F2 4C 8B F9");

			batch.add(SETUP_POINTER(game::SV_CmdsMP_StartMapCmd),
				"41 8B F0 48 8B FA 48 8B D9 33 D2 41 B8 E4 00 00 00 48 8D 4C 24 20 45 8B F1 E8",
				SETUP_MOD(sub(0x21)));
		}

		void post_unpack() override
		{
			if (!game::is_jup() && !game::is_t10() && !game::is_sat())
			{
				return;
			}

			index_usermaps();
			create_file_hooks();

			allow_unsigned_fastfiles();
			allow_unsigned_zones();
			allow_unsigned_xpaks();

			command::add("usermaps_refresh", []
			{
				index_usermaps();
			});

			command::add("usermaps_list", []
			{
				std::shared_lock lock(usermaps_mutex);
				for (const auto& [name, path] : usermap_files)
				{
					printf("[usermaps] %ls -> %ls\n", name.data(), path.wstring().data());
				}

				for (const auto& name : hidden_files)
				{
					printf("[usermaps] %ls hidden\n", name.data());
				}
			});

			if (game::SV_CmdsMP_StartMapCmd)
			{
				start_map_cmd_hook.create(game::SV_CmdsMP_StartMapCmd, start_map_cmd_detour());
			}

			if (dvar_set_variant)
			{
				dvar_set_variant_hook.create(dvar_set_variant, dvar_set_variant_stub);
			}

			scheduler::loop(follow_lobby_map, scheduler::main, 250ms);

			command::add("usermap", []
			{
				if (game::Cmd_Argc() < 2)
				{
					printf("usage: usermap <map> [gametype], usermap off\n");
					printf("[map] override: '%s' '%s', lobby map '%s'\n", map_override.data(), game_type_override.data(), lobby_map().data());
					return;
				}

				const std::string map = game::Cmd_Argv(1);
				if (map == "off")
				{
					if (!map_override.empty() && !map_before_override.empty())
					{
						select_lobby_map(map_before_override);
					}

					map_override.clear();
					game_type_override.clear();
					printf("[map] override off\n");
					return;
				}

				index_usermaps();

				override_lobby_map(map, game::Cmd_Argc() > 2 ? game::Cmd_Argv(2) : "");
				printf("[map] lobby map '%s' selected, wait for the lobby to load it, then start the match\n", map_override.data());
			});

			command::add("map", []
			{
				if (game::Cmd_Argc() < 2)
				{
					printf("usage: map <map> [gametype]\n");
					return;
				}

				const std::string map = utils::string::to_lower(game::Cmd_Argv(1));
				const std::string game_type = game::Cmd_Argc() > 2 ? game::Cmd_Argv(2) : "";
				scheduler::once([map, game_type]
				{
					start_map(map, game_type);
				}, scheduler::main);
			});

			command::add("loadzone", []
			{
				if (game::Cmd_Argc() < 2)
				{
					printf("usage: loadzone <zone>\n");
					return;
				}

				load_zone(game::Cmd_Argv(1));
			});
		}
	};
}

REGISTER_COMPONENT(usermaps::component)
