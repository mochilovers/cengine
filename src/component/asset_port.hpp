#pragma once

#include "game/game.hpp"

namespace asset_port
{
	void* find_asset(game::XAssetType type, uint64_t name);
	void reload_assets();
}
