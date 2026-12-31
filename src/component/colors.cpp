#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "call_spoofer.hpp"
#include "scheduler.hpp"

#include "game/game.hpp"

#include <utils/hook.hpp>
#include <utils/string.hpp>

constexpr auto MAX_COLOR_INDEX = 28; // 24 is default max IW8

namespace colors
{
	struct hsv_color
	{
		unsigned char h;
		unsigned char s;
		unsigned char v;
	};

	namespace
	{
		std::vector<DWORD> color_table;

		void* rainbow_color_override_addr{};
		std::size_t rainbow_color_slots = 1;

		DWORD hsv_to_rgb(const hsv_color hsv)
		{
			DWORD rgb;

			if (hsv.s == 0)
			{
				return RGB(hsv.v, hsv.v, hsv.v);
			}

			// converting to 16 bit to prevent overflow
			const unsigned int h = hsv.h;
			const unsigned int s = hsv.s;
			const unsigned int v = hsv.v;

			const auto region = static_cast<uint8_t>(h / 43);
			const auto remainder = (h - (region * 43)) * 6;

			const auto p = static_cast<uint8_t>((v * (255 - s)) >> 8);
			const auto q = static_cast<uint8_t>(
				(v * (255 - ((s * remainder) >> 8))) >> 8);
			const auto t = static_cast<uint8_t>(
				(v * (255 - ((s * (255 - remainder)) >> 8))) >> 8);

			switch (region)
			{
			case 0:
				rgb = RGB(v, t, p);
				break;
			case 1:
				rgb = RGB(q, v, p);
				break;
			case 2:
				rgb = RGB(p, v, t);
				break;
			case 3:
				rgb = RGB(p, q, v);
				break;
			case 4:
				rgb = RGB(t, p, v);
				break;
			default:
				rgb = RGB(v, p, q);
				break;
			}

			return rgb;
		}

		int color_index(const char c)
		{
			const auto index = c - 39;
			return (index > MAX_COLOR_INDEX ? 16 : index);
		}

		char add(const uint8_t r, const uint8_t g, const uint8_t b)
		{
			const char index = '0' + static_cast<char>(color_table.size());
			color_table.emplace_back(RGB(r, g, b));
			return index;
		}

		void com_clean_name_stub(const char* in, char* out, const int out_size)
		{
			char name[32]{};
			game::Core_strcpy(out, std::min<int>(out_size, sizeof(name)), in);

			utils::string::strip(out, name, std::min<int>(out_size, sizeof(name)));
			if (std::strlen(name) < 3)
			{
				game::Core_strcpy(out, std::min<int>(out_size, sizeof(name)), "UnnamedPlayer");
			}
		}

		char* i_clean_str_stub(char* string)
		{
			utils::string::strip(string, string, static_cast<int>(strlen(string)) + 1);
			return string;
		}

		void update_rainbow_color()
		{
			if (rainbow_color_override_addr)
			{
				const auto rgb = hsv_to_rgb({ static_cast<uint8_t>((game::Sys_Milliseconds() / 30) % 256), 255, 255 });
				std::fill_n(static_cast<DWORD*>(rainbow_color_override_addr), rainbow_color_slots, 0xFF000000u | rgb);
			}
		}

		utils::hook::detour color_index_hook;
		std::int64_t color_index_stub(char a1)
		{
			update_rainbow_color();
			return call_spoofer::spoof_hook_invoke<std::int64_t>(color_index_hook, a1);
		}

		struct text_layout
		{
			char pad0000[9];
			char text[1];
		};

		bool (*text_layout_is_current)(const text_layout* layout, const void* params){};

		utils::hook::detour text_layout_is_current_hook;
		bool text_layout_is_current_stub(const text_layout* layout, const void* params)
		{
			if (std::strstr(layout->text, "^:"))
			{
				update_rainbow_color();
				return false;
			}

			return text_layout_is_current_hook.invoke<bool>(layout, params);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{

			if (game::is_t10() || game::is_sat())
			{
				batch.add(SETUP_POINTER(game::ColorIndex), "80 E9 ?? B8 ?? 00 00 00 0F B6 ?? 80 FA");

				batch.add(SETUP_POINTER(rainbow_color_override_addr),
					"83 C0 DD 83 F8 1A 77 ? 48 98 41 0F B6 84 02 ? ? ? ? 45 8B 8C 82 ? ? ? ? 4D 03 CA 41 FF E1 "
					"49 63 C0 41 8B 84 82 ? ? ? ? 89 02 C3 49 63 C0 41 8B 84 82 ? ? ? ? 89 02 C3 49 63 C0 41 8B 84 82",
					SETUP_MOD(add(0x44).based_rel()));
				rainbow_color_slots = 2;

				if (game::is_t10())
				{
					batch.add(SETUP_POINTER(text_layout_is_current),
						"48 89 5C 24 08 57 48 83 EC 20 0F B6 42 0C 48 8B DA 48 8B F9 38 41 08 0F 85 ? ? ? ? 4C 8B 42 10 49 2B C8");
				}

				return;
			}

			batch.add(SETUP_POINTER(game::Com_CleanName),
				"41 B8 24 00 00 00 ? 8D ? ? ? 00 00 48 8B C8 E8", SETUP_MOD(add(17).rip()));

			batch.add(SETUP_POINTER(game::ColorIndex), "80 E9 ?? B8 ?? 00 00 00 0F B6 ?? 80 FA");

			batch.add(SETUP_POINTER(rainbow_color_override_addr), "48 8D 15 ? ? ? ? 49 8B CF E8 ? ? ? ? 48 8D 15 ? ? ? ? 49 8B CC E8",
				SETUP_MOD(add(3).rip()));
		}

		void post_unpack() override
		{
			// allows colored name in-game
			if (game::Com_CleanName)
			{
				utils::hook::jump(game::Com_CleanName, com_clean_name_stub, true);
			}

			// patch I_CleanStr
			utils::hook::jump(game::I_CleanStr, i_clean_str_stub, true);

			// force new colors
			color_index_hook.create(game::ColorIndex, color_index_stub);

			if (text_layout_is_current)
			{
				text_layout_is_current_hook.create(text_layout_is_current, text_layout_is_current_stub);
			}

			// add colors
			add(0, 0, 0);		// ^0 black (original)
			add(255, 0, 0);		// ^1 red (original)
			add(0, 255, 0);		// ^2 green (original)
			add(255, 255, 0);	// ^3 yellow (original)
			add(0, 135, 193);	// ^4 blue (easier to see)
			add(25, 200, 230);	// ^5 light blue (original)
			add(255, 92, 255);	// ^6 pink (original)
			add(255, 255, 255);	// ^7 white (original)

			// these are all handled in rb_lookup_color_stub
			add(0, 0, 0);		// ^8 friendly team color (original)
			add(0, 0, 0);		// ^9 enemy team color (original)
			add(0, 0, 0);		// ^: rainbow color code (original is "my party")
			add(0, 0, 0);		// ^; facebook blue (original, ';' is an illegal character for infostrings)
			add(0, 0, 0);		// ^< sky blue (idek where this comes from)
		}
	};
}

REGISTER_COMPONENT(colors::component)
