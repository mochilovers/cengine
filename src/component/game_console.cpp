#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "game_console.hpp"

#include "call_spoofer.hpp"
#include "command.hpp"
#include "scheduler.hpp"

#include "game/game.hpp"

#include <utils/hook.hpp>
#include <utils/string.hpp>

namespace game_console
{
	namespace
	{
		constexpr auto prompt = "neura (cicada) >";

		constexpr auto margin = 6.0f;
		constexpr auto padding = 6.0f;
		constexpr auto border = 2.0f;
		constexpr auto scrollbar_width = 10.0f;

		constexpr std::size_t max_output = 512;
		constexpr std::size_t max_history = 10;
		constexpr std::size_t max_matches = 24;
		constexpr std::size_t scroll_step = 3;

		constexpr game::vec4_t color_title{ 0.85f, 0.10f, 0.12f, 1.0f };
		constexpr game::vec4_t color_text{ 0.90f, 0.90f, 0.90f, 1.0f };
		constexpr game::vec4_t color_value{ 0.60f, 0.60f, 0.60f, 1.0f };
		constexpr game::vec4_t color_input_box{ 0.06f, 0.06f, 0.06f, 0.95f };
		constexpr game::vec4_t color_hint_box{ 0.09f, 0.09f, 0.09f, 0.95f };
		constexpr game::vec4_t color_output_box{ 0.04f, 0.04f, 0.04f, 0.90f };
		constexpr game::vec4_t color_scrollbar{ 0.12f, 0.12f, 0.12f, 0.90f };

		ingame_console con;
		std::recursive_mutex mutex;
		game::GfxFont* font{};
		utils::hook::detour sys_que_event_hook;

		bool is_active()
		{
			return *game::keyCatchers & game::KEYCATCH_CONSOLE;
		}

		void set_input(const std::string& input)
		{
			con.input = input;
			con.cursor = input.size();
		}

		void toggle_console()
		{
			set_input({});
			con.history_index = -1;
			con.output_visible = false;
			*game::keyCatchers ^= game::KEYCATCH_CONSOLE;
		}

		float text_width(const std::string& text)
		{
			return static_cast<float>(game::R_TextWidth(text.data(), static_cast<int>(text.size()), font, font->height));
		}

		void draw_text(const std::string& text, const float x, const float y, const game::vec4_t& color)
		{
			game::CL_DrawTextPhysical(text.data(), static_cast<int>(text.size()), font, x, y + font->height, 1.0f, 1.0f, color, 0);
		}

		void draw_box(const float x, const float y, const float width, const float height, const game::vec4_t& color)
		{
			const game::vec4_t border_color{ color[0] * 0.5f, color[1] * 0.5f, color[2] * 0.5f, color[3] };

			game::UI_FillRectPhysical(x, y, width, height, color);
			game::UI_FillRectPhysical(x, y, border, height, border_color);
			game::UI_FillRectPhysical(x + width - border, y, border, height, border_color);
			game::UI_FillRectPhysical(x, y, width, border, border_color);
			game::UI_FillRectPhysical(x, y + height - border, width, border, border_color);
		}

		void find_matches()
		{
			if (con.input == con.matched_input)
			{
				return;
			}

			con.matched_input = con.input;
			con.matches.clear();

			const auto name = utils::string::to_lower(con.input.substr(0, con.input.find(' ')));
			if (name.empty())
			{
				return;
			}

			if (const auto* dvar = game::Dvar_FindVarByName_IW9(game::iw9::hash_dvar(name)))
			{
				con.matches.emplace_back(name, command::format_dvar_value(dvar));
			}

			const auto exact = con.input.contains(' ');
			for (const auto* cmd = game::s_cmd_functions ? *game::s_cmd_functions : nullptr; cmd && con.matches.size() < max_matches; cmd = cmd->next)
			{
				if (cmd->name && utils::string::match_compare(name, utils::string::to_lower(cmd->name), exact))
				{
					con.matches.emplace_back(cmd->name);
				}
			}
		}

		void draw_hints(const float x, const float y, const float width)
		{
			find_matches();
			if (con.matches.empty())
			{
				return;
			}

			draw_box(x - padding, y, width, con.matches.size() * font->height + padding * 2, color_hint_box);

			auto line_y = y + padding;
			for (const auto& [name, value] : con.matches)
			{
				draw_text(name, x, line_y, color_text);
				draw_text(value, x + width / 4, line_y, color_value);
				line_y += font->height;
			}
		}

		void draw_input(const float width, const float height)
		{
			draw_box(margin, margin, width, height, color_input_box);

			const auto y = margin + padding;
			draw_text(prompt, margin + padding, y, color_title);

			const auto x = margin + padding * 2 + text_width(prompt);
			draw_text(con.input, x, y, color_text);

			if (GetTickCount64() / 500 % 2)
			{
				draw_box(x + text_width(con.input.substr(0, con.cursor)), y, border, static_cast<float>(font->height), color_text);
			}

			draw_hints(x, margin + height, width - x + margin + padding);
		}

		void draw_output(const float y, const float width, const float height)
		{
			draw_box(margin, y, width, height, color_output_box);

			const auto inner_height = height - padding * 2;
			const auto visible = std::min(static_cast<std::size_t>(inner_height / font->height), con.output.size());
			const auto hidden = con.output.size() - visible;
			con.scroll = std::min(con.scroll, hidden);

			auto line_y = y + height - padding - visible * font->height;
			for (const auto& line : con.output | std::views::drop(hidden - con.scroll) | std::views::take(visible))
			{
				draw_text(line, margin + padding, line_y, color_text);
				line_y += font->height;
			}

			if (hidden)
			{
				const auto lines = static_cast<float>(con.output.size());
				const auto bar_x = margin + width - padding - scrollbar_width;
				draw_box(bar_x, y + padding, scrollbar_width, inner_height, color_scrollbar);
				draw_box(bar_x, y + padding + inner_height * (hidden - con.scroll) / lines, scrollbar_width, inner_height * visible / lines, color_title);
			}
		}

		void draw_console()
		{
			std::lock_guard _(mutex);
			if (!is_active())
			{
				return;
			}

			const auto screen_width = game::scrPlaceFull_realViewportSize[0];
			const auto screen_height = game::scrPlaceFull_realViewportSize[1];

			font = game::R_RegisterFont(0x446D9587A76AECE1, std::max(18, static_cast<int>(screen_height / 60)));
			if (!font)
			{
				return;
			}

			const auto width = screen_width - margin * 2;
			const auto input_height = font->height + padding * 2;

			if (con.output_visible)
			{
				const auto output_y = margin + input_height + border;
				draw_output(output_y, width, screen_height - margin - output_y);
			}

			draw_input(width, input_height);
		}

		void execute_input()
		{
			if (con.input.empty())
			{
				return;
			}

			print(std::format("] {}\n", con.input));
			scheduler::once([input = con.input] { command::execute(input); }, scheduler::main);

			std::erase(con.history, con.input);
			con.history.push_front(con.input);
			con.history.resize(std::min(con.history.size(), max_history));

			con.history_index = -1;
			set_input({});
		}

		void recall_history(const int index)
		{
			con.history_index = std::clamp(index, -1, static_cast<int>(con.history.size()) - 1);
			set_input(con.history_index < 0 ? std::string{} : con.history[con.history_index]);
		}

		void insert_text(const std::string& text)
		{
			for (const auto c : text)
			{
				if (c >= ' ' && c <= '~')
				{
					con.input.insert(con.cursor++, 1, c);
				}
			}
		}

		void char_event(const int key)
		{
			switch (key)
			{
			case '\t':
				if (!con.matches.empty())
				{
					set_input(con.matches.front().name + ' ');
				}
				break;
			case '\b':
				if (con.cursor)
				{
					con.input.erase(--con.cursor, 1);
				}
				break;
			case 'c' - 'a' + 1:
				set_input({});
				con.output.clear();
				break;
			case 'v' - 'a' + 1:
				insert_text(utils::string::get_clipboard_data());
				break;
			default:
				insert_text({ static_cast<char>(key) });
				break;
			}
		}

		void key_event(const int key)
		{
			switch (key)
			{
			case game::K_ESCAPE:
				toggle_console();
				break;
			case game::K_ENTER:
				execute_input();
				break;
			case game::K_UPARROW:
				recall_history(con.history_index + 1);
				break;
			case game::K_DOWNARROW:
				recall_history(con.history_index - 1);
				break;
			case game::K_LEFTARROW:
				con.cursor -= con.cursor > 0;
				break;
			case game::K_RIGHTARROW:
				con.cursor += con.cursor < con.input.size();
				break;
			case game::K_HOME:
				con.cursor = 0;
				break;
			case game::K_END:
				con.cursor = con.input.size();
				break;
			case game::K_DEL:
				con.input.erase(con.cursor, 1);
				break;
			case game::K_PGUP:
			case game::K_MWHEELUP:
				con.scroll += scroll_step;
				break;
			case game::K_PGDN:
			case game::K_MWHEELDOWN:
				con.scroll -= std::min(con.scroll, scroll_step);
				break;
			}
		}

		void grave_event()
		{
			if (GetAsyncKeyState(VK_SHIFT) >= 0)
			{
				toggle_console();
				return;
			}

			if (!is_active())
			{
				toggle_console();
			}

			con.output_visible = !con.output_visible;
		}

		bool handle_event(const game::sysEventType_t type, const int key, const bool down)
		{
			std::lock_guard _(mutex);

			if (type == game::SE_CHAR)
			{
				if (key == '`' || key == '~')
				{
					return true;
				}

				if (is_active())
				{
					char_event(key);
					return true;
				}
			}

			if (type == game::SE_KEY && key == game::K_GRAVE)
			{
				if (down)
				{
					grave_event();
				}

				return true;
			}

			if (type == game::SE_KEY && down && is_active())
			{
				key_event(key);
				return true;
			}

			return false;
		}

		void sys_que_event_stub(const int time, const game::sysEventType_t type, const int value, const int value2, const int ptr_length, void* ptr)
		{
			if (!handle_event(type, value, value2 & 1))
			{
				call_spoofer::spoof_hook_invoke<void>(sys_que_event_hook, time, type, value, value2, ptr_length, ptr);
			}
		}
	}

	void print(const std::string& text)
	{
		std::lock_guard _(mutex);

		for (auto& line : utils::string::split(text, '\n'))
		{
			con.output.emplace_back(std::move(line));
			con.scroll += con.scroll > 0;
		}

		while (con.output.size() > max_output)
		{
			con.output.pop_front();
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{

			batch.add(SETUP_POINTER(game::Sys_QueEvent),
				"48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 41 56 41 57 48 83 EC ? 8B F1 41 8B E9");
			batch.add(SETUP_POINTER(game::R_RegisterFont),
				"48 89 5C 24 ? 55 56 57 41 54 41 55 41 56 41 57 48 81 EC ? ? ? ? 48 8B 05 ? ? ? ? 48 33 C4 48 89 84 24 ? ? ? ? 8B 35");
			batch.add(SETUP_POINTER(game::R_TextWidth),
				"E8 ? ? ? ? 48 8B 5C 24 ? 48 8B 74 24 ? C5 F8 28 74 24 ? C5 F8 57 C0", GRAB_CALL);
			batch.add(SETUP_POINTER(game::CL_DrawTextPhysical),
				"4C 8B DC 53 55 56 57 41 56 41 57 48 81 EC ? ? ? ? 48 8B 05 ? ? ? ? 48 33 C4 48 89 84 24 ? ? ? ? 48 8B B4 24");
			batch.add(SETUP_POINTER(game::UI_FillRectPhysical),
				"48 83 EC ? 48 8B 05 ? ? ? ? 48 85 C0 74 ? 48 89 44 24 ? 48 8B 84 24 ? ? ? ? C5 D8 57 E4");

			static constexpr auto setup_viewport = "48 8D 0D ? ? ? ? C5 E8 57 D2 C5 F0 57 C9 C5 FA 11 44 24 ? E8";

			if (game::is_t10() || game::is_sat())
			{
				batch.add(SETUP_POINTER(game::keyCatchers), "48 8D 05 ? ? ? ? 83 C9 01 41 F6 04 00 01", SETUP_MOD(add(3).rip()));

				if (game::is_t10())
				{
					batch.add(SETUP_POINTER(game::scrPlaceFull_realViewportSize), setup_viewport, SETUP_MOD(add(3).rip().add(0x88)));
				}
				else
				{
					batch.add(SETUP_POINTER(game::scrPlaceFull_realViewportSize), setup_viewport, SETUP_MOD(add(3).rip().add(0x70)));
				}

				return;
			}

			batch.add(SETUP_POINTER(game::keyCatchers), "48 8D 05 ? ? ? ? 40 38 74 01 28", SETUP_MOD(add(3).rip().add(4)));
			batch.add(SETUP_POINTER(game::scrPlaceFull_realViewportSize), setup_viewport, SETUP_MOD(add(3).rip().add(0x6C)));
		}

		void post_unpack() override
		{
			if (!game::Sys_QueEvent || !game::R_EndFrame || !game::R_RegisterFont || !game::R_TextWidth || !game::CL_DrawTextPhysical
				|| !game::UI_FillRectPhysical || !game::keyCatchers || !game::scrPlaceFull_realViewportSize)
			{
				return;
			}

			sys_que_event_hook.create(game::Sys_QueEvent, sys_que_event_stub);
			scheduler::loop(draw_console, scheduler::renderer);
		}
	};
}

REGISTER_COMPONENT(game_console::component)
