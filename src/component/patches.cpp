#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "patches.hpp"

#include "call_spoofer.hpp"
#include "scheduler.hpp"
#include "gsc_builtins.hpp"

#include "game/game.hpp"
#include <identification/game.hpp>

#include <utils/hook.hpp>
#include <utils/memory.hpp>
#include <utils/string.hpp>
#include <utils/io.hpp>
#include <utils/nt.hpp>

#include <inttypes.h>
#include <intrin.h>

namespace patches
{
	namespace
	{
		utils::memory::allocator allocator{};

		std::unordered_map<std::uint64_t, std::string> script_hashes;

		void* GameMessageVA_call{};
		void* DB_GetRawBuffer_call{};
	}

	constexpr game_layout jup_layout{ 0x00000A0D4353478Bull, static_cast<game::XAssetType>(69), { cinnabar::game::jup, nullptr }, false, "neura/custom_scripts/compiled", 0x64F0, 0x4B32 };
	constexpr game_layout t10_layout{ 0x00000A0D43534714ull, static_cast<game::XAssetType>(66), { cinnabar::game::bo6, "BO6" }, true, "neura/custom_scripts/compiled/t10", 0x7500, 0x4B4A };
	constexpr game_layout sat_layout{ 0x00000A0D4353471Aull, static_cast<game::XAssetType>(64), { cinnabar::game::bo7, "BO7" }, true, "neura/custom_scripts/compiled/sat", 0x7D58, 0, 8, 0x400000, 0x4ADA8, 0x4AE50 };

	const game_layout* layout = &jup_layout;

	static std::unordered_map<std::uint64_t, custom_gsc_script> custom_gsc_scripts;
	static std::unordered_map<std::uint64_t, const GscObjAsset*> engine_gsc_scripts;

	static utils::memory::allocator custom_gsc_allocator;

	static uint8_t* custom_region_base = nullptr;
	static uint8_t* custom_region_cursor = nullptr;
	constexpr size_t custom_region_size = 0x400000;

	static std::uint32_t* gsc_script_memory_pages = nullptr;
	static std::uint64_t* gsc_script_memory_base = nullptr;

	utils::hook::detour make_game_message_hook;
	char* make_game_message_stub_iw9(char* a1, char* a2, int a3, const char* a4)
	{
		printf("[GScr_MakeGameMessage] %s\n", a4);
		return game::Core_strcpy_va(a1, a2, a3, a4);
	}

	bool ensure_custom_region()
	{
		if (custom_region_base)
		{
			return true;
		}

		if (!gsc_script_memory_base || !gsc_script_memory_pages)
		{
			return false;
		}

		const auto base = *gsc_script_memory_base;
		const auto pages = *gsc_script_memory_pages;
		if (base == 0 || pages == 0)
		{
			printf("[gsc] script memory not initialized (base=%p pages=%u)\n",
				reinterpret_cast<void*>(base), pages);
			return false;
		}

		const auto reserved = static_cast<uint64_t>(pages) << 16;
		const auto region_end = base + reserved - layout->script_memory_tail;
		custom_region_base = reinterpret_cast<uint8_t*>(region_end - custom_region_size);

		if (!VirtualAlloc(custom_region_base, custom_region_size, MEM_COMMIT, PAGE_READWRITE))
		{
			const auto err = GetLastError();
			MEMORY_BASIC_INFORMATION mbi{};
			VirtualQuery(custom_region_base, &mbi, sizeof(mbi));
			printf("[gsc] VirtualAlloc(COMMIT) failed at %p err=%lu "
				"(State=0x%lx Protect=0x%lx AllocationBase=%p)\n",
				custom_region_base, err,
				mbi.State, mbi.Protect, mbi.AllocationBase);
			custom_region_base = nullptr;
			return false;
		}

		custom_region_cursor = custom_region_base;
		return true;
	}

	void place_custom_gsc(std::string data, const std::string& display_name)
	{
		if (data.size() < 0x60 ||
			*reinterpret_cast<const uint64_t*>(data.data()) != layout->gsc_magic)
		{
			printf("custom gsc '%s' is not a compiled script for this game, skipping\n", display_name.data());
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

	bool gscc_cache_is_stale(const std::filesystem::path& source, const std::filesystem::path& cache)
	{
		std::error_code ec;
		if (!std::filesystem::exists(cache, ec))
		{
			return true;
		}

		const auto source_time = std::filesystem::last_write_time(source, ec);
		const auto cache_time = std::filesystem::last_write_time(cache, ec);
		return ec || source_time > cache_time || gsc_compiler::build_time() > cache_time;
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

		printf("[gsc] compiling %zu script(s)\n", pending.size());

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
					printf("[gsc] compiling %s.gsc\n", job->stem.data());
					auto compiled = gsc_compiler::compile(layout->compile_target, job->source,
						"custom_scripts/" + job->stem + ".gsc");
					job->error = std::move(compiled.error);
					if (job->error.empty() && !utils::io::write_file(job->cache_path, compiled.bytecode))
					{
						job->error = std::format("cannot write {}", job->cache_path);
					}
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
			printf("[gsc] custom region unavailable, skipping all custom scripts\n");
			return;
		}

		const auto custom_dir = std::string("neura/custom_scripts");
		if (!utils::io::directory_exists(custom_dir))
		{
			return;
		}

		const auto compiled_dir = std::string(layout->compiled_dir);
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
				printf("[gsc] %s.gsc skipped, precompiled %s.gscc present\n", stem.data(), stem.data());
				continue;
			}

			gsc_compile_job job;
			job.stem = stem;
			job.source = entry;
			job.cache_path = compiled_dir + "/" + stem + ".gscc";
			job.needs_compile = gscc_cache_is_stale(entry, job.cache_path);
			jobs.push_back(std::move(job));
		}

		run_compile_jobs(jobs);

		for (auto& job : jobs)
		{
			if (!job.error.empty())
			{
				printf("[gsc] compile FAILED for %s\n", job.error.data());
				std::filesystem::remove(job.cache_path, ec);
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

	GscObjAsset* find_gsc_obj(const std::uint64_t name)
	{
		const auto header = game::DB_FindXAssetHeader_IW9(layout->gsc_asset_type, name, 0);
		return reinterpret_cast<GscObjAsset*>(header.scriptfile);
	}

	constexpr uint8_t gsc_import_dev = 0x10;
	constexpr uint8_t gsc_import_full_namespace = 0x20;
	constexpr uint8_t gsc_import_kind_reference = 5;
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

	GscExport read_export(const GscObj23* obj, const uint16_t index)
	{
		const auto* entry = reinterpret_cast<const uint8_t*>(obj) + obj->export_offset;

		if (layout->compact_exports)
		{
			const auto& e = reinterpret_cast<const GscExport24*>(entry)[index];
			return { e.name, e.name_space, e.full_name_space, e.cseg_offset, e.param_count, e.flags };
		}

		const auto& e = reinterpret_cast<const GscExport23*>(entry)[index];
		return { e.name, e.name_space, e.full_name_space, e.cseg_offset, e.param_count, e.flags };
	}

	bool has_valid_export_table(const GscObjAsset& asset)
	{
		const auto* obj = asset.buffer;
		return obj->export_offset + obj->export_count * sizeof(GscExport23) <= asset.len;
	}

	std::unordered_set<uint64_t> custom_gsc_export_names;

	void rebuild_custom_gsc_export_names()
	{
		custom_gsc_export_names.clear();

		for (const auto& [masked_hash, script] : custom_gsc_scripts)
		{
			if (!has_valid_export_table(*script.asset))
			{
				continue;
			}

			const auto* obj = script.asset->buffer;
			for (uint16_t i = 0; i < obj->export_count; ++i)
			{
				custom_gsc_export_names.insert(read_export(obj, i).name);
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
		const auto full_namespace = (import.flags & gsc_import_full_namespace) != 0;
		const auto is_reference = (import.flags & 0xF) == gsc_import_kind_reference;

		for (uint16_t i = 0; i < obj->export_count; ++i)
		{
			const auto entry = read_export(obj, i);
			if (entry.name != import.name)
			{
				continue;
			}

			const auto name_space = full_namespace ? entry.full_name_space : entry.name_space;
			if (name_space != import.name_space)
			{
				continue;
			}

			if (is_reference || entry.param_count >= import.param_count ||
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

	const char* custom_gsc_name(const uint64_t name)
	{
		const auto itr = custom_gsc_scripts.find(name & 0x7FFFFFFFFFFFFFFF);
		return itr != custom_gsc_scripts.end() ? itr->second.name.data() : "?";
	}

	gsc_import_report verify_gsc_imports(const GscObjAsset& asset)
	{
		gsc_import_report report{};

		if (!has_valid_export_table(asset))
		{
			printf("[gsc] custom script %llx has bogus export table\n", asset.name);
			++report.unresolved;
			return report;
		}

		const auto* obj = asset.buffer;
		const auto* base = reinterpret_cast<const uint8_t*>(obj);
		const auto* end = base + asset.len;
		const auto* entry = base + obj->import_table;

		const auto includes = gsc_include_objs(obj);

		for (uint16_t i = 0; i < obj->imports_count; ++i)
		{
			if (entry < base || entry + sizeof(GscImport) > end)
			{
				++report.unresolved;
				break;
			}

			const auto& import = *reinterpret_cast<const GscImport*>(entry);
			entry += sizeof(GscImport) + import.num_address * sizeof(uint32_t);

			if (import.flags & gsc_import_dev)
			{
				continue;
			}

			const auto kind = static_cast<uint8_t>(import.flags & 0xF);
			if (is_builtin_import(kind))
			{
				if (custom_gsc_export_names.contains(import.name))
				{
					++report.unresolved;
					continue;
				}

				if (gsc_builtins::builtins_ready() &&
					!gsc_builtins::find_builtin(import.name, kind == 9 || kind == 0xB))
				{
					printf("[gsc] %s uses unknown builtin %llx\n", custom_gsc_name(asset.name), import.name);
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

			printf("[gsc] %s has unresolved import %llx::%llx params=%u\n",
				custom_gsc_name(asset.name), import.name_space, import.name, import.param_count);
			++report.unresolved;
		}

		return report;
	}

	void print_gsc_import_report(const GscObjAsset& asset, const gsc_import_report& report)
	{
		const auto flags = asset.buffer->flags;
		printf("[gsc] %llx imports=%u unresolved=%u builtins=%u flags=%04x forcelink=%s\n",
			asset.name, asset.buffer->imports_count, report.unresolved, report.builtins,
			flags, (flags & gsc_obj_force_link) ? "yes" : "no");
	}

	thread_local gsc_link_state current_gsc_link{};

	utils::hook::detour db_find_x_asset_header_hook;
	game::RawFile_IW9* override_gsc_header(game::XAssetType type, uint64_t name, game::RawFile_IW9* asset_header)
	{
		if (type != layout->gsc_asset_type)
		{
			return asset_header;
		}

		const auto masked = name & 0x7FFFFFFFFFFFFFFF;
		current_gsc_link.lookup_name = masked;
		current_gsc_link.lookup_asset = reinterpret_cast<const GscObjAsset*>(asset_header);

		const auto custom_itr = custom_gsc_scripts.find(masked);
		if (custom_itr != custom_gsc_scripts.end())
		{
			return reinterpret_cast<game::RawFile_IW9*>(custom_itr->second.asset);
		}

		auto* miss_asset = reinterpret_cast<GscObjAsset*>(asset_header);
		if ((!miss_asset || !miss_asset->buffer) && !probing_gsc_includes)
		{
			printf("gscobj miss: %llx", masked);
			void* frames[16]{};
			const auto count = RtlCaptureStackBackTrace(1, 16, frames, nullptr);
			const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr));
			for (auto i = 0; i < count; ++i)
			{
				printf(" %llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(frames[i]) - base));
			}
			printf("\n");
		}

		if (miss_asset && miss_asset->buffer)
		{
			engine_gsc_scripts[masked] = miss_asset;
		}

		return asset_header;
	}

	game::RawFile_IW9* db_find_x_asset_header_stub(game::XAssetType type, uint64_t name, __int64 a3, int createDefault)
	{
		return override_gsc_header(type, name,
			db_find_x_asset_header_hook.invoke<game::RawFile_IW9*>(type, name, a3, createDefault));
	}

	game::RawFile_IW9* db_find_x_asset_header_stub_sat(game::XAssetType type, uint64_t name, int createDefault)
	{
		return override_gsc_header(type, name,
			db_find_x_asset_header_hook.invoke<game::RawFile_IW9*>(type, name, createDefault));
	}

	void* scr_linker_append_error{};

	// the engine formats the reason of a failed link, then drops it
	utils::hook::detour scr_linker_append_error_hook;
	void scr_linker_append_error_stub(char* errors, const char* fmt, void* arg1, void* arg2, void* arg3)
	{
		const auto length = std::strlen(errors);
		scr_linker_append_error_hook.invoke<void>(errors, fmt, arg1, arg2, arg3);
		printf("[gsc] link: %s", errors + length);

		const auto& link = current_gsc_link;
		printf("[gsc] link of %llx from %llx, last lookup %llx asset %p", link.name, link.caller, link.lookup_name, link.lookup_asset);
		if (link.lookup_asset && link.lookup_asset->buffer)
		{
			const auto* data = reinterpret_cast<const uint64_t*>(link.lookup_asset->buffer);
			printf(" name %llx len %x buffer %p data %016llx %016llx", link.lookup_asset->name, link.lookup_asset->len, data, data[0], data[1]);
		}
		printf("\n");
	}

	utils::hook::detour scr_linker_link_hook;
	int scr_linker_link_stub(void* linker, const uint64_t name, const bool errors_are_fatal)
	{
		const auto base = reinterpret_cast<std::uint64_t>(GetModuleHandleA(nullptr));
		current_gsc_link = { name, reinterpret_cast<std::uint64_t>(_ReturnAddress()) - base, 0, nullptr };
		return scr_linker_link_hook.invoke<int>(linker, name, errors_are_fatal);
	}

	utils::hook::detour link_forced_includes_hook;
	bool is_custom_gsc_obj(const GscObj23* obj)
	{
		const auto* address = reinterpret_cast<const uint8_t*>(obj);
		return custom_region_base && address >= custom_region_base && address < custom_region_base + custom_region_size;
	}

	void unregister_custom_gsc(ScrLinker* linker)
	{
		auto* const begin = linker->entries;
		auto* const end = std::remove_if(begin, begin + linker->entry_count, [](const ScrLinkerEntry& entry)
		{
			return is_custom_gsc_obj(entry.obj);
		});

		linker->entry_count = static_cast<uint32_t>(end - begin);
	}

	// SAT links its client scripts through the same function, only the server linker may take custom scripts
	bool is_server_linker(const void* linker)
	{
		if (!layout->context_linker)
		{
			return true;
		}

		if (!game::scr_server_context || !*game::scr_server_context)
		{
			return false;
		}

		const auto* context = reinterpret_cast<const uint8_t*>(*game::scr_server_context);
		if (const auto* parent = *reinterpret_cast<const uint8_t* const*>(context + layout->context_parent))
		{
			context = parent;
		}

		return linker == context + layout->context_linker;
	}

	__int64 link_forced_includes_stub(void* linker, bool errors_are_fatal)
	{
		if (!is_server_linker(linker))
		{
			return link_forced_includes_hook.invoke<__int64>(linker, errors_are_fatal);
		}

		auto* const linker_state = reinterpret_cast<ScrLinker*>(static_cast<uint8_t*>(linker) + layout->linker_state_offset);

		custom_gsc_scripts.clear();
		engine_gsc_scripts.clear();
		custom_gsc_allocator.clear();
		custom_region_cursor = custom_region_base;

		if (!game::Com_FrontEnd_IsEnteringOrIsInFrontend || game::Com_FrontEnd_IsEnteringOrIsInFrontend())
		{
			return link_forced_includes_hook.invoke<__int64>(linker, errors_are_fatal);
		}

		load_custom_gsc_scripts();

		const auto result = link_forced_includes_hook.invoke<__int64>(linker, errors_are_fatal);
		if (linker_state->entry_count == 0)
			return result;

		auto deps_ok = true;
		probing_gsc_includes = true;
		for (const auto& [masked_hash, script] : custom_gsc_scripts)
		{
			const auto* obj = script.asset->buffer;
			if (obj->include_table + obj->includes_count * sizeof(uint64_t) > script.asset->len)
			{
				deps_ok = false;
				continue;
			}

			const auto* includes = reinterpret_cast<const uint64_t*>(
				reinterpret_cast<const uint8_t*>(obj) + obj->include_table);
			for (uint16_t i = 0; i < obj->includes_count; ++i)
			{
				const auto include = includes[i] & 0x7FFFFFFFFFFFFFFF;
				const auto* dep = find_gsc_obj(include);
				if (!dep || !dep->buffer)
				{
					printf("[gsc] %s includes missing script %llx\n", script.name.data(), include);
					deps_ok = false;
				}
			}
		}
		probing_gsc_includes = false;

		if (!deps_ok)
		{
			printf("[gsc] custom scripts not linked: bad or missing includes\n");
			return result;
		}

		rebuild_custom_gsc_export_names();

		auto failed_scripts = 0u;
		for (const auto& [masked_hash, script] : custom_gsc_scripts)
		{
			const auto report = verify_gsc_imports(*script.asset);
			print_gsc_import_report(*script.asset, report);

			if (report.unresolved)
				++failed_scripts;
		}

		if (failed_scripts)
		{
			printf("[gsc] custom scripts not linked: %u with unresolved imports\n", failed_scripts);
			return result;
		}

		for (const auto& [masked_hash, script] : custom_gsc_scripts)
		{
			// a link failure must not raise DEV ERROR 12502
			if (game::ScrLinker_Link(linker, script.asset->name, false) < 0)
			{
				printf("[gsc] linking %s failed, custom scripts unregistered\n", script.name.data());
				unregister_custom_gsc(linker_state);
				return result;
			}
		}

		return result;
	}

	utils::hook::detour db_get_raw_buffer_hook;
	void db_get_raw_buffer_stub_iw9(game::RawFile_IW9* rawfile, char* buf, __int64 size)
	{
		if (rawfile->len > 0 && rawfile->compressedLen == 0)
		{
			std::memset(buf, 0, size);
			std::memcpy(buf, rawfile->buffer, std::min(rawfile->len, size));
			return;
		}

		db_get_raw_buffer_hook.invoke<void>(rawfile, buf, size);
	}

	static custom_text_slot custom_text_slots[] = {
		{ "MP/NEURA_TITLE_",	790 },
		{ "MP/NEURA_INFO_",		791 },
		{ "MP/NEURA_ADDITIONAL_",	792 },
		{ "MP/NEURA_INDEX_",	839 },
		{ "MP/NEURA_STR1_",	787 },
		{ "MP/NEURA_STR2_",	794 },
		{ "MP/NEURA_STR3_",	795 },
		{ "MP/NEURA_STR4_",	796 },
		{ "MP/NEURA_STR5_",	797 },
		{ "MP/NEURA_STR6_",	830 },
		{ "MP/NEURA_STR7_",	831 },
		{ "MP/NEURA_STR8_",	832 },
		{ "MP/NEURA_STR9_",	833 },
		{ "MP/NEURA_STR10_",	834 },
		{ "MP/NEURA_STR11_",	835 },
		{ "MP/NEURA_STR12_",	836 },
		{ "MP/NEURA_STR13_",	837 },
		{ "MP/NEURA_STR14_",	838 },
		{ "MP/NEURA_STR15_",	840 },
		{ "MP/NEURA_STR16_",	841 },
	};

	constexpr int ncs_localized_string = 7;

	custom_text_slot* capture_custom_text(const char* string)
	{
		for (auto& slot : custom_text_slots)
		{
			if (const auto* found = std::strstr(string, slot.prefix))
			{
				slot.write(found + std::strlen(slot.prefix));
				return &slot;
			}
		}

		return nullptr;
	}

	utils::hook::detour NetConstStrings_GetIndexPlusOneFromName_hook;
	bool NetConstStrings_GetIndexPlusOneFromName(int type, const char* string, unsigned int* outIndex)
	{
		const bool res = NetConstStrings_GetIndexPlusOneFromName_hook.invoke<bool>(type, string, outIndex);

		if (const auto* slot = capture_custom_text(string))
		{
			*outIndex = slot->id;
			return true;
		}

		return res;
	}

	// T10 settext hashes its string before the NetConstStrings lookup, so the text is captured at that hash
	void* settext_name_hash_call{};
	std::uint64_t(*settext_name_hash)(const char* name){};

	std::uint64_t settext_name_hash_stub(const char* name)
	{
		if (const auto* slot = capture_custom_text(name))
		{
			return slot->name_hash;
		}

		return settext_name_hash(name);
	}

	utils::hook::detour NetConstStrings_GetIndexPlusOneFromHash_hook;
	bool NetConstStrings_GetIndexPlusOneFromHash(int type, std::uint64_t hash, unsigned int* outIndex)
	{
		if (type == ncs_localized_string)
		{
			for (const auto& slot : custom_text_slots)
			{
				if (hash == slot.name_hash)
				{
					*outIndex = slot.id;
					return true;
				}
			}
		}

		return NetConstStrings_GetIndexPlusOneFromHash_hook.invoke<bool>(type, hash, outIndex);
	}

	utils::hook::detour NetConstStrings_GetNameFromIndexPlusOne_hook;
	bool NetConstStrings_GetNameFromIndexPlusOne(int type, const unsigned int index, const char** outName)
	{
		const bool res = NetConstStrings_GetNameFromIndexPlusOne_hook.invoke<bool>(type, index, outName);
		if (type != ncs_localized_string)
			return res;

		for (auto& slot : custom_text_slots)
		{
			if (index == slot.id && slot.written.load(std::memory_order_acquire))
			{
				*outName = slot.read();
				return true;
			}
		}

		return res;
	}

	struct sat_hud_elem
	{
		std::uint8_t pad0[0x94];
		unsigned int text;
		std::uint8_t pad1[0x1C];
		std::uint32_t flags;
		std::uint8_t pad2[4];
	};

	static_assert(offsetof(sat_hud_elem, flags) == 0xB4);
	static_assert(sizeof(sat_hud_elem) == 0xBC);

	constexpr std::uint32_t hud_elem_ignore_hidden_text = 0x10000;
	constexpr std::uint32_t hud_elem_ignore_text_flicker = 0x40000;

	void(*draw_hud_elem_text)(int client, const char* text, const sat_hud_elem* elem, void* text_layout){};
	utils::hook::detour draw_hud_elem_text_hook;
	void(*set_ui_widget_effect)(int amount, bool enabled, bool masked){};

	void draw_hud_elem_text_stub(int client, const char* text, const sat_hud_elem* elem, void* text_layout)
	{
		set_ui_widget_effect(0, false, false);

		const auto is_custom = std::any_of(std::begin(custom_text_slots), std::end(custom_text_slots),
			[elem](const custom_text_slot& slot) { return slot.id == elem->text; });

		if (!is_custom)
		{
			call_spoofer::spoof_hook_invoke<void>(draw_hud_elem_text_hook, client, text, elem, text_layout);
			return;
		}

		auto visible = *elem;
		visible.flags |= hud_elem_ignore_hidden_text | hud_elem_ignore_text_flicker;
		call_spoofer::spoof_hook_invoke<void>(draw_hud_elem_text_hook, client, text, static_cast<const sat_hud_elem*>(&visible), text_layout);
	}

	void hook_custom_text()
	{
		if (draw_hud_elem_text && set_ui_widget_effect)
		{
			draw_hud_elem_text_hook.create_at_callers(draw_hud_elem_text, draw_hud_elem_text_stub);
		}

		if (game::NetConstStrings_GetNameFromIndexPlusOne)
		{
			if (game::is_sat())
				NetConstStrings_GetNameFromIndexPlusOne_hook.create_at_callers(game::NetConstStrings_GetNameFromIndexPlusOne, NetConstStrings_GetNameFromIndexPlusOne);
			else
				NetConstStrings_GetNameFromIndexPlusOne_hook.create(game::NetConstStrings_GetNameFromIndexPlusOne, NetConstStrings_GetNameFromIndexPlusOne);
		}

		if (game::NetConstStrings_GetIndexPlusOneFromName)
		{
			NetConstStrings_GetIndexPlusOneFromName_hook.create(game::NetConstStrings_GetIndexPlusOneFromName, NetConstStrings_GetIndexPlusOneFromName);
		}

		if (game::NetConstStrings_GetIndexPlusOneFromHash && settext_name_hash_call)
		{
			for (auto& slot : custom_text_slots)
			{
				slot.name_hash = game::iw9::hash_asset(slot.prefix);
			}

			settext_name_hash = utils::hook::extract<decltype(settext_name_hash)>(static_cast<std::uint8_t*>(settext_name_hash_call) + 1);
			utils::hook::call(settext_name_hash_call, settext_name_hash_stub);
			NetConstStrings_GetIndexPlusOneFromHash_hook.create(game::NetConstStrings_GetIndexPlusOneFromHash, NetConstStrings_GetIndexPlusOneFromHash);
		}
	}

	std::unordered_map<std::string, uint64_t> cached_names;

	std::optional<uint64_t> peek_dvar_hash(game::scrContext_t* context, const unsigned int index)
	{
		const auto* value = gsc_builtins::get_param(context, index);
		if (!value)
		{
			return {};
		}

		switch (gsc_builtins::get_type(*value))
		{
		case gsc_builtins::value_type::dvar_hash:
			return value->u.hashValue;
		case gsc_builtins::value_type::string:
			break;
		default:
			return {};
		}

		const auto* string = gsc_builtins::get_string(context, index);
		if (!string)
		{
			return {};
		}

		const std::string dvar_name = string;
		if (const auto cached = cached_names.find(dvar_name); cached != cached_names.end())
		{
			return cached->second;
		}

		const auto hash = dvar_name.starts_with("hash_")
			? std::strtoull(dvar_name.c_str() + 5, nullptr, 16)
			: game::iw9::hash_dvar(dvar_name);
		printf("caching dvar -> hash for \"%s\" (%llx)\n", dvar_name.data(), hash);
		cached_names.insert_or_assign(dvar_name, hash);
		return hash;
	}

	utils::hook::detour Scr_PeekXHashDvar_hook;
	uint64_t* Scr_PeekXHashDvar_stub(uint64_t* out, game::scrContext_t* context, unsigned int index)
	{
		if (const auto hash = peek_dvar_hash(context, index))
		{
			*out = *hash;
			return out;
		}

		return Scr_PeekXHashDvar_hook.invoke<uint64_t*>(out, context, index);
	}

	uint64_t* Scr_PeekXHashDvar_stub_t10(game::scrContext_t* context, uint64_t* out, unsigned int index)
	{
		if (const auto hash = peek_dvar_hash(context, index))
		{
			*out = *hash;
			return out;
		}

		return Scr_PeekXHashDvar_hook.invoke<uint64_t*>(context, out, index);
	}

	constexpr uint16_t min_agent_slots = 48;

	utils::hook::detour sv_agent_setup_agent_count_hook;
	__int64 sv_agent_setup_agent_count_stub(const std::uintptr_t gametype)
	{
		auto count = static_cast<uint16_t>(sv_agent_setup_agent_count_hook.invoke<__int64>(gametype));
		if (count < min_agent_slots)
		{
			count = min_agent_slots;
			*reinterpret_cast<uint16_t*>(
				reinterpret_cast<uint8_t*>(game::GameStateInfo_Get()) + layout->game_state_agent_count) = count;
		}

		return count;
	}
	
	game::dvar_t_IW9* sv_snapshot_delay_dvar = nullptr;

	utils::hook::detour sv_snapshot_send_message_hook;
	int sv_snapshot_send_message_stub(void* client, int serverTime, int packetTime, char a4, char a5, game::msg_t* msg)
	{
		const auto ret = sv_snapshot_send_message_hook.invoke<int>(client, serverTime, packetTime, a4, a5, msg);
		const auto delay = sv_snapshot_delay_dvar ? sv_snapshot_delay_dvar->current.integer : 0;
		if (delay > 0)
			*reinterpret_cast<int*>(static_cast<char*>(client) + layout->client_next_snapshot_time) += delay;
		return ret;
	}

	std::string describe_script_offset(const GscObj23* obj, const std::uint32_t offset)
	{
		std::optional<GscExport> best;
		for (std::uint16_t i = 0; i < obj->export_count; ++i)
		{
			const auto entry = read_export(obj, i);
			if (entry.cseg_offset > offset)
			{
				continue;
			}

			if (!best || entry.cseg_offset > best->cseg_offset)
			{
				best = entry;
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
		}

		void find_signatures(memory::signature_store& batch) override
		{

			batch.add(SETUP_POINTER(gsc_script_memory_pages),
				"48 85 C9 74 ? 8B 05 ? ? ? ? C1 E0 10 89 01",
				SETUP_MOD(add(7).rip()));

			batch.add(SETUP_POINTER(gsc_script_memory_base),
				"48 85 C9 74 ? 8B 05 ? ? ? ? C1 E0 10 89 01",
				SETUP_MOD(add(19).rip()));

			batch.add(SETUP_POINTER(game::MSG_WriteBits),
				"44 8B 49 28 45 8B D8 8B 41 18 45 03 C8 C1 E0 03 4C 8B D1 44 3B C8 7E 04 C6 01 01 C3");

			if (game::is_t10() || game::is_sat())
			{
				// other loaders detour this prologue before we scan
				batch.add(SETUP_POINTER(game::G_MainMP_ShutdownGame),
					"E8 ? ? ? ? 40 0F B6 CF E8 ? ? ? ? 65 48 8B 04 25 58 00 00 00", SETUP_MOD(add(10).rip()));

				batch.add(SETUP_POINTER(game::DB_GetRawBuffer),
					"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 81 EC 90 00 00 00 "
					"48 8B EA 48 8B F9 BA 00 00 02 00 48 8D 4C 24 20 41 8B D8 E8 ? ? ? ? 8B 77 10");
			}

			if (game::is_sat())
			{
				layout = &sat_layout;

				static constexpr auto game_message_va =
					"E8 ? ? ? ? 48 8B BC 24 ? ? ? ? 48 8B B4 24 ? ? ? ? 48 8B 9C 24 ? ? ? ? 83 FD FF";
				batch.add(SETUP_POINTER(GameMessageVA_call), game_message_va);
				batch.add(SETUP_POINTER(game::Core_strcpy_va), game_message_va, GRAB_CALL);

				batch.add(SETUP_POINTER(game::Scr_PeekXHashDvar),
					"48 8B DA 48 8B F9 44 3B 81 94 06 00 00 73 ? 48 8B 81 88 06 00 00 41 8B C8 48 C1 E1 04 48 8B 10 "
					"48 2B D1 80 7A 08 0C", SETUP_MOD(sub(0x19)));

				batch.add(SETUP_POINTER(game::SV_SnapshotMP_SendMessageToClient),
					"44 88 4C 24 20 44 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 F1 48 81 EC 90 00 00 00 8B 81",
					SETUP_MOD(sub(5)));

				batch.add(SETUP_POINTER(settext_name_hash_call),
					"48 8B 3D ? ? ? ? 48 8D 8C 24 ? ? ? ? 41 C7 06 01 00 00 00 B2 01 48 8B 07 48 8B 58 18 E8",
					SETUP_MOD(add(31)));

				batch.add(SETUP_POINTER(draw_hud_elem_text),
					"40 56 57 41 54 41 57 48 81 EC ? ? ? ? 80 3D ? ? ? ? 00 49 8B F9 4D 8B F8 48 63 F1 4C 8B E2");

				batch.add(SETUP_POINTER(set_ui_widget_effect),
					"48 89 5C 24 08 48 89 7C 24 10 4C 8B 0D ? ? ? ? 8B F9 48 8B 1D ? ? ? ? 4D 8B 51 08 4D 8D 5A 03 49 83 E3 FC 4D 2B DA");
				return;
			}

			if (game::is_t10())
			{
				layout = &t10_layout;

				batch.add(SETUP_POINTER(scr_linker_append_error),
					"4C 8B C2 4C 8D 4C 24 40 BA 00 60 00 00 E8", SETUP_MOD(sub(0x13)));

				batch.add(SETUP_POINTER(GameMessageVA_call),
					"E8 ? ? ? ? 4C 8B BC 24 ? ? ? ? 4C 8B B4 24 ? ? ? ? 48 8B B4 24 ? ? ? ? 83 FB FF");

				batch.add(SETUP_POINTER(game::Core_strcpy_va),
					"E8 ? ? ? ? 4C 8B BC 24 ? ? ? ? 4C 8B B4 24 ? ? ? ? 48 8B B4 24 ? ? ? ? 83 FB FF",
					GRAB_CALL);

				batch.add(SETUP_POINTER(game::Scr_PeekXHashDvar),
					"48 8D 59 30 48 8B F9 48 8B CB 48 8D 54 24 40 45 33 C0 E8 ? ? ? ? 48 8B 4C 24 40 E8",
					SETUP_MOD(add(19).rip()));

				batch.add(SETUP_POINTER(game::Scr_GetString),
					"48 83 EC 38 44 8B C2 45 33 C9 48 8B 91 ? ? ? ? 48 8D 4C 24 40 44 88 4C 24 20 E8 ? ? ? ? "
					"8B 4C 24 40 48 83 C4 38 E9");

				batch.add(SETUP_POINTER(game::SV_SnapshotMP_SendMessageToClient),
					"48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8D AC 24 ? ? ? ? "
					"B8 A0 00 01 00");

				batch.add(SETUP_POINTER(settext_name_hash_call),
					"48 8B 3D ? ? ? ? B2 01 48 8B 07 48 8B 58 18 E8 ? ? ? ? 4C 8D 86 94 00 00 00",
					SETUP_MOD(add(16)));
					
				return;
			}

			batch.add(SETUP_POINTER(GameMessageVA_call),
				"E8 ? ? ? ? 48 8B BC 24 ? ? ? ? 48 8B B4 24 ? ? ? ? 48 8B 9C 24 ? ? 00 00 83");

			batch.add(SETUP_POINTER(game::Core_strcpy_va),
				"E8 ? ? ? ? 48 8B BC 24 ? ? ? ? 48 8B B4 24 ? ? ? ? 48 8B 9C 24 ? ? 00 00 83",
				GRAB_CALL);

			batch.add(SETUP_POINTER(game::G_MainMP_ShutdownGame),
				"48 89 5C 24 10 48 89 6C 24 18 48 89 7C 24 20 41 56 48 83 EC ?? 0F ?? ?? B9 12 00 00 00");

			batch.add(SETUP_POINTER(game::Scr_LoadScript_JUP),
				"48 8B 56 30 41 B0 01 48 63 C7 48 8B CD 48 03 C0 48 8B 14 C2 E8",
				SETUP_MOD(add(21).rip()));

			batch.add(SETUP_POINTER(game::Scr_BeginLoadScripts),
				"48 89 5C 24 08 57 48 83 EC 20 48 8B D9 C6 81 ? ? ? ? 01 E8");

			batch.add(SETUP_POINTER(game::DB_GetRawBuffer), "E8 ? ? ? ? 48 8B 8D ? ? 00 00 33 D2 E8 ? ? ? ? 4C 8D ? ? 4C 8D", GRAB_CALL);

			batch.add(SETUP_POINTER(game::Scr_PeekXHashDvar), "48 8D ? ? ? 48 8B D3 E8 ? ? ? ? 48 8B D7 48 8B 08 48",
				SETUP_MOD(add(9).rip()));

			batch.add(SETUP_POINTER(game::Scr_GetString), "48 83 EC ? 44 8B C2 48 8B D1 48 ? ? ? ? E8 ? ? ? ? 8B 08 E8");

			batch.add(SETUP_POINTER(game::SV_SnapshotMP_SendMessageToClient),
				"48 89 5C 24 10 48 89 6C 24 18 56 57 41 54 41 56 41 57 B8 70 00 01 00");
		}

		void post_unpack() override
		{

			utils::hook::call(GameMessageVA_call, make_game_message_stub_iw9);

			hook_custom_text();

			scheduler::once([]
			{
				static auto version_str = identification::game::get_version(false);
				static auto version_str_full = identification::game::get_version(true);

				game::Dvar_RegisterString("build_version", version_str.c_str(), game::DVAR_NOFLAG, "");
				game::Dvar_RegisterString("build_version_full", version_str_full.c_str(), game::DVAR_NOFLAG, "");
			}, scheduler::main);

			if (game::Scr_PeekXHashDvar)
			{
				if (game::is_sat())
					Scr_PeekXHashDvar_hook.create_at_callers(game::Scr_PeekXHashDvar, Scr_PeekXHashDvar_stub_t10);
				else if (game::is_t10())
					Scr_PeekXHashDvar_hook.create(game::Scr_PeekXHashDvar, Scr_PeekXHashDvar_stub_t10);
				else
					Scr_PeekXHashDvar_hook.create(game::Scr_PeekXHashDvar, Scr_PeekXHashDvar_stub);
			}

			db_get_raw_buffer_hook.create(game::DB_GetRawBuffer, db_get_raw_buffer_stub_iw9);

			if (game::is_sat())
				db_find_x_asset_header_hook.create(game::DB_FindXAssetHeader_IW9, db_find_x_asset_header_stub_sat);
			else
				db_find_x_asset_header_hook.create(game::DB_FindXAssetHeader_impl, db_find_x_asset_header_stub);

			link_forced_includes_hook.create(game::Scr_LinkedForcedIncludes, link_forced_includes_stub);

			if (scr_linker_append_error)
			{
				scr_linker_append_error_hook.create(scr_linker_append_error, scr_linker_append_error_stub);
				scr_linker_link_hook.create(game::ScrLinker_Link, scr_linker_link_stub);
			}

			if (game::SV_AgentSetupAgentCount)
				sv_agent_setup_agent_count_hook.create(game::SV_AgentSetupAgentCount, sv_agent_setup_agent_count_stub);

			if (game::SV_SnapshotMP_SendMessageToClient)
				sv_snapshot_send_message_hook.create(game::SV_SnapshotMP_SendMessageToClient, sv_snapshot_send_message_stub);

			scheduler::once([]
			{
				sv_snapshot_delay_dvar = game::Dvar_RegisterInt("sv_snapshotDelay", 0, 0, 5000, game::DVAR_NOFLAG,
					"Emulates remote connection lag by delaying the client's render clock (ms)");
			}, scheduler::main);
		}
	};
}

REGISTER_COMPONENT(patches::component)
