#include <std_include.hpp>
#include "game.hpp"

namespace identification::game
{
	game_iden get_sat_game_iden()
	{
		return game_iden{
			"sat-mod", "Black Ops 7", {
				{ { 1, 0, 0, 29269900 }, AIO, Steam, Ship, 0x1D686552, NtChecksum },
			}
		};
	}
}
