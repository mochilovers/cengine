#include <std_include.hpp>
#include "game.hpp"

namespace identification::game
{
	game_iden get_t10_game_iden()
	{
		return game_iden{
			"t10-mod", "Black Ops 6", {
				{ { 1, 0, 0, 19723801 }, AIO, MsStore, Ship, 0x6BC78D05, XXH32 }, // 24/08/2024 06:39:43
				{ { 1, 0, 0, 19723801 }, AIO, Steam,   Ship, 0xEE9E99CA, XXH32 }, // 02/09/2024 02:12:58
				{ { 1, 22, 0, 24145749 }, AIO, Steam,  Ship, 0x22211C34, XXH32 }, // 26/09/2025 04:48:41
			}
		};
	}
}
