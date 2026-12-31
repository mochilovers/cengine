#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "gsc_builtins.hpp"
#include "scheduler.hpp"

#include "game/game.hpp"

#include <atomic>

namespace map_info
{
	namespace
	{
		struct usermap
		{
			std::string name;
			std::string zone;
			game::MapInfo* info{};
		};

		game::MapTable* (*get_active_map_table)(bool wait){};
		game::MapTable** active_map_table{};
		bool (*can_load_zones)(){};

		std::vector<usermap> usermaps;
		bool zones_loaded{};
		auto map_info_type = static_cast<game::XAssetType>(177);

		std::vector<usermap> find_usermaps()
		{
			std::vector<usermap> result;
			std::error_code ec;
			for (const auto& entry : std::filesystem::directory_iterator("usermaps", ec))
			{
				const auto name = entry.path().filename().string();
				const auto zone = "load_" + name;
				if (entry.is_directory(ec) && std::filesystem::is_regular_file(entry.path() / (zone + ".ff"), ec))
				{
					result.emplace_back(name, zone);
				}
			}

			return result;
		}

		template <typename T>
		void load_zones(void (*load_fastfiles)(const T*, unsigned int, unsigned int), std::uint32_t T::* zone_index)
		{
			std::vector<T> zones;
			for (const auto& map : usermaps)
			{
				auto& info = zones.emplace_back();
				info.name = map.zone.data();
				info.allocFlags = 1; // stays loaded, same as code_post_gfx
				info.*zone_index = 0xFFFF;
			}

			if (!zones.empty())
			{
				load_fastfiles(zones.data(), static_cast<unsigned int>(zones.size()), 2);
			}

			printf("[map] %zu usermap load zones\n", zones.size());
		}

		void load_usermaps()
		{
			usermaps = find_usermaps();

			if (game::is_jup())
			{
				load_zones(game::DB_LoadFastfiles, &game::XZoneInfo::unknown14);
				return;
			}

			load_zones(game::DB_LoadFastfiles_T10, &game::XZoneInfo_T10::unknown1C);
		}

		game::MapTable* find_active_map_table()
		{
			return game::is_jup() ? *active_map_table : get_active_map_table(false);
		}

		bool has_symbols()
		{
			if (!can_load_zones || !game::DB_FindXAssetHeader_IW9)
			{
				return false;
			}

			return game::is_jup()
				? active_map_table && game::DB_LoadFastfiles
				: get_active_map_table && game::DB_LoadFastfiles_T10;
		}

		bool has_map(const game::MapTable* table, const game::MapInfo* info)
		{
			return std::ranges::any_of(std::span(table->maps, table->map_count), [&](const game::MapInfo* map)
			{
				return map && ((map->name ^ info->name) & 0x7FFFFFFFFFFFFFFF) == 0;
			});
		}

		std::string_view map_prefix(const game::MapInfo* info)
		{
			const std::string_view name = info && info->map_name ? info->map_name : "";
			return name.substr(0, name.find('_'));
		}

		bool is_table_of(const game::MapTable* table, const game::MapInfo* info)
		{
			return std::ranges::any_of(std::span(table->maps, table->map_count), [&](const game::MapInfo* map)
			{
				return map_prefix(map) == map_prefix(info);
			});
		}

		void add_maps(game::MapTable* table)
		{
			std::vector<game::MapInfo*> added;
			for (const auto& map : usermaps)
			{
				if (map.info && !has_map(table, map.info) && is_table_of(table, map.info))
				{
					added.emplace_back(map.info);
					printf("[map] '%s' added to map table %016llX\n", map.name.data(), table->name);
				}
			}

			if (added.empty())
			{
				return;
			}

			auto* maps = static_cast<game::MapInfo**>(std::malloc(sizeof(game::MapInfo*) * (table->map_count + added.size())));
			std::ranges::copy(added, std::copy_n(table->maps, table->map_count, maps));
			std::atomic_thread_fence(std::memory_order_seq_cst);
			table->maps = maps;
			std::atomic_thread_fence(std::memory_order_seq_cst);
			table->map_count += static_cast<std::uint32_t>(added.size());
		}

		void update()
		{
			auto* table = find_active_map_table();
			if (!table || !table->maps)
			{
				return;
			}

			if (!zones_loaded)
			{
				if ((game::Com_FrontEnd_IsInFrontEnd && !game::Com_FrontEnd_IsInFrontEnd()) || !can_load_zones())
				{
					return;
				}

				zones_loaded = true;
				load_usermaps();
				return;
			}

			for (auto& map : usermaps)
			{
				if (!map.info)
				{
					map.info = game::DB_FindXAssetHeader_IW9(map_info_type, game::iw9::hash_asset(map.name), 0xC).map_info;
				}
			}

			add_maps(table);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			if (game::is_jup())
			{
				map_info_type = static_cast<game::XAssetType>(179);

				batch.add(SETUP_POINTER(active_map_table),
					"45 33 C0 48 8D 54 24 5C B9 B4 00 00 00 E8 ? ? ? ? 48 89 05", SETUP_MOD(add(21).rip()));

				batch.add(SETUP_POINTER(can_load_zones),
					"48 83 EC 28 0F B6 05 ? ? ? ? 90 84 C0 75 22 E8 ? ? ? ? 84 C0 74 19 "
					"E8 ? ? ? ? 84 C0 74 10 E8 ? ? ? ? 84 C0 75 07 B0 01 48 83 C4 28 C3");
				return;
			}

			if (!game::is_t10() && !game::is_sat())
			{
				return;
			}

			if (game::is_sat())
			{
				map_info_type = static_cast<game::XAssetType>(172);
			}

			batch.add(SETUP_POINTER(get_active_map_table),
				"33 C9 E8 ? ? ? ? 48 8B D0 48 89 05 ? ? ? ? 48 89 7C 24 30 48 85 D2 74 ? 44 8B 42 08", SETUP_MOD(add(3).rip()));

			batch.add(SETUP_POINTER(can_load_zones),
				"48 83 EC 28 0F B6 05 ? ? ? ? 90 84 C0 75 2E 0F B6 05 ? ? ? ? 90 84 C0 75 22 E8 ? ? ? ? 84 C0 74 19 "
				"E8 ? ? ? ? 84 C0 74 10 E8 ? ? ? ? 84 C0 75 07 B0 01 48 83 C4 28 C3");
		}

		void post_unpack() override
		{
			if (!has_symbols())
			{
				return;
			}

			scheduler::loop(update, scheduler::main, 100ms);

			gsc_builtins::add_function("nengine_usermap_loaded", [](game::scrContext_t* context)
			{
				const auto name = gsc_builtins::get_param_string(context, 0);
				gsc_builtins::push_int(context, name && std::ranges::contains(usermaps, *name, &usermap::name));
			});
		}
	};
}

REGISTER_COMPONENT(map_info::component)
