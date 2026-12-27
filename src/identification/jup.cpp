#include <std_include.hpp>
#include "game.hpp"

namespace identification::game
{
	game_iden get_jup_game_iden()
	{
		return game_iden{
			"jup-mod", "Modern Warfare® III", {
				{ { 1, 18, 0, 19750334 }, MP, Steam,     Ship, 0x1A398F5F, NtChecksum }, // 04/09/2024 03:23:50
				{ { 1, 24, 0, 23098690 }, MP, Steam,     Ship, 0x1A02D4DD, NtChecksum }, // 08/07/2025 06:50:49
				{ { 1, 24, 0, 27533459 }, MP, Steam,     Ship, 0x1A062DE1, NtChecksum }, // purrplee build
				{ { 1, 24, 0, 0 }, MP, Steam,     Ship, 0x1A07AB97, NtChecksum }, // 01/09/2026 08:11:03

				{ { 1,  1, 0, 16258245 }, MP, BattleNet, Beta, 0x6DEBC4C0 }, 		// 09/10/2023 20:41:25
				{ { 1,  3, 0, 16748698 }, MP, Steam,     Ship, 0x3C5CF46C }, 		// 30/11/2023 02:46:10
				{ { 1,  7, 0, 17186171 }, MP, Steam,     Ship, 0xD9FB6E6E }, 		// 26/01/2024 22:03:23
				{ { 1,  9, 0, 17487655 }, MP, Steam,     Ship, 0xF0056230 }, 		// 28/02/2024 21:52:31
				{ { 1, 10, 0, 17820924 }, MP, Steam,     Ship, 0x0F507063 }, 		// 29/03/2024 18:15:30
				{ { 1, 12, 0, 18070224 }, MP, Steam,     Ship, 0x69CC6F60, XXH32 }, // 23/04/2024 12:10:21
				{ { 1, 14, 0, 18328070 }, MP, Steam,     Ship, 0x45904302 }, 		// 16/05/2024 04:32:39
				{ { 1, 15, 0, 18628491 }, MP, Steam,     Ship, 0x14B63744, XXH32 }, // 12/06/2024 04:27:34
				{ { 1, 16, 0, 19004231 }, MP, Steam,     Ship, 0xCCDC9B01 }, 		// 12/07/2024 02:09:48
				{ { 1, 17, 0, 19373551 }, MP, Steam,     Ship, 0xA79D5789, XXH32 }, // 07/08/2024 23:27:00
				{ { 1, 21, 0, 21776036 }, MP, BattleNet, Ship, 0xB9CD2814, XXH32 }, // 10/03/2025 20:12:29
				{ { 1, 24, 0, 23098690 }, MP, BattleNet, Ship, 0x1FD3D6C2, XXH32 }, // 08/07/2025 07:20:09
				{ { 1, 24, 0, 23098690 }, MP, MsStore,   Ship, 0x31E69F76, XXH32 }, // 15/12/2025 04:01:28

				{ { 1, 04, 0, 19357164 }, SP, Steam,     Ship, 0x6D12ECE8, XXH32 }, // 08/08/2024 00:48:50
				{ { 1, 04, 0, 23098619 }, SP, Steam,     Ship, 0xE66F1C14 }, 		// 08/07/2025 06:34:37
				{ { 1, 04, 0, 23098619 }, SP, BattleNet, Ship, 0x0A557766 }, 		// 08/07/2025 06:42:34
			}
		};
	}
}
