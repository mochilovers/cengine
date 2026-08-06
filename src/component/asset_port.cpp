#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "command.hpp"
#include "asset_port.hpp"
#include "assets/porter.hpp"

#include "game/game.hpp"

#include <utils/memory.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

namespace asset_port
{
	namespace
	{
		constexpr const char* assets_dir = "neura/ported_assets";

		std::vector<std::unique_ptr<asset_porter>>& porter_list()
		{
			static std::vector<std::unique_ptr<asset_porter>> list;
			return list;
		}

		// ------------------------------------------------------------------
		// ported asset registry (live, per-map)
		// ------------------------------------------------------------------

		struct ported_entry
		{
			game::XAssetType type;
			void* header;
		};

		std::unordered_map<uint64_t, ported_entry> ported_assets;
		utils::memory::allocator port_allocator;

		void clear_ported_assets()
		{
			ported_assets.clear();
			port_allocator.clear();
		}

		void* find_ported_asset(game::XAssetType type, uint64_t name_hash)
		{
			const auto it = ported_assets.find(name_hash & name_hash_mask);
			if (it != ported_assets.end() && it->second.type == type)
				return it->second.header;
			return nullptr;
		}

		// ------------------------------------------------------------------
		// dump: porter builds image, we frame it into a .nasset
		// ------------------------------------------------------------------

		bool dump_asset(const asset_porter& porter, uint64_t name_hash)
		{
			const auto type = porter.type();

			const auto header = game::DB_FindXAssetHeader_IW9(type, name_hash, 0);
			if (!header.scriptfile)
			{
				printf("[asset_port] %s %llx not found\n", porter.type_name(), name_hash);
				return false;
			}

			nasset_writer writer;
			if (!porter.dump(name_hash, reinterpret_cast<void*>(header.scriptfile), writer))
			{
				printf("[asset_port] %s %llx dump failed\n", porter.type_name(), name_hash);
				return false;
			}

			nasset_header hdr{};
			hdr.magic = nasset_magic;
			hdr.version = nasset_version;
			hdr.asset_type = static_cast<uint32_t>(type);
			hdr.image_size = static_cast<uint32_t>(writer.image().size());
			hdr.reloc_count = static_cast<uint32_t>(writer.relocs().size());
			hdr.extref_count = static_cast<uint32_t>(writer.extrefs().size());
			hdr.name_hash = name_hash;

			std::string out;
			out.append(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
			out.append(writer.image());
			out.append(reinterpret_cast<const char*>(writer.relocs().data()),
				writer.relocs().size() * sizeof(uint32_t));
			out.append(reinterpret_cast<const char*>(writer.extrefs().data()),
				writer.extrefs().size() * sizeof(nasset_extref));

			const auto type_dir = std::string(assets_dir) + "/" + porter.type_name();
			utils::io::create_directory(assets_dir);
			utils::io::create_directory(type_dir);

			char hash_str[32];
			_snprintf_s(hash_str, _TRUNCATE, "%llx", name_hash);
			const auto path = type_dir + "/" + hash_str + ".nasset";

			if (!utils::io::write_file(path, out))
			{
				printf("[asset_port] failed to write %s\n", path.c_str());
				return false;
			}

			printf("[asset_port] dumped %s %llx -> %s (%zu bytes, %u relocs, %u refs)\n",
				porter.type_name(), name_hash, path.c_str(), out.size(),
				hdr.reloc_count, hdr.extref_count);
			return true;
		}

		// ------------------------------------------------------------------
		// load: copy image into port heap, relocate, resolve refs, insert
		// ------------------------------------------------------------------

		bool load_single_asset(const std::string& path)
		{
			std::string data;
			if (!utils::io::read_file(path, &data))
				return false;

			if (data.size() < sizeof(nasset_header))
			{
				printf("[asset_port] %s too small\n", path.c_str());
				return false;
			}

			nasset_header hdr{};
			std::memcpy(&hdr, data.data(), sizeof(hdr));

			if (hdr.magic != nasset_magic)
			{
				printf("[asset_port] %s bad magic\n", path.c_str());
				return false;
			}

			if (hdr.version != nasset_version)
			{
				printf("[asset_port] %s version %u (expected %u)\n",
					path.c_str(), hdr.version, nasset_version);
				return false;
			}

			const auto type = static_cast<game::XAssetType>(hdr.asset_type);
			const auto* porter = porter_for_type(type);
			if (!porter)
			{
				printf("[asset_port] %s no porter for type %u\n", path.c_str(), hdr.asset_type);
				return false;
			}

			const size_t relocs_size = static_cast<size_t>(hdr.reloc_count) * sizeof(uint32_t);
			const size_t extrefs_size = static_cast<size_t>(hdr.extref_count) * sizeof(nasset_extref);
			const size_t expected = sizeof(nasset_header) + hdr.image_size + relocs_size + extrefs_size;
			if (data.size() < expected)
			{
				printf("[asset_port] %s truncated (%zu < %zu)\n", path.c_str(), data.size(), expected);
				return false;
			}

			const auto* image_src = data.data() + sizeof(nasset_header);
			const auto* relocs = reinterpret_cast<const uint32_t*>(image_src + hdr.image_size);
			const auto* extrefs = reinterpret_cast<const nasset_extref*>(
				reinterpret_cast<const char*>(relocs) + relocs_size);

			auto* base = static_cast<char*>(port_allocator.allocate(hdr.image_size));
			std::memcpy(base, image_src, hdr.image_size);

			for (uint32_t i = 0; i < hdr.reloc_count; ++i)
			{
				auto* slot = reinterpret_cast<uint64_t*>(base + relocs[i]);
				*slot = reinterpret_cast<uint64_t>(base) + *slot;
			}

			for (uint32_t i = 0; i < hdr.extref_count; ++i)
			{
				const auto& ref = extrefs[i];
				const auto resolved = game::DB_FindXAssetHeader_IW9(
					static_cast<game::XAssetType>(ref.asset_type), ref.name_hash, 0);
				if (!resolved.scriptfile)
				{
					printf("[asset_port] %s unresolved ref type %u %llx\n",
						path.c_str(), ref.asset_type, ref.name_hash);
					return false;
				}
				*reinterpret_cast<uint64_t*>(base + ref.image_offset) =
					reinterpret_cast<uint64_t>(resolved.scriptfile);
			}

			nasset_reader reader(base, hdr.image_size);
			auto* loaded = porter->load(reader, hdr.name_hash, port_allocator);
			if (!loaded)
			{
				printf("[asset_port] %s porter load failed\n", path.c_str());
				return false;
			}

			ported_assets[hdr.name_hash & name_hash_mask] = { type, loaded };

			printf("[asset_port] loaded %s %llx\n", porter->type_name(), hdr.name_hash);
			return true;
		}

		void load_all_ported_assets()
		{
			if (!utils::io::directory_exists(assets_dir))
				return;

			std::error_code ec;
			for (const auto& type_entry : std::filesystem::directory_iterator(assets_dir, ec))
			{
				if (!type_entry.is_directory(ec))
					continue;

				for (const auto& file_entry : std::filesystem::directory_iterator(type_entry.path(), ec))
				{
					if (file_entry.path().extension() != ".nasset")
						continue;

					load_single_asset(file_entry.path().string());
				}
			}

			if (!ported_assets.empty())
				printf("[asset_port] %zu ported assets ready\n", ported_assets.size());
		}
	}

	void* find_asset(game::XAssetType type, uint64_t name)
	{
		return find_ported_asset(type, name);
	}

	void reload_assets()
	{
		clear_ported_assets();
		load_all_ported_assets();
	}

	void register_porter(std::unique_ptr<asset_porter> porter)
	{
		porter_list().push_back(std::move(porter));
	}

	const asset_porter* porter_for_type(game::XAssetType type)
	{
		for (const auto& p : porter_list())
			if (p->type() == type)
				return p.get();
		return nullptr;
	}

	const asset_porter* porter_for_name(const std::string& name)
	{
		for (const auto& p : porter_list())
			if (name == p->type_name())
				return p.get();
		return nullptr;
	}

	const std::vector<std::unique_ptr<asset_porter>>& porters()
	{
		return porter_list();
	}

	class component final : public component_interface
	{
	public:
		void post_unpack() override
		{
			command::add("asset_dump", []()
			{
				if (game::Cmd_Argc() < 3)
				{
					printf("usage: asset_dump <type_name> <name_hash_hex>\n");
					return;
				}

				const auto* porter = porter_for_name(game::Cmd_Argv(1));
				if (!porter)
				{
					printf("[asset_port] no porter named '%s'\n", game::Cmd_Argv(1));
					return;
				}

				dump_asset(*porter, std::strtoull(game::Cmd_Argv(2), nullptr, 16));
			});

			command::add("asset_load", []()
			{
				clear_ported_assets();
				load_all_ported_assets();
				printf("[asset_port] reload complete (%zu assets)\n", ported_assets.size());
			});

			command::add("asset_list", []()
			{
				printf("[asset_port] porters:\n");
				for (const auto& p : porters())
					printf("  %-16s type %d\n", p->type_name(), static_cast<int>(p->type()));
				printf("[asset_port] %zu assets ported\n", ported_assets.size());
			});
		}
	};
}

//REGISTER_COMPONENT(asset_port::component)
