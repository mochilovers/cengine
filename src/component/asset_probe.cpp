#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "command.hpp"

#include "game/game.hpp"

namespace asset_probe
{
	namespace
	{
		std::uint64_t parse_name(const std::string& name)
		{
			const auto is_hex = name.size() == 16 &&
				std::all_of(name.begin(), name.end(), [](const char c) { return std::isxdigit(static_cast<unsigned char>(c)); });
			return is_hex ? std::strtoull(name.c_str(), nullptr, 16) : game::iw9::hash_asset(name);
		}

		void probe()
		{
			if (game::Cmd_Argc() < 3)
			{
				printf("usage: asset_probe <type_id> <name|hexhash>\n");
				return;
			}

			const auto type = static_cast<game::XAssetType>(std::atoi(game::Cmd_Argv(1)));
			const std::string name = game::Cmd_Argv(2);
			const auto hash = parse_name(name);
			const auto header = game::DB_FindXAssetHeader_IW9(type, hash, 0);

			printf("[asset_probe] type %d %s (%016llx): %s %p\n", static_cast<int>(type), name.c_str(), hash,
				header.scriptfile ? "LOADED" : "missing", header.scriptfile);
		}
	}

	class component final : public component_interface
	{
	public:
		void post_unpack() override
		{
			command::add("asset_probe", probe);
		}
	};
}

REGISTER_COMPONENT(asset_probe::component)
