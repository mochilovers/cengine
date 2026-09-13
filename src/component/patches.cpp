#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "patches.hpp"

#include "scheduler.hpp"
#include "asset_port.hpp"
#include "gsc_builtins.hpp"

#include "game/game.hpp"
#include <identification/game.hpp>

#include <utils/hook.hpp>
#include <utils/memory.hpp>
#include <utils/string.hpp>
#include <utils/io.hpp>
#include <utils/nt.hpp>

#include <resource.hpp>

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

	struct GscObj23 
	{
		uint8_t magic[8];
		uint64_t name;
		uint16_t flags;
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

	struct GscImport
	{
		uint64_t name;
		uint64_t name_space;
		uint16_t num_address;
		uint8_t param_count;
		uint8_t flags;
		// uint32_t addresses[num_address] follows, so the table stride is per entry
	};
	static_assert(sizeof(GscImport) == 24);

	struct GscExport
	{
		uint64_t name;
		uint64_t name_space;
		uint64_t full_name_space;
		uint64_t unk18;
		uint32_t cseg_offset;
		uint8_t param_count;
		uint8_t flags;
		uint16_t pad;
	};
	static_assert(sizeof(GscExport) == 40);
	static_assert(offsetof(GscExport, cseg_offset) == 32);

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
		std::string data; 
		GscObjAsset* asset; 
		std::string name;
	};
	static std::unordered_map<std::uint64_t, custom_gsc_script> custom_gsc_scripts; // key: name hash (63-bit masked)
	static std::unordered_map<std::uint64_t, const GscObjAsset*> engine_gsc_scripts;

	static utils::memory::allocator custom_gsc_allocator;

	static uint8_t* custom_region_base = nullptr;
	static uint8_t* custom_region_cursor = nullptr;
	constexpr size_t custom_region_size = 0x400000; // 4MB

	static std::uint32_t* gsc_script_memory_pages = nullptr; // dword_F574FE0
	static std::uint64_t* gsc_script_memory_base = nullptr;  // qword_F574FE8

	bool ensure_custom_region()
	{
		if (custom_region_base)
		{
			return true;
		}

		if (!gsc_script_memory_base || !gsc_script_memory_pages)
		{
			printf("gsc region: script memory globals not resolved (sig scan failed)\n");
			return false;
		}

		const auto base = *gsc_script_memory_base;   // qword_F574FE8
		const auto pages = *gsc_script_memory_pages; // dword_F574FE0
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

	constexpr uint64_t gscc_magic = 0x00000A0D4353478Bull;

	bool extract_resource(int id, const std::string& out_path)
	{
		const auto self = utils::nt::library::get_by_address(reinterpret_cast<void*>(&extract_resource));
		auto* const mod = self.get_handle();

		auto* const res = FindResourceA(mod, MAKEINTRESOURCEA(id), reinterpret_cast<LPCSTR>(RT_RCDATA));
		if (!res)
		{
			printf("gsc: embedded resource %d not found\n", id);
			return false;
		}

		const auto res_size = SizeofResource(mod, res);
		if (res_size == 0)
		{
			printf("gsc: embedded resource %d is empty\n", id);
			return false;
		}

		std::error_code ec;
		if (std::filesystem::exists(out_path, ec) &&
			std::filesystem::file_size(out_path, ec) == res_size && !ec)
		{
			return true;
		}

		auto* const handle = LoadResource(mod, res);
		if (!handle)
		{
			printf("gsc: failed to load embedded resource %d\n", id);
			return false;
		}

		auto* const ptr = LockResource(handle);
		if (!ptr)
		{
			printf("gsc: failed to lock embedded resource %d\n", id);
			return false;
		}

		if (!utils::io::write_file(out_path, std::string(static_cast<const char*>(ptr), res_size)))
		{
			printf("gsc: failed to write %s\n", out_path.data());
			return false;
		}

		printf("gsc: extracted %s (%u bytes)\n", out_path.data(), res_size);
		return true;
	}

	bool ensure_acts_tools()
	{
		static bool ok_once = false;
		if (ok_once)
		{
			return true;
		}

		utils::io::create_directory("neura/tools");

		if (extract_resource(RES_ACTS_EXE, "neura/tools/acts.exe") &&
			extract_resource(RES_ACTS_COMMON_DLL, "neura/tools/acts-common.dll"))
		{
			ok_once = true;
			return true;
		}

		//printf("gsc: acts tools unavailable - place acts.exe + acts-common.dll in cicada\\tools "
		//	"(https://github.com/ate47/atian-cod-tools)\n");
		return false;
	}

	// run acts gscc synchronously, capture stdout+stderr, return exit code (or -1 on spawn failure)
	int run_acts_compile(const std::string& source_abs, const std::string& out_abs_no_ext,
		const std::string& asset_name, std::string& output)
	{
		std::error_code ec;
		const auto acts_abs = std::filesystem::absolute("neura/tools/acts.exe", ec).string();
		const auto tools_dir = std::filesystem::absolute("neura/tools", ec).string();

		std::string cmd = "\"" + acts_abs + "\" gscc \"" + source_abs + "\" -o \"" +
			out_abs_no_ext + "\" -g mwiii --name \"" + asset_name + "\"";

		SECURITY_ATTRIBUTES sa{};
		sa.nLength = sizeof(sa);
		sa.bInheritHandle = TRUE;
		sa.lpSecurityDescriptor = nullptr;

		HANDLE read_pipe = nullptr;
		HANDLE write_pipe = nullptr;
		if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0))
		{
			printf("gsc: CreatePipe failed (%lu)\n", GetLastError());
			return -1;
		}
		// parent's read end must not be inherited by the child
		SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

		STARTUPINFOA startup{};
		startup.cb = sizeof(startup);
		startup.dwFlags = STARTF_USESTDHANDLES;
		startup.hStdOutput = write_pipe;
		startup.hStdError = write_pipe;
		startup.hStdInput = nullptr;

		PROCESS_INFORMATION proc_info{};

		std::string cmd_mutable = cmd; // CreateProcessA needs a writable buffer
		const BOOL spawned = CreateProcessA(nullptr, cmd_mutable.data(), nullptr, nullptr, TRUE,
			CREATE_NO_WINDOW, nullptr, tools_dir.c_str(), &startup, &proc_info);

		if (!spawned)
		{
			printf("gsc: CreateProcessA failed for acts (%lu)\n", GetLastError());
			CloseHandle(read_pipe);
			CloseHandle(write_pipe);
			return -1;
		}

		// parent doesn't write; close the write end so ReadFile sees EOF at child exit
		CloseHandle(write_pipe);

		char buf[4096];
		DWORD read = 0;
		while (ReadFile(read_pipe, buf, sizeof(buf), &read, nullptr) && read > 0)
		{
			output.append(buf, read);
		}
		CloseHandle(read_pipe);

		int exit_code = -1;
		if (WaitForSingleObject(proc_info.hProcess, 30000) == WAIT_TIMEOUT)
		{
			printf("gsc: acts compile timed out, terminating\n");
			TerminateProcess(proc_info.hProcess, 1);
			exit_code = -1;
		}
		else
		{
			DWORD code = 0;
			if (GetExitCodeProcess(proc_info.hProcess, &code))
			{
				exit_code = static_cast<int>(code);
			}
		}

		CloseHandle(proc_info.hProcess);
		CloseHandle(proc_info.hThread);
		return exit_code;
	}

	void place_custom_gsc(std::string data, const std::string& display_name)
	{
		if (data.size() < 0x60 ||
			*reinterpret_cast<const uint64_t*>(data.data()) != gscc_magic)
		{
			printf("custom gsc '%s' is not a compiled jup gscc (bad magic), skipping\n",
				display_name.data());
			return;
		}

		const auto hash = *reinterpret_cast<const uint64_t*>(data.data() + 8);

		const auto region_end = custom_region_base + custom_region_size;

		custom_region_cursor = reinterpret_cast<uint8_t*>(
			(reinterpret_cast<uintptr_t>(custom_region_cursor) + 7) & ~uintptr_t(7));

		if (custom_region_cursor + data.size() > region_end)
		{
			printf("custom gsc '%s' does not fit in region (%zu needed, %zu free), skipping\n",
				display_name.data(), data.size(),
				static_cast<size_t>(region_end - custom_region_cursor));
			return;
		}

		std::memcpy(custom_region_cursor, data.data(), data.size());

		auto* custom_asset = custom_gsc_allocator.allocate<GscObjAsset>();
		custom_asset->name = hash;
		custom_asset->len = static_cast<uint32_t>(data.size());
		custom_asset->buffer = reinterpret_cast<GscObj23*>(custom_region_cursor);

		const auto size = data.size();
		printf("custom gsc '%s' -> %llx placed in region (%zu bytes @ %p)\n",
			display_name.data(), hash, size, custom_region_cursor);

		custom_gsc_scripts[hash & 0x7FFFFFFFFFFFFFFF] = { std::move(data), custom_asset, display_name };

		custom_region_cursor += size;
	}

	struct gsc_compile_job
	{
		std::string stem;
		std::string source_abs;
		std::string cache_path;
		std::string cache_no_ext;
		bool needs_compile = false;
		int exit_code = 0;
		std::string acts_output;
	};

	bool gscc_cache_is_stale(const std::filesystem::path& source, const std::filesystem::path& cache)
	{
		std::error_code ec;
		if (!std::filesystem::exists(cache, ec))
		{
			return true;
		}

		const auto source_time = std::filesystem::last_write_time(source, ec);
		const auto cache_time = std::filesystem::last_write_time(cache, ec);
		return ec || source_time > cache_time;
	}

	void run_compile_jobs(std::vector<gsc_compile_job>& jobs)
	{
		std::vector<gsc_compile_job*> pending;
		for (auto& job : jobs)
		{
			if (job.needs_compile)
			{
				pending.push_back(&job);
			}
		}

		if (pending.empty())
		{
			return;
		}

		if (!ensure_acts_tools())
		{
			for (auto* job : pending)
			{
				printf("gsc: skipping %s.gsc (acts tools unavailable)\n", job->stem.data());
				job->exit_code = -1;
			}
			return;
		}

		printf("gsc: compiling %zu script(s)\n", pending.size());

		const auto worker_count = std::min<size_t>(pending.size(),
			std::max<unsigned>(1, std::thread::hardware_concurrency()));

		std::atomic<size_t> next_index = 0;
		std::vector<std::thread> workers;
		for (size_t i = 0; i < worker_count; ++i)
		{
			workers.emplace_back([&]
			{
				while (true)
				{
					const auto index = next_index.fetch_add(1);
					if (index >= pending.size())
					{
						return;
					}

					auto* job = pending[index];
					printf("gsc: compiling %s.gsc\n", job->stem.data());
					job->exit_code = run_acts_compile(job->source_abs, job->cache_no_ext,
						"custom_scripts/" + job->stem + ".gsc", job->acts_output);
				}
			});
		}

		for (auto& worker : workers)
		{
			worker.join();
		}
	}

	void load_custom_gsc_scripts()
	{
		if (!ensure_custom_region())
		{
			printf("gsc: custom region unavailable, skipping all custom scripts\n");
			return;
		}

		const auto custom_dir = std::string("neura/custom_scripts");
		if (!utils::io::directory_exists(custom_dir))
		{
			return;
		}

		const auto compiled_dir = std::string("neura/custom_scripts/compiled");
		utils::io::create_directory(compiled_dir);

		const auto custom_files = utils::io::list_files(custom_dir);

		std::error_code ec;
		std::unordered_set<std::string> precompiled_stems;
		for (const auto& entry : custom_files)
		{
			if (!std::filesystem::is_directory(entry, ec) && entry.extension() == ".gscc")
			{
				precompiled_stems.insert(utils::string::to_lower(entry.stem().string()));
			}
		}

		std::vector<gsc_compile_job> jobs;
		for (const auto& entry : custom_files)
		{
			if (std::filesystem::is_directory(entry, ec))
			{
				continue;
			}

			const auto ext = entry.extension();
			const auto filename = entry.filename().string();
			if (filename.starts_with("_nocomp_"))
			{
				continue;
			}

			if (ext == ".gscc")
			{
				std::string data;
				if (!utils::io::read_file(entry.generic_string(), &data))
				{
					printf("custom gsc '%s' failed to read, skipping\n", entry.stem().string().data());
					continue;
				}

				place_custom_gsc(std::move(data), entry.stem().string());
				continue;
			}

			if (ext != ".gsc")
			{
				continue;
			}

			const auto stem = utils::string::to_lower(entry.stem().string());
			if (precompiled_stems.contains(stem))
			{
				printf("gsc: %s.gsc skipped, precompiled %s.gscc present\n", stem.data(), stem.data());
				continue;
			}

			gsc_compile_job job;
			job.stem = stem;
			job.source_abs = std::filesystem::absolute(entry, ec).string();
			job.cache_path = compiled_dir + "/" + stem + ".gscc";
			job.cache_no_ext = std::filesystem::absolute(std::filesystem::path(compiled_dir) / stem, ec).string();
			job.needs_compile = gscc_cache_is_stale(entry, job.cache_path);
			jobs.push_back(std::move(job));
		}

		run_compile_jobs(jobs);

		for (auto& job : jobs)
		{
			for (const auto& line : utils::string::split(job.acts_output, '\n'))
			{
				if (line.empty()) continue;
				if (line.find("Atian tools") != std::string::npos) continue;
				if (line.find("Can't use updater") != std::string::npos) continue;
				printf("acts: %s\n", line.data());
			}

			std::error_code cec;
			if (job.exit_code != 0 || !std::filesystem::exists(job.cache_path, cec))
			{
				printf("gsc: compile FAILED for %s.gsc\n", job.stem.data());
				std::filesystem::remove(job.cache_path, cec);
				continue;
			}

			std::string data;
			if (!utils::io::read_file(job.cache_path, &data))
			{
				printf("custom gsc '%s' failed to read compiled output, skipping\n", job.stem.data());
				continue;
			}

			place_custom_gsc(std::move(data), job.stem);
		}
	}

	bool probing_gsc_includes = false;

	constexpr auto ASSET_TYPE_GSCOBJ = static_cast<game::XAssetType>(69);

	GscObjAsset* find_gsc_obj(const std::uint64_t name)
	{
		const auto header = game::DB_FindXAssetHeader_IW9(ASSET_TYPE_GSCOBJ, name, 0);
		return reinterpret_cast<GscObjAsset*>(header.scriptfile);
	}

	constexpr uint8_t gsc_import_resolved = 0x10;
	constexpr uint8_t gsc_import_full_namespace = 0x20;
	constexpr uint8_t gsc_import_kind_method = 5;
	constexpr uint8_t gsc_export_any_param_count = 0x40;
	constexpr uint16_t gsc_obj_force_link = 0x2;

	bool is_script_import(const uint8_t kind)
	{
		return kind >= 1 && kind <= 7;
	}

	bool is_builtin_import(const uint8_t kind)
	{
		return kind >= 8 && kind <= 0xB;
	}

	std::unordered_set<uint64_t> custom_gsc_export_names;

	void rebuild_custom_gsc_export_names()
	{
		custom_gsc_export_names.clear();

		for (const auto& [masked_hash, script] : custom_gsc_scripts)
		{
			const auto* obj = script.asset->buffer;
			if (obj->export_offset + obj->export_count * sizeof(GscExport) > script.asset->len)
			{
				printf("gsc: custom script %llx has bogus export table, its exports are unchecked\n",
					script.asset->name);
				continue;
			}

			const auto* exports = reinterpret_cast<const GscExport*>(
				reinterpret_cast<const uint8_t*>(obj) + obj->export_offset);

			for (uint16_t i = 0; i < obj->export_count; ++i)
			{
				custom_gsc_export_names.insert(exports[i].name);
			}
		}
	}

	std::vector<const GscObj23*> gsc_include_objs(const GscObj23* obj)
	{
		const auto* names = reinterpret_cast<const uint64_t*>(
			reinterpret_cast<const uint8_t*>(obj) + obj->include_table);

		std::vector<const GscObj23*> objs;
		objs.reserve(obj->includes_count);

		for (uint16_t i = 0; i < obj->includes_count; ++i)
		{
			const auto* dep = find_gsc_obj(names[i] & 0x7FFFFFFFFFFFFFFF);
			if (dep && dep->buffer)
			{
				objs.push_back(dep->buffer);
			}
		}

		return objs;
	}

	bool gsc_obj_exports_import(const GscObj23* obj, const GscImport& import)
	{
		const auto* exports = reinterpret_cast<const GscExport*>(
			reinterpret_cast<const uint8_t*>(obj) + obj->export_offset);

		const auto full_namespace = (import.flags & gsc_import_full_namespace) != 0;
		const auto is_method = (import.flags & 0xF) == gsc_import_kind_method;

		for (uint16_t i = 0; i < obj->export_count; ++i)
		{
			const auto& entry = exports[i];
			if (entry.name != import.name)
			{
				continue;
			}

			const auto name_space = full_namespace ? entry.full_name_space : entry.name_space;
			if (name_space != import.name_space)
			{
				continue;
			}

			if (is_method || entry.param_count >= import.param_count ||
				(entry.flags & gsc_export_any_param_count))
			{
				return true;
			}
		}

		return false;
	}

	bool resolve_script_import(const GscObj23* obj, const std::vector<const GscObj23*>& includes,
		const GscImport& import)
	{
		if (gsc_obj_exports_import(obj, import))
		{
			return true;
		}

		for (const auto* include : includes)
		{
			if (gsc_obj_exports_import(include, import))
			{
				return true;
			}
		}

		return false;
	}

	struct gsc_import_report
	{
		uint32_t unresolved;
		uint32_t builtins;
	};

	// mirrors ScrLinker::ObjResolveCalls - the engine throws its error text away and
	// only reports DEV ERROR 12502, so we reproduce the resolve to name the culprit.
	gsc_import_report verify_gsc_imports(const GscObjAsset& asset)
	{
		gsc_import_report report{};

		const auto* obj = asset.buffer;
		const auto* base = reinterpret_cast<const uint8_t*>(obj);
		const auto* end = base + asset.len;
		const auto* entry = base + obj->import_table;

		const auto includes = gsc_include_objs(obj);

		for (uint16_t i = 0; i < obj->imports_count; ++i)
		{
			if (entry < base || entry + sizeof(GscImport) > end)
			{
				printf("gsc: %llx import table overruns buffer at entry %u\n", asset.name, i);
				++report.unresolved;
				break;
			}

			const auto& import = *reinterpret_cast<const GscImport*>(entry);
			entry += sizeof(GscImport) + import.num_address * sizeof(uint32_t);

			if (import.flags & gsc_import_resolved)
			{
				continue;
			}

			const auto kind = static_cast<uint8_t>(import.flags & 0xF);
			if (is_builtin_import(kind))
			{
				// acts.exe emits unqualified method calls as builtin imports; a builtin can
				// never share a name with one of our own exports, so this is a miscompile.
				if (custom_gsc_export_names.contains(import.name))
				{
					printf("gsc: %llx: %llx compiled as engine builtin (kind %u) but is our own "
						"function - qualify the call with its namespace\n",
						asset.name, import.name, kind);
					++report.unresolved;
					continue;
				}

				if (gsc_builtins::builtins_ready() &&
					!gsc_builtins::find_builtin(import.name, kind == 9 || kind == 0xB))
				{
					printf("gsc: %llx: builtin %llx (kind %u, params=%u) is not registered\n",
						asset.name, import.name, kind, import.param_count);
					++report.unresolved;
					continue;
				}

				++report.builtins;
				continue;
			}

			if (!is_script_import(kind) || resolve_script_import(obj, includes, import))
			{
				continue;
			}

			printf("gsc: unresolved %llx: %llx::%llx params=%u kind=%u flags=%02x\n",
				asset.name, import.name, import.name_space, import.param_count, kind, import.flags);
			++report.unresolved;
		}

		return report;
	}

	void print_gsc_import_report(const GscObjAsset& asset, const gsc_import_report& report)
	{
		const auto flags = asset.buffer->flags;
		printf("gsc: %llx imports=%u unresolved=%u builtins=%u flags=%04x forcelink=%s\n",
			asset.name, asset.buffer->imports_count, report.unresolved, report.builtins,
			flags, (flags & gsc_obj_force_link) ? "yes" : "no");
	}

	utils::hook::detour db_find_x_asset_header_hook;
	game::RawFile_IW9* db_find_x_asset_header_stub(game::XAssetType type, uint64_t name, __int64 a3, int createDefault)
	{
		if (auto* ported = asset_port::find_asset(type, name))
		{
			return static_cast<game::RawFile_IW9*>(ported);
		}

		auto* asset_header = db_find_x_asset_header_hook.invoke<game::RawFile_IW9*>(
			type, name, a3, createDefault);

		if (type != ASSET_TYPE_GSCOBJ)
		{
			return asset_header;
		}

		// serve any custom script we placed in the committed script-memory region.
		const auto masked = name & 0x7FFFFFFFFFFFFFFF;
		const auto custom_itr = custom_gsc_scripts.find(masked);
		if (custom_itr != custom_gsc_scripts.end())
		{
			return reinterpret_cast<game::RawFile_IW9*>(custom_itr->second.asset);
		}

		auto* miss_asset = reinterpret_cast<GscObjAsset*>(asset_header);
		if ((!miss_asset || !miss_asset->buffer) && !probing_gsc_includes)
		{
			printf("type69 miss: %llx\n", masked);
		}

		if (miss_asset && miss_asset->buffer)
		{
			engine_gsc_scripts[masked] = miss_asset;
		}

		return asset_header;
	}

	utils::hook::detour link_forced_includes_hook;
	__int64 link_forced_includes_stub(void* linker, bool errors_are_fatal)
	{
		custom_gsc_scripts.clear();
		engine_gsc_scripts.clear();
		custom_gsc_allocator.clear();
		custom_region_cursor = custom_region_base; // ok if both null

		asset_port::reload_assets();

		// load the scripts
		load_custom_gsc_scripts();

		const auto result = link_forced_includes_hook.invoke<__int64>(linker, errors_are_fatal);

		// engine links nothing in the front end - skip there
		const auto linked_count = *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(linker) + 24);
		if (linked_count == 0)
		{
			printf("gsc: engine linked 0 objects (front end?), skipping custom link\n");
			return result;
		}

		// Pre-resolve every #using include of our custom scripts before force
		// linking. Lobby/front-end script-load cycles run without the mp map
		// fastfiles, so stock scripts our customs include (e.g. scripts/mp/
		// hud_util) are absent there - force-linking would fail and retrigger
		// the load cycle forever. Compiled gscc header: include count is a
		// uint16 at +0x20, include table offset a uint32 at +0x50, table
		// entries are uint64 name hashes.
		auto deps_ok = true;
		probing_gsc_includes = true;
		for (const auto& [masked_hash, script] : custom_gsc_scripts)
		{
			const auto* buffer = reinterpret_cast<const uint8_t*>(script.asset->buffer);
			const auto include_count = *reinterpret_cast<const uint16_t*>(buffer + 0x20);
			const auto include_offset = *reinterpret_cast<const uint32_t*>(buffer + 0x50);

			if (include_offset + include_count * sizeof(uint64_t) > script.asset->len)
			{
				printf("gsc: custom script %llx has bogus include table, skipping custom link\n", script.asset->name);
				deps_ok = false;
				continue;
			}

			const auto* includes = reinterpret_cast<const uint64_t*>(buffer + include_offset);
			for (uint16_t i = 0; i < include_count; ++i)
			{
				const auto* dep = find_gsc_obj(includes[i]);
				if (!dep || !dep->buffer)
				{
					printf("gsc: include %llx not loaded yet (lobby?), skipping custom link this cycle\n",
						includes[i] & 0x7FFFFFFFFFFFFFFF);
					deps_ok = false;
				}
			}
		}
		probing_gsc_includes = false;

		if (!deps_ok)
		{
			return result;
		}

		rebuild_custom_gsc_export_names();

		for (const auto& [masked_hash, script] : custom_gsc_scripts)
		{
			const auto report = verify_gsc_imports(*script.asset);
			print_gsc_import_report(*script.asset, report);

			if (report.unresolved)
			{
				printf("gsc: NOT linking custom script %llx - %u unresolved import(s)\n",
					script.asset->name, report.unresolved);
				continue;
			}

			printf("gsc: linking custom script %llx\n", script.asset->name);

			// never fatal for our own scripts: a link failure must not raise DEV ERROR 12502
			game::ScrLinker_Link(linker, script.asset->name, false);
		}

		return result;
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

	struct custom_text_slot
	{
		const char* prefix;       // "MP/NEURA_STR1_"
		unsigned int id;
		std::string value;        // the extracted custom text
		std::string value_copy;   // kept alive for c_str() in the output hook
	};

	static std::array<custom_text_slot, 18> custom_text_slots = { {
		{ "MP/NEURA_TITLE_",	790, "", ""},
		{ "MP/NEURA_INFO_",		791, "", ""},
		{ "MP/NEURA_ADDITIONAL_",	792, "", ""},
		{ "MP/NEURA_INDEX_",	839, "", ""},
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
			/*
			if (strstr(string, "MP/NEURA_"))
			{
				//printf("[neura-text] store-bypass: type=%d index=%u string='%s'\n", type, *outIndex, string);
			}
			return res;
			*/
		}

		for (auto& slot : custom_text_slots)
		{
			if (strstr(string, slot.prefix))
			{
				size_t base_len = strlen(slot.prefix) + 1;
				slot.value = std::string(string + base_len, strlen(string) - base_len);
				*outIndex = slot.id;
				return true;
			}
		}

		if (strstr(string, "MP/NEURA_"))
		{
			//printf("[neura-text] NO SLOT MATCHED for our own string: '%s'\n", string);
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
					//printf("[neura-text] read: type=%d index=%u value='%s'\n", type, index, slot.value.c_str());
					break;
				}
			}
		}
		else if (index >= 780 && index <= 845)
		{
			//printf("[neura-text] read-bypass: type=%d index=%u res=%d\n", type, index, res);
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

	constexpr uint16_t min_agent_slots = 48;

	utils::hook::detour sv_agent_setup_agent_count_hook;
	__int64 sv_agent_setup_agent_count_stub(char* gametype)
	{
		auto count = static_cast<uint16_t>(sv_agent_setup_agent_count_hook.invoke<__int64>(gametype));
		if (count < min_agent_slots)
		{
			count = min_agent_slots;
			*reinterpret_cast<uint16_t*>(
				reinterpret_cast<uint8_t*>(game::GameStateInfo_Get()) + 0x4B32) = count; // i think this is r ight hopefully for all JUP
			//printf("[agents] maxagents floored to %u\n", count);
		}

		return count;
	}

	game::dvar_t_IW9* sv_pad_packets_dvar = nullptr;
	game::dvar_t_IW9* sv_pad_packets_dvar_debug = nullptr;
	game::dvar_t_IW9* sv_snapshot_delay_dvar = nullptr;

	utils::hook::detour sv_snapshot_send_message_hook;
	int sv_snapshot_send_message_stub(void* client, int serverTime, int packetTime, char a4, char a5, game::msg_t* msg)
	{
		const auto ret = sv_snapshot_send_message_hook.invoke<int>(client, serverTime, packetTime, a4, a5, msg);
		const auto delay = sv_snapshot_delay_dvar ? sv_snapshot_delay_dvar->current.integer : 0;
		if (delay > 0)
			*reinterpret_cast<int*>(static_cast<char*>(client) + 0x64F0) += delay;
		return ret;
	}

	std::string describe_script_offset(const GscObj23* obj, const std::uint32_t offset)
	{
		const auto* exports = reinterpret_cast<const GscExport*>(
			reinterpret_cast<const std::uint8_t*>(obj) + obj->export_offset);

		const GscExport* best = nullptr;
		for (std::uint16_t i = 0; i < obj->export_count; ++i)
		{
			if (exports[i].cseg_offset > offset)
			{
				continue;
			}

			if (!best || exports[i].cseg_offset > best->cseg_offset)
			{
				best = &exports[i];
			}
		}

		if (!best)
		{
			return std::format("+0x{:X}", offset);
		}

		return std::format("+0x{:X} (fn_{:016x}+0x{:X})", offset, best->name, offset - best->cseg_offset);
	}

	std::optional<std::string> describe_script_address(const std::uint64_t address)
	{
		for (const auto& [masked_hash, script] : custom_gsc_scripts)
		{
			const auto base = reinterpret_cast<std::uint64_t>(script.asset->buffer);
			if (address < base || address >= base + script.asset->len)
			{
				continue;
			}

			return script.name + ".gsc" + describe_script_offset(script.asset->buffer,
				static_cast<std::uint32_t>(address - base));
		}

		for (const auto& [masked_hash, asset] : engine_gsc_scripts)
		{
			const auto base = reinterpret_cast<std::uint64_t>(asset->buffer);
			if (address < base || address >= base + asset->len)
			{
				continue;
			}

			return std::format("script_{:016x}", masked_hash) + describe_script_offset(asset->buffer,
				static_cast<std::uint32_t>(address - base));
		}

		return {};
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

			batch.add(SETUP_POINTER(game::DB_GetRawBuffer), "E8 ? ? ? ? 48 8B 8D ? ? 00 00 33 D2 E8 ? ? ? ? 4C 8D ? ? 4C 8D", GRAB_CALL);

			batch.add(SETUP_POINTER(game::Scr_PeekXHashDvar), "48 8D ? ? ? 48 8B D3 E8 ? ? ? ? 48 8B D7 48 8B 08 48",
				SETUP_MOD(add(9).rip()));

			batch.add(SETUP_POINTER(game::Scr_GetString), "48 83 EC ? 44 8B C2 48 8B D1 48 ? ? ? ? E8 ? ? ? ? 8B 08 E8");

			batch.add(SETUP_POINTER(gsc_script_memory_pages),
				"48 85 C9 74 ? 8B 05 ? ? ? ? C1 E0 10 89 01",
				SETUP_MOD(add(7).rip()));

			batch.add(SETUP_POINTER(gsc_script_memory_base),
				"48 85 C9 74 ? 8B 05 ? ? ? ? C1 E0 10 89 01",
				SETUP_MOD(add(19).rip()));

			batch.add(SETUP_POINTER(game::MSG_WriteBits),
				"44 8B 49 28 45 8B D8 8B 41 18 45 03 C8 C1 E0 03 4C 8B D1 44 3B C8 7E 04 C6 01 01 C3");

			batch.add(SETUP_POINTER(game::SV_SnapshotMP_SendMessageToClient),
				"48 89 5C 24 10 48 89 6C 24 18 56 57 41 54 41 56 41 57 B8 70 00 01 00");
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

			if (game::Scr_PeekXHashDvar)
				Scr_PeekXHashDvar_hook.create(game::Scr_PeekXHashDvar, Scr_PeekXHashDvar_stub);

			// load scripts with uncompressed stack
			db_get_raw_buffer_hook.create(game::DB_GetRawBuffer, db_get_raw_buffer_stub_iw9);

			// return custom or overrided scripts if found
			db_find_x_asset_header_hook.create(game::DB_FindXAssetHeader_impl, db_find_x_asset_header_stub);

			// reset custom GSC state at the start of every script load cycle
			link_forced_includes_hook.create(game::Scr_LinkedForcedIncludes, link_forced_includes_stub);

			// always allocate >=48 agent slots so AI can spawn on any map/gametype
			sv_agent_setup_agent_count_hook.create(game::SV_AgentSetupAgentCount, sv_agent_setup_agent_count_stub);

			// hook the snapshot send to delay the client's render clock for lag emulation
			if (game::SV_SnapshotMP_SendMessageToClient)
				sv_snapshot_send_message_hook.create(game::SV_SnapshotMP_SendMessageToClient, sv_snapshot_send_message_stub);

			scheduler::once([]
			{
				sv_snapshot_delay_dvar = game::Dvar_RegisterInt("sv_snapshotDelay", 0, 0, 5000, game::DVAR_NOFLAG,
					"Emulates remote-connection lag by delaying the client's render clock (ms)");
			}, scheduler::main);
		}
	};
}

REGISTER_COMPONENT(patches::component)
