#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "command.hpp"
#include "scheduler.hpp"

#include "game/game.hpp"
#include <identification/game.hpp>

#include <utils/hook.hpp>

#include <intrin.h>
#include <share.h>
#include <tlhelp32.h>
#include <atomic>
#include <cwctype>
#include <ranges>
#include <shared_mutex>
#include <thread>

namespace usermaps
{
	namespace
	{
		utils::hook::detour create_file_w_hook;
		utils::hook::detour create_file_a_hook;
		utils::hook::detour get_file_attributes_w_hook;
		utils::hook::detour get_file_attributes_ex_w_hook;
		utils::hook::detour get_file_attributes_ex_a_hook;

		utils::hook::detour start_map_cmd_hook;

		void* fastfile_signed_gate{};
		void* zone_signature_required{};
		void* xpak_signature_check{};
		void* SV_CmdsMP_StartMapCmd{};

		void* set_map_and_game_type{};
		void* (*find_game_type)(std::uint64_t hash){};
		std::uint8_t (*current_game_mode)(){};
		utils::hook::detour set_map_and_game_type_hook;

		void* use_default_asset{};
		utils::hook::detour use_default_asset_hook;

		void* load_xasset{};
		std::uint64_t* xfile_bytes_read{};
		utils::hook::detour load_xasset_hook;
		FILE* db_trace{};

		void* preload_xasset{};
		utils::hook::detour preload_xasset_hook;

		void trace_asset(const char* path, const int* asset)
		{
			if (!db_trace)
			{
				db_trace = _fsopen("neura/db_trace.txt", "w", _SH_DENYNO);
			}

			if (db_trace)
			{
				fprintf(db_trace, "%s %d 0x%llX\n", path, *asset, *xfile_bytes_read);
				fflush(db_trace);
			}
		}

		void load_xasset_stub(const bool at_stream, void** header, const int* asset)
		{
			trace_asset("N", asset);
			load_xasset_hook.invoke<void>(at_stream, header, asset);
		}

		utils::hook::detour load_stream_hook;
		bool trace_streams{};
		int stream_lines{};

		bool load_stream_stub(const bool at_stream, void* ptr, const std::uint64_t size)
		{
			if (trace_streams && db_trace && stream_lines < 2000000)
			{
				++stream_lines;
				const auto ra = reinterpret_cast<std::uint64_t>(_ReturnAddress()) - reinterpret_cast<std::uint64_t>(GetModuleHandleA(nullptr));
				fprintf(db_trace, "S %d 0x%llX 0x%llX 0x%llX\n", at_stream, size, ra, *xfile_bytes_read);
			}

			return load_stream_hook.invoke<bool>(at_stream, ptr, size);
		}

		void preload_xasset_stub(const bool at_stream, void** header, const int* asset)
		{
			trace_asset("P", asset);
			trace_streams = *asset == 47;
			preload_xasset_hook.invoke<void>(at_stream, header, asset);
			trace_streams = false;
			if (db_trace) fflush(db_trace);
		}

		utils::hook::detour com_error_hook;

		void com_error_stub(const int level, const char* message, void* args)
		{
			const auto base = reinterpret_cast<std::uint64_t>(GetModuleHandleA(nullptr));
			void* frames[24]{};
			const auto count = RtlCaptureStackBackTrace(0, 24, frames, nullptr);

			std::string stack;
			for (auto i = 0u; i < count; ++i)
			{
				const auto address = reinterpret_cast<std::uint64_t>(frames[i]);
				stack += std::format(" 0x{:X}", address >= base && address < base + 0x20000000 ? address - base : address);
			}

			printf("[com_error] level %d '%s' stack%s\n", level, message ? message : "", stack.data());
			if (db_trace)
			{
				fprintf(db_trace, "E %d '%s' stack%s\n", level, message ? message : "", stack.data());
				fflush(db_trace);
			}

			com_error_hook.invoke<void>(level, message, args);
		}

		void* com_error_sat{};
		utils::hook::detour com_error_sat_hook;

		void com_error_sat_stub(const int code, const char* format, ...)
		{
			char message[0x1000]{};
			va_list args;
			va_start(args, format);
			vsnprintf(message, sizeof(message), format, args);
			va_end(args);

			const auto base = reinterpret_cast<std::uint64_t>(GetModuleHandleA(nullptr));
			void* frames[24]{};
			const auto count = RtlCaptureStackBackTrace(0, 24, frames, nullptr);

			std::string stack;
			for (auto i = 0u; i < count; ++i)
			{
				const auto address = reinterpret_cast<std::uint64_t>(frames[i]);
				stack += std::format(" 0x{:X}", address >= base && address < base + 0x20000000 ? address - base : address);
			}

			printf("[com_error] code 0x%X '%s' stack%s\n", code, message, stack.data());
			com_error_sat_hook.invoke<void>(code, "%s", message);
		}

		FILE* diag_file{};
		std::mutex diag_mutex;
		std::atomic<DWORD> main_tid{};
		std::atomic<int> main_ticks{};
		std::atomic<int> diag_seq{};

		void diag_log(const std::string& line)
		{
			std::lock_guard lock(diag_mutex);
			printf("%s\n", line.data());
			if (!diag_file)
			{
				diag_file = _fsopen("neura/diag.txt", "w", _SH_DENYNO);
			}
			if (diag_file)
			{
				fprintf(diag_file, "%s\n", line.data());
				fflush(diag_file);
			}
		}

		std::size_t walk_thread_stack(const HANDLE thread, std::uint64_t* frames, const std::size_t max_frames)
		{
			CONTEXT ctx{};
			ctx.ContextFlags = CONTEXT_FULL;
			if (!GetThreadContext(thread, &ctx))
			{
				return 0;
			}

			volatile std::size_t count{};
			__try
			{
				while (count < max_frames && ctx.Rip)
				{
					const auto ip = ctx.Rip;
					frames[count] = ip;
					count = count + 1;

					DWORD64 img_base{};
					const auto rt_fn = RtlLookupFunctionEntry(ip, &img_base, nullptr);
					if (rt_fn)
					{
						void* handler_data{};
						DWORD64 establisher{};
						RtlVirtualUnwind(UNW_FLAG_NHANDLER, img_base, ip, rt_fn, &ctx, &handler_data, &establisher, nullptr);
					}
					else
					{
						ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
						ctx.Rsp += 8;
					}
				}
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
			}

			return count;
		}

		void dump_thread_stacks(const char* tag)
		{
			const auto base = reinterpret_cast<std::uint64_t>(GetModuleHandleA(nullptr));
			const auto pid = GetCurrentProcessId();
			const auto self_tid = GetCurrentThreadId();
			const auto mtid = main_tid.load();

			IO_COUNTERS io{};
			GetProcessIoCounters(GetCurrentProcess(), &io);
			diag_log(std::format("[diag] === stacks ({}) main_ticks={} read={} ===", tag, main_ticks.load(), io.ReadTransferCount));

			const auto snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
			if (snap == INVALID_HANDLE_VALUE)
			{
				return;
			}

			THREADENTRY32 te{};
			te.dwSize = sizeof(te);
			if (Thread32First(snap, &te))
			{
				do
				{
					if (te.th32OwnerProcessID != pid || te.th32ThreadID == self_tid)
					{
						continue;
					}

					const auto h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
					if (!h)
					{
						continue;
					}

					FILETIME ct{}, et{}, kt{}, ut{};
					std::uint64_t cpu_ms{};
					if (GetThreadTimes(h, &ct, &et, &kt, &ut))
					{
						ULARGE_INTEGER ku{}, uu{};
						ku.LowPart = kt.dwLowDateTime; ku.HighPart = kt.dwHighDateTime;
						uu.LowPart = ut.dwLowDateTime; uu.HighPart = ut.dwHighDateTime;
						cpu_ms = (ku.QuadPart + uu.QuadPart) / 10000;
					}

					// no allocation while the thread is suspended, it can own the heap lock
					std::array<std::uint64_t, 40> frames{};
					std::size_t frame_count{};
					if (SuspendThread(h) != static_cast<DWORD>(-1))
					{
						frame_count = walk_thread_stack(h, frames.data(), frames.size());
						ResumeThread(h);
					}
					CloseHandle(h);

					std::string frames_str;
					bool has_game_frame = false;
					for (std::size_t f = 0; f < frame_count; ++f)
					{
						const auto in_game = frames[f] >= base && frames[f] < base + 0x28000000;
						has_game_frame |= in_game;
						frames_str += in_game ? std::format(" 0x{:X}", frames[f] - base) : std::format(" ext:0x{:X}", frames[f]);
					}

					if (has_game_frame || te.th32ThreadID == mtid)
					{
						const char* role = te.th32ThreadID == mtid ? "MAIN" : "TH";
						diag_log(std::format("[diag] {} tid={} cpu={}ms stack:{}", role, te.th32ThreadID, cpu_ms, frames_str));
					}
				} while (Thread32Next(snap, &te));
			}

			CloseHandle(snap);
		}

		void schedule_diag_watchdog()
		{
			const auto seq = ++diag_seq;
			std::thread([seq]
			{
				for (const int sec : {12, 15, 20, 30, 45})
				{
					std::this_thread::sleep_for(std::chrono::seconds(sec));
					if (diag_seq.load() != seq)
					{
						return;
					}
					dump_thread_stacks("watchdog");
				}
			}).detach();
		}

		std::string map_override;
		std::string map_before_override;
		std::string map_reselected_from;
		std::string game_type_override;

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
			{
				const auto fname = to_lower(std::filesystem::path(file_name).filename().wstring());
				printf("[usermaps] open '%ls' from '%ls'\n", fname.data(), target.data());
				if (fname.ends_with(L".ff"))
				{
					schedule_diag_watchdog();
				}
				return create_file_w_hook.invoke<HANDLE>(target.data(), access, share_mode, security, disposition, flags, template_file);
			}
			case redirect_result::hidden:
				SetLastError(ERROR_FILE_NOT_FOUND);
				return INVALID_HANDLE_VALUE;
			default:
				return create_file_w_hook.invoke<HANDLE>(file_name, access, share_mode, security, disposition, flags, template_file);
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

			return create_file_a_hook.invoke<HANDLE>(file_name, access, share_mode, security, disposition, flags, template_file);
		}

		DWORD WINAPI get_file_attributes_w_stub(const LPCWSTR file_name)
		{
			std::wstring target;
			switch (find_redirect(file_name, target))
			{
			case redirect_result::redirected:
				return get_file_attributes_w_hook.invoke<DWORD>(target.data());
			case redirect_result::hidden:
				SetLastError(ERROR_FILE_NOT_FOUND);
				return INVALID_FILE_ATTRIBUTES;
			default:
				return get_file_attributes_w_hook.invoke<DWORD>(file_name);
			}
		}

		BOOL WINAPI get_file_attributes_ex_w_stub(const LPCWSTR file_name, const GET_FILEEX_INFO_LEVELS level, const LPVOID info)
		{
			std::wstring target;
			switch (find_redirect(file_name, target))
			{
			case redirect_result::redirected:
				return get_file_attributes_ex_w_hook.invoke<BOOL>(target.data(), level, info);
			case redirect_result::hidden:
				SetLastError(ERROR_FILE_NOT_FOUND);
				return FALSE;
			default:
				return get_file_attributes_ex_w_hook.invoke<BOOL>(file_name, level, info);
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

			return get_file_attributes_ex_a_hook.invoke<BOOL>(file_name, level, info);
		}

		void allow_unsigned_fastfiles()
		{
			if (!fastfile_signed_gate)
			{
				printf("[fastfiles] signed gate not found, unsigned fastfiles stay disabled\n");
				return;
			}

			const auto jump = static_cast<std::uint8_t*>(fastfile_signed_gate);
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
			if (!zone_signature_required)
			{
				return;
			}

			const auto jump = static_cast<std::uint8_t*>(zone_signature_required);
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
			if (!xpak_signature_check)
			{
				printf("[xpak] signature check not found, unsigned xpaks stay disabled\n");
				return;
			}

			const auto jump = static_cast<std::uint8_t*>(xpak_signature_check);
			if (jump[0] != 0x75)
			{
				printf("[xpak] signature check has unexpected byte 0x%02X\n", jump[0]);
				return;
			}

			utils::hook::set<std::uint8_t>(jump, 0xEB);
			printf("[xpak] unsigned xpaks enabled\n");
		}

		bool is_t10()
		{
			static const auto& game_ = identification::game::get_target_game().client_name;
			return game_ == "t10-mod"s;
		}

		bool is_sat()
		{
			static const auto& game_ = identification::game::get_target_game().client_name;
			return game_ == "sat-mod"s;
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
			if (is_t10() || is_sat())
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

		void start_map_cmd_stub(const char* map, const char* game_type, const std::uint64_t a3, const std::uint64_t a4,
			const std::uint64_t a5, const std::uint64_t a6, const std::uint64_t a7, const std::uint64_t a8,
			const std::uint64_t a9, const std::uint64_t is_map_preloaded, const std::uint64_t a11, const std::uint64_t a12)
		{
			if (!map_override.empty() && map_override != map)
			{
				printf("[map] starting '%s' instead of '%s'\n", map_override.data(), map);
				map = map_override.data();
			}

			if (!game_type_override.empty())
			{
				game_type = game_type_override.data();
			}

			start_map_cmd_hook.invoke<void>(map, game_type, a3, a4, a5, a6, a7, a8, a9, is_map_preloaded, a11, a12);
		}

		// T10 takes 10 arguments after the game type, SAT takes 11
		template <typename... Args>
		void start_map_cmd_stub_t10(const char* map, std::uint64_t game_type, Args... args)
		{
			if (!map_override.empty() && map_override != map)
			{
				printf("[map] starting '%s' instead of '%s'\n", map_override.data(), map);
				map = map_override.data();
			}

			// T10 passes the game type as the asset name hash of its gametype table entry
			if (!game_type_override.empty())
			{
				game_type = game::iw9::hash_asset(game_type_override);
			}

			start_map_cmd_hook.invoke<void>(map, game_type, args...);
		}

		using u64 = std::uint64_t;
		constexpr auto* start_map_cmd_t10 = &start_map_cmd_stub_t10<u64, u64, u64, u64, u64, u64, u64, u64, u64, u64>;
		constexpr auto* start_map_cmd_sat = &start_map_cmd_stub_t10<u64, u64, u64, u64, u64, u64, u64, u64, u64, u64, u64>;

		void set_map_and_game_type_stub(const char* map, const std::uint64_t game_type)
		{
			printf("[diag] set map '%s' game type %016llX mode %u entry %p\n", map ? map : "(null)", game_type,
				current_game_mode ? current_game_mode() : 0xFF, find_game_type ? find_game_type(game_type) : nullptr);
			set_map_and_game_type_hook.invoke<void>(map, game_type);
		}

		void use_default_asset_stub(void* entry, const int type, const std::uint64_t name_hash, const char* name, const bool name_is_script_string)
		{
			if (type == 193)
			{
				const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress()) - reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
				printf("[diag] default gfxumbratome: caller +0x%llX hash %016llX name %p\n",
					static_cast<unsigned long long>(caller), name_hash, name);
			}

			use_default_asset_hook.invoke<void>(entry, type, name_hash, name, name_is_script_string);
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
				// another loader can own the command buffer, so set the dvar directly where the setter is known
				if (auto* dvar = lobby_map_dvar(); dvar && game::Dvar_SetStringFromSource_IW9)
				{
					game::Dvar_SetStringFromSource_IW9(dvar, map.data(), 0);
					return;
				}

				command::execute("set ui_mapname " + map);
			}, scheduler::main);
		}

		void keep_lobby_map()
		{
			if (map_override.empty() || !game::Com_FrontEnd_IsInFrontEnd || !game::Com_FrontEnd_IsInFrontEnd())
			{
				return;
			}

			const auto current = lobby_map();
			if (current == map_override)
			{
				map_reselected_from.clear();
				return;
			}

			if (current.empty() || current == map_reselected_from)
			{
				return;
			}

			printf("[map] lobby map changed to '%s', selecting '%s' again\n", current.data(), map_override.data());
			map_reselected_from = current;
			select_lobby_map(map_override);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			static const auto& game_ = identification::game::get_target_game().client_name;
			if (game_ == "t10-mod"s || game_ == "sat-mod"s)
			{
				batch.add(SETUP_POINTER(fastfile_signed_gate),
					"48 83 EC 28 48 8B 81 B0 00 00 00 4C 8B D1 44 0F B6 40 70 45 84 C0 74",
					SETUP_MOD(add(22)));

				batch.add(SETUP_POINTER(xpak_signature_check),
					"84 C0 75 ? 48 8D 95 ? ? ? ? 48 8D 8D ? ? ? ? E8 ? ? ? ? 84 C0 0F 84",
					SETUP_MOD(add(2)));

				batch.add(SETUP_POINTER(SV_CmdsMP_StartMapCmd),
					"41 8B F0 48 8B DA 48 8B F9 33 D2 41 B8 B8 00 00 00 48 8D 4C 24 20 45 8B F1 E8",
					SETUP_MOD(sub(0x21)));

				batch.add(SETUP_POINTER(set_map_and_game_type),
					"48 8B DA 48 8B F9 4C 8B C1 BA 40 00 00 00 48 8D 0D ? ? ? ? E8 ? ? ? ? 80 3F 00 74",
					SETUP_MOD(sub(10)));

				batch.add(SETUP_POINTER(find_game_type),
					"40 53 48 83 EC 20 48 8B D9 E8 ? ? ? ? 4C 8B CB 45 33 C0 B2 01 48 8B C8 48 83 C4 20 5B E9",
					SETUP_MOD(add(10).rip()));

				batch.add(SETUP_POINTER(current_game_mode),
					"48 8B D9 E8 ? ? ? ? 3C 01 75 ? 48 B8 FF FF FF FF FF FF FF 7F",
					SETUP_MOD(add(4).rip()));
			}

			if (game_ == "sat-mod"s)
			{
				batch.add(SETUP_POINTER(com_error_sat),
					"48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 53 57 B8 48 10 00 00 E8 ? ? ? ? 48 2B E0 8B F9 33 C9 E8");

				batch.add(SETUP_POINTER(zone_signature_required),
					"41 38 B7 ? ? ? ? 0F 85 ? ? ? ? 49 8B CE C7 44 24 38 01 00 00 00",
					SETUP_MOD(add(7)));

				batch.add(SETUP_POINTER(game::DB_LoadFastfiles_T10),
					"41 8B F0 44 89 44 24 20 44 8B E2 4C 8B F9 E8 ? ? ? ? E8 ? ? ? ? 8B 05",
					SETUP_MOD(sub(0x2C)));
				return;
			}

			if (game_ == "t10-mod"s)
			{
				// T10 rejects a zone unless its own TAFA or a patch file's TAFA verified (DEV ERROR 0xA330E056)
				batch.add(SETUP_POINTER(zone_signature_required),
					"44 38 B6 ? ? ? ? 75 ? 49 8B CC C7 44 24 38 01 00 00 00",
					SETUP_MOD(add(7)));

				batch.add(SETUP_POINTER(game::DB_LoadFastfiles_T10),
					"41 8B D8 44 8B E2 89 5C 24 20 4C 8B F9 E8 ? ? ? ? E8 ? ? ? ? B9 01 00 00 00 33 C0 F0 0F B1 0D",
					SETUP_MOD(sub(0x30)));

				batch.add(SETUP_POINTER(use_default_asset),
					"48 63 EA 4C 8B F9 8B CD 4C 89 44 24 38 49 8B D9 49 8B F8 45 33 F6 E8",
					SETUP_MOD(sub(0x22)));
				return;
			}

			if (game_ != "jup-mod"s)
			{
				return;
			}

			batch.add(SETUP_POINTER(fastfile_signed_gate),
				"48 83 EC 28 48 8B 81 B0 00 00 00 4C 8B D1 44 0F B6 40 44 45 84 C0 74",
				SETUP_MOD(add(22)));

			batch.add(SETUP_POINTER(xpak_signature_check),
				"84 C0 75 ? 48 8D 95 ? ? ? ? 48 8D 8D ? ? ? ? E8 ? ? ? ? 84 C0 0F 84",
				SETUP_MOD(add(2)));

			batch.add(SETUP_POINTER(game::DB_LoadFastfiles),
				"48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 81 EC F0 01 00 00 48 8B 05 ? ? ? ? 48 33 C4 "
				"48 89 84 24 E0 01 00 00 45 8B E8 44 8B F2 4C 8B F9");

			batch.add(SETUP_POINTER(SV_CmdsMP_StartMapCmd),
				"41 8B F0 48 8B FA 48 8B D9 33 D2 41 B8 E4 00 00 00 48 8D 4C 24 20 45 8B F1 E8",
				SETUP_MOD(sub(0x21)));

			batch.add(SETUP_POINTER(load_xasset),
				"41 8B 00 85 C0 0F 84 ? ? ? ? 83 F8 01 0F 84 ? ? ? ? 83 F8 02 0F 84 ? ? ? ? 83 F8 03 0F 84");

			batch.add(SETUP_POINTER(xfile_bytes_read),
				"48 89 5C 24 08 57 48 83 EC 20 48 8B F9 48 8B DA 48 8B CA E8 ? ? ? ? 48 8B 0D ? ? ? ? 4C 8B C3 48 8B D7 "
				"83 B9 80 07 00 00 00 74 ? E8 ? ? ? ? 48 01 1D",
				SETUP_MOD(add(54).rip()));

			batch.add(SETUP_POINTER(preload_xasset),
				"48 83 EC 20 48 8B DA 84 C9 74 ? 41 B8 10 00 00 00 B1 01 E8 ? ? ? ? 84 C0 74 ? 48 8D 53 08 4C 8B C3 33 C9 "
				"48 83 C4 20 5B E9",
				SETUP_MOD(add(43).rip()));
		}

		void post_unpack() override
		{
			static const auto& game_ = identification::game::get_target_game().client_name;
			if (game_ != "jup-mod"s && game_ != "t10-mod"s && game_ != "sat-mod"s)
			{
				return;
			}

			index_usermaps();

			const utils::nt::library kernel_base("kernelbase.dll");
			create_file_w_hook.create(kernel_base.get_proc<void*>("CreateFileW"), &create_file_w_stub);
			create_file_a_hook.create(kernel_base.get_proc<void*>("CreateFileA"), &create_file_a_stub);
			get_file_attributes_w_hook.create(kernel_base.get_proc<void*>("GetFileAttributesW"), &get_file_attributes_w_stub);
			get_file_attributes_ex_w_hook.create(kernel_base.get_proc<void*>("GetFileAttributesExW"), &get_file_attributes_ex_w_stub);
			get_file_attributes_ex_a_hook.create(kernel_base.get_proc<void*>("GetFileAttributesExA"), &get_file_attributes_ex_a_stub);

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

			if (SV_CmdsMP_StartMapCmd)
			{
				if (is_t10() || is_sat())
				{
					start_map_cmd_hook.create(SV_CmdsMP_StartMapCmd, is_sat() ? reinterpret_cast<void*>(start_map_cmd_sat) : reinterpret_cast<void*>(start_map_cmd_t10));
					if (set_map_and_game_type)
					{
						set_map_and_game_type_hook.create(set_map_and_game_type, &set_map_and_game_type_stub);
					}

					if (use_default_asset)
					{
						use_default_asset_hook.create(use_default_asset, &use_default_asset_stub);
					}
				}
				else
				{
					start_map_cmd_hook.create(SV_CmdsMP_StartMapCmd, &start_map_cmd_stub);
				}
			}

			scheduler::loop([]
			{
				main_tid = GetCurrentThreadId();
				++main_ticks;
				keep_lobby_map();
			}, scheduler::main, 1000ms);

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
					map_reselected_from.clear();
					game_type_override.clear();
					printf("[map] override off\n");
					return;
				}

				index_usermaps();

				if (map_override.empty())
				{
					map_before_override = lobby_map();
				}

				map_override = map;
				map_reselected_from.clear();
				game_type_override = game::Cmd_Argc() > 2 ? game::Cmd_Argv(2) : "";
				select_lobby_map(map_override);
				printf("[map] lobby map '%s' selected, wait for the lobby to load it, then start the match\n", map_override.data());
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

			if (com_error_sat)
			{
				com_error_sat_hook.create(com_error_sat, &com_error_sat_stub);
			}

			if (game_ != "jup-mod"s)
			{
				return;
			}

			const auto com_error = reinterpret_cast<std::uint8_t*>(GetModuleHandleA(nullptr)) + 0x3BFA600;
			if ((com_error[0] == 0x40 && com_error[1] == 0x53 && com_error[2] == 0x55) || (com_error[0] == 0x53 && com_error[1] == 0x55 && com_error[2] == 0x41))
			{
				com_error_hook.create(com_error, &com_error_stub);
				printf("[com_error] trace on\n");
			}
			else
			{
				printf("[com_error] bytes %02X %02X %02X, trace off\n", com_error[0], com_error[1], com_error[2]);
			}

			if (load_xasset && xfile_bytes_read)
			{
				load_xasset_hook.create(load_xasset, &load_xasset_stub);
				printf("[db_trace] on\n");
			}

			if (preload_xasset && xfile_bytes_read && preload_xasset != load_xasset)
			{
				preload_xasset_hook.create(preload_xasset, &preload_xasset_stub);
				const auto load_stream = reinterpret_cast<std::uint8_t*>(GetModuleHandleA(nullptr)) + 0x3BDD940;
				printf("[db_trace] load_stream bytes %02X %02X %02X %02X\n", load_stream[0], load_stream[1], load_stream[2], load_stream[3]);
				if ((load_stream[0] == 0x40 && load_stream[1] == 0x53) || (load_stream[0] == 0x53 && load_stream[1] == 0x48))
				{
					load_stream_hook.create(load_stream, &load_stream_stub);
				}
				printf("[db_trace] preload on\n");
			}
			else
			{
				printf("[db_trace] signatures not found\n");
			}

			command::add("diag", []
			{
				dump_thread_stacks("cmd");
			});
		}
	};
}

REGISTER_COMPONENT(usermaps::component)
