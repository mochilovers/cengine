#pragma once

#include "game/game.hpp"
#include "gsc_compiler.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace patches
{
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
	};
	static_assert(sizeof(GscImport) == 24);

	struct GscExport23
	{
		uint64_t name;
		uint64_t name_space;
		uint64_t full_name_space;
		uint64_t checksum;
		uint32_t cseg_offset;
		uint8_t param_count;
		uint8_t flags;
	};
	static_assert(sizeof(GscExport23) == 40);
	static_assert(offsetof(GscExport23, cseg_offset) == 32);

	struct GscExport24
	{
		uint64_t name;
		uint64_t name_space;
		uint64_t full_name_space;
		uint32_t checksum;
		uint32_t cseg_offset;
		uint8_t param_count;
		uint8_t flags;
	};
	static_assert(sizeof(GscExport24) == 40);
	static_assert(offsetof(GscExport24, cseg_offset) == 28);

	struct GscExport
	{
		uint64_t name;
		uint64_t name_space;
		uint64_t full_name_space;
		uint32_t cseg_offset;
		uint8_t param_count;
		uint8_t flags;
	};

	struct game_layout
	{
		uint64_t gsc_magic;
		game::XAssetType gsc_asset_type;
		gsc_compiler::target compile_target;
		bool compact_exports;
		const char* compiled_dir;
		uint32_t client_next_snapshot_time;
		uint32_t game_state_agent_count;
		uint32_t linker_state_offset;
		uint32_t script_memory_tail;
		uint32_t context_linker;
		uint32_t context_parent;
	};

	struct GscObjAsset
	{
		uint64_t name;
		uint32_t len;
		GscObj23* buffer;
	};
	static_assert(offsetof(GscObjAsset, buffer) == 0x10);
	static_assert(sizeof(GscObjAsset) == 24);

	struct ScrLinkerEntry
	{
		const GscObj23* obj;
		uint32_t references;
		uint32_t generation;
	};
	static_assert(sizeof(ScrLinkerEntry) == 16);

	struct ScrLinker
	{
		void* context;
		uint64_t script_memory;
		ScrLinkerEntry* entries;
		uint32_t entry_count;
		uint32_t generation;
	};
	static_assert(offsetof(ScrLinker, entry_count) == 24);

	struct custom_gsc_script
	{
		std::string data;
		GscObjAsset* asset;
		std::string name;
	};

	struct gsc_compile_job
	{
		std::string stem;
		std::filesystem::path source;
		std::string cache_path;
		bool needs_compile = false;
		std::string error;
	};

	struct gsc_import_report
	{
		uint32_t unresolved;
		uint32_t builtins;
	};

	struct gsc_link_state
	{
		uint64_t name;
		uint64_t caller;
		uint64_t lookup_name;
		const GscObjAsset* lookup_asset;
	};

	struct custom_text_slot
	{
		const char* prefix;
		unsigned int id;
		std::uint64_t name_hash = 0;
		std::atomic<unsigned int> active{ 0 };
		std::atomic<bool> written{ false };
		unsigned int next = 0;
		char text[4][256] = {};

		void write(const char* value)
		{
			next = (next + 1) & 3;
			strncpy_s(text[next], value, _TRUNCATE);
			active.store(next, std::memory_order_release);
			written.store(true, std::memory_order_release);
		}

		const char* read()
		{
			return text[active.load(std::memory_order_acquire)];
		}
	};

	std::optional<std::string> describe_script_address(std::uint64_t address);
}
