#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "command.hpp"

#include "game/game.hpp"

#include "scheduler.hpp"

#include <utils/hook.hpp>
#include <utils/string.hpp>
#include <utils/memory.hpp>
#include <utils/io.hpp>
#include <utils/thread.hpp>

#include <charconv>

namespace command
{
	namespace
	{
		std::unordered_map<std::string, std::function<void()>> handlers;

		constexpr std::size_t cbuf_text_size = 0x1000;
		char* cbuf_text = nullptr;

		bool can_execute_commands()
		{
			return game::GScr_EndLobby && game::GScr_EndLobby_cbuf_text_strlen && game::GScr_EndLobby_cbuf_text_memcpy;
		}

		void cbuf_add_text(const std::string& text)
		{
			if (!can_execute_commands() || text.size() + 2 > cbuf_text_size)
			{
				return;
			}

			if (!cbuf_text)
			{
				cbuf_text = static_cast<char*>(utils::hook::get_memory_near(game::GScr_EndLobby_cbuf_text_strlen, game::GScr_EndLobby_cbuf_text_memcpy, cbuf_text_size));
			}

			std::memcpy(cbuf_text, text.data(), text.size());
			cbuf_text[text.size()] = '\n';
			cbuf_text[text.size() + 1] = '\0';

			// this is so ugly... the text goes back afterwards, scripts and other loaders run GScr_EndLobby normally
			const auto* strlen_text = utils::hook::extract<const char*>(game::GScr_EndLobby_cbuf_text_strlen);
			const auto* memcpy_text = utils::hook::extract<const char*>(game::GScr_EndLobby_cbuf_text_memcpy);
			utils::hook::inject(game::GScr_EndLobby_cbuf_text_strlen, cbuf_text);
			utils::hook::inject(game::GScr_EndLobby_cbuf_text_memcpy, cbuf_text);
			game::GScr_EndLobby(nullptr);
			utils::hook::inject(game::GScr_EndLobby_cbuf_text_strlen, strlen_text);
			utils::hook::inject(game::GScr_EndLobby_cbuf_text_memcpy, memcpy_text);
		}

		std::vector<std::string> split_commands(const std::string& line)
		{
			std::vector<std::string> commands;
			std::string current;
			auto quoted = false;

			for (const auto c : line)
			{
				if (c == '"')
					quoted = !quoted;

				if (c == ';' && !quoted)
				{
					commands.emplace_back(std::move(current));
					current.clear();
					continue;
				}

				current.push_back(c);
			}

			commands.emplace_back(std::move(current));
			return commands;
		}

		struct token
		{
			std::string text;
			std::size_t begin;
			std::size_t end;
		};

		std::vector<token> tokenize(const std::string& command)
		{
			std::vector<token> tokens;
			std::optional<token> current;
			auto quoted = false;

			for (std::size_t i = 0; i < command.size(); ++i)
			{
				const auto c = command[i];
				if (!quoted && std::isspace(static_cast<unsigned char>(c)))
				{
					if (current)
					{
						current->end = i;
						tokens.emplace_back(std::move(*current));
						current.reset();
					}

					continue;
				}

				if (!current)
					current = token{ {}, i, i };

				if (c == '"')
					quoted = !quoted;
				else
					current->text.push_back(c);
			}

			if (current)
			{
				current->end = command.size();
				tokens.emplace_back(std::move(*current));
			}

			return tokens;
		}

		bool is_registered_command(const std::string& name)
		{
			if (!game::s_cmd_functions)
				return true;

			for (const auto* cmd = *game::s_cmd_functions; cmd; cmd = cmd->next)
			{
				if (cmd->name && !_stricmp(cmd->name, name.data()))
					return true;
			}

			return false;
		}

		bool is_dvar_setter(const std::string& name)
		{
			static const std::unordered_set<std::string> setters{ "set", "seta", "sets", "setu", "reset", "toggle" };
			return setters.contains(utils::string::to_lower(name));
		}

		std::optional<std::uint64_t> dvar_hash(const std::string& name)
		{
			if (!name.starts_with("#x3"))
				return game::iw9::hash_dvar(name);

			std::uint64_t hash{};
			const auto* end = name.data() + name.size();
			const auto result = std::from_chars(name.data() + 3, end, hash, 16);
			return result.ec == std::errc{} && result.ptr == end ? std::optional(hash) : std::nullopt;
		}

		std::string dvar_type_name(const game::dvar_t_IW9* dvar)
		{
			switch (dvar->type)
			{
			case game::DVAR_TYPE_BOOL:
				return "bool";
			case game::DVAR_TYPE_FLOAT:
				return "float";
			case game::DVAR_TYPE_FLOAT_2:
				return "vec2";
			case game::DVAR_TYPE_FLOAT_3:
				return "vec3";
			case game::DVAR_TYPE_FLOAT_4:
				return "vec4";
			case game::DVAR_TYPE_INT:
				return "int";
			case game::DVAR_TYPE_STRING:
				return "string";
			default:
				return std::format("type {}", dvar->type);
			}
		}

		void report_dvar_after_execution(const std::string& name, const std::uint64_t hash, const bool setter, const bool query)
		{
			const auto* dvar = game::Dvar_FindVarByName_IW9(hash);
			scheduler::once([=, before = dvar ? format_dvar_value(dvar) : "<none>"]()
			{
				const auto* current = game::Dvar_FindVarByName_IW9(hash);
				if (!current)
				{
					printf("unknown %s: %s\n", setter ? "dvar" : "command or dvar", name.data());
					return;
				}

				const auto after = format_dvar_value(current);
				const auto type = dvar_type_name(current);
				if (query || before == after)
					printf("%s = %s [%s]%s\n", name.data(), after.data(), type.data(), query ? "" : " (unchanged)");
				else
					printf("%s: %s -> %s [%s]\n", name.data(), before.data(), after.data(), type.data());
			}, scheduler::main);
		}

		std::string prepare_command(std::string command)
		{
			const auto tokens = tokenize(command);
			const auto setter = !tokens.empty() && is_dvar_setter(tokens[0].text);
			const std::size_t name_index = setter ? 1 : 0;
			if (tokens.size() <= name_index || tokens[name_index].text.empty() || (!setter && is_registered_command(tokens[0].text)))
				return command;

			const auto& [name, begin, end] = tokens[name_index];
			if (const auto hash = dvar_hash(name))
			{
				report_dvar_after_execution(name, *hash, setter, !setter && tokens.size() == 1);
				command.replace(begin, end - begin, std::format("#x3{:X}", *hash));
			}

			return command;
		}

		void read_console_input()
		{
			for (std::string line; std::getline(std::cin, line);)
			{
				if (!line.empty())
					scheduler::once([line] { execute(line); }, scheduler::main);
			}
		}

		void start_console_input()
		{
			FILE* stream;
			static auto started = false;
			if (started || !GetConsoleWindow() || freopen_s(&stream, "CONIN$", "r", stdin) != 0)
				return;

			started = true;
			SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);
			utils::thread::create_named_thread("Console Input", read_console_input).detach();
		}

		void main_handler()
		{
			const auto command = utils::string::to_lower(game::Cmd_Argv(0));
			if (handlers.find(command) != handlers.end())
			{
#ifdef _DEBUG
				printf("handling %s\n", command.c_str());
#endif
				handlers[command]();
			}
		}
	}

	void ensure_console()
	{
		if (GetConsoleWindow() || !AllocConsole())
		{
			return;
		}

		FILE* stream;
		freopen_s(&stream, "CONOUT$", "w", stdout);
		freopen_s(&stream, "CONOUT$", "w", stderr);
		setvbuf(stdout, nullptr, _IONBF, 0);

		start_console_input();
	}

	std::string format_dvar_value(const game::dvar_t_IW9* dvar)
	{
		const auto& value = dvar->current;
		switch (dvar->type)
		{
		case game::DVAR_TYPE_BOOL:
			return value.enabled ? "1" : "0";
		case game::DVAR_TYPE_FLOAT:
			return std::format("{}", value.value);
		case game::DVAR_TYPE_FLOAT_2:
			return std::format("{} {}", value.vector[0], value.vector[1]);
		case game::DVAR_TYPE_FLOAT_3:
			return std::format("{} {} {}", value.vector[0], value.vector[1], value.vector[2]);
		case game::DVAR_TYPE_FLOAT_4:
			return std::format("{} {} {} {}", value.vector[0], value.vector[1], value.vector[2], value.vector[3]);
		case game::DVAR_TYPE_INT:
			return std::to_string(value.integer);
		case game::DVAR_TYPE_STRING:
			return std::format("\"{}\"", value.string ? value.string : "");
		default:
			return std::format("0x{:X}", value.unsignedInt64);
		}
	}

	void add_raw(const char* name, void (*callback)())
	{
		game::Cmd_AddCommandInternal(name, callback, utils::memory::get_allocator()->allocate<game::cmd_function_s>());
	}

	void add(const char* name, const std::function<void()>& callback)
	{
		const auto command = utils::string::to_lower(name);

		if (handlers.find(command) == handlers.end())
			add_raw(name, main_handler);

		handlers[command] = callback;
	}

	void execute(const std::string& line)
	{
		if (!can_execute_commands())
			return;

		std::string prepared;
		for (const auto& command : split_commands(line))
			prepared += (prepared.empty() ? "" : ";") + prepare_command(command);

		cbuf_add_text(prepared);
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{

			if (game::is_t10() || game::is_sat())
			{
				batch.add(SETUP_POINTER(game::SV_CmdsMP_RequestMapRestart),
					"48 89 5C 24 20 55 56 57 48 8D 6C 24 ? 48 81 EC ? ? ? ? 48 8B 05 ? ? ? ? 48 33 C4 48 89 45 ? "
					"41 0F B6 F0 0F B6 FA 0F B6 D9 E8");

				static constexpr auto add_command_internal = "48 89 5C 24 08 4C 8B 15 ? ? ? ? 48 8B DA 4C 8B D9 4D 85 D2 74";
				batch.add(SETUP_POINTER(game::Cmd_AddCommandInternal), add_command_internal);
				batch.add(SETUP_POINTER(game::s_cmd_functions), add_command_internal, SETUP_MOD(add(8).rip()));

				batch.add(SETUP_POINTER(game::cmd_args), "48 63 05 ? ? ? ? 48 8D ? ? ? ? ? 83 7C ? 44",
					SETUP_MOD(add(3).rip()));

				batch.add(SETUP_POINTER(game::GScr_EndLobby), "4C 8B DC 55 53 57 48 8B EC 48 83 EC ? 48 8B 1D");
			}

			if (game::is_sat())
			{
				static constexpr auto end_lobby_cbuf_text =
					"B9 24 00 00 00 E8 ? ? ? ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 8B ? 48 63 83 ? ? ? ? 44 8D ? ? 44 3B 83 ? ? ? ? 7D ? "
					"44 8D ? 01 4D 63 C0 48 8D 0C 03 48 8D 15 ? ? ? ? E8 ? ? ? ? 01 ? ? ? ? ? B9 24 00 00 00 48 83 C4 ? 5F 5B 5D E9";
				batch.add(SETUP_POINTER(game::GScr_EndLobby_cbuf_text_strlen), end_lobby_cbuf_text, SETUP_MOD(add(13)));
				batch.add(SETUP_POINTER(game::GScr_EndLobby_cbuf_text_memcpy), end_lobby_cbuf_text, SETUP_MOD(add(58)));
				return;
			}

			if (game::is_t10())
			{
				static constexpr auto end_lobby_cbuf_text =
					"B9 25 00 00 00 E8 ? ? ? ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 8B ? 48 63 83 ? ? ? ? 44 8D ? ? 44 3B 83 ? ? ? ? 7D ? "
					"44 8D ? 01 4D 63 C0 48 8D 0C 03 48 8D 15 ? ? ? ? E8 ? ? ? ? 01 ? ? ? ? ? B9 25 00 00 00 48 83 C4 ? 5F 5B 5D E9";
				batch.add(SETUP_POINTER(game::GScr_EndLobby_cbuf_text_strlen), end_lobby_cbuf_text, SETUP_MOD(add(13)));
				batch.add(SETUP_POINTER(game::GScr_EndLobby_cbuf_text_memcpy), end_lobby_cbuf_text, SETUP_MOD(add(58)));
				return;
			}

			batch.add(SETUP_POINTER(game::SV_CmdsMP_RequestMapRestart),
				"40 55 53 57 48 8D 6C 24 ? 48 81 EC ? ? 00 00 48 8B 05 ? ? ? ? 48 33 C4 48 89 45 ? 0F");

			batch.add(SETUP_POINTER(game::Cmd_AddCommandInternal),
				"4C 8D 05 ? ? ? ? 48 8D 15 ? ? 00 00 48 8D 0D ? ? ? ? E8 ? ? ? 00",
				SETUP_MOD(add(22).rip()));

			batch.add(SETUP_POINTER(game::cmd_args),
				"48 63 ? ? ? ? ? 48 8d ? ? ? ? ? 83 ? ? ? ? 7C 44",
				SETUP_MOD(add(3).rip()));

			batch.add(SETUP_POINTER(game::s_cmd_functions), "48 89 5C 24 ? 4C 8B 15", SETUP_MOD(add(8).rip()));

			batch.add(SETUP_POINTER(game::GScr_EndLobby),"40 55 53 57 48 8D 6C 24 ? 48 81 EC ? ? ? ? 48 8B 1D");

			static constexpr auto end_lobby_cbuf_text =
				"B9 25 00 00 00 E8 ? ? ? ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 8B ? 48 63 83 ? ? ? ? 44 8D ? ? 44 3B 83 ? ? ? ? 7D ? "
				"44 8D ? 01 4D 63 C0 48 8D 0C 03 48 8D 15 ? ? ? ? E8 ? ? ? ? 01 ? ? ? ? ? B9 25 00 00 00 48 81 C4 ? ? ? ? 5F 5B 5D E9";
			batch.add(SETUP_POINTER(game::GScr_EndLobby_cbuf_text_strlen), end_lobby_cbuf_text, SETUP_MOD(add(13)));
			batch.add(SETUP_POINTER(game::GScr_EndLobby_cbuf_text_memcpy), end_lobby_cbuf_text, SETUP_MOD(add(58)));
		}

		void post_start() override
		{
			SetConsoleTitleA("neura (cicada) engine");
			printf("neura (cicada) patch started!\n");
		}

		void post_unpack() override
		{
			add("map_restart", []()
			{
				game::SV_CmdsMP_RequestMapRestart(true, false, false);
			});

			if (game::is_jup())
			{
				start_console_input();

				add("mainmenu", []()
				{
					execute("luiOpenMenu MainMenuOffline");
				});
			}

			if (game::is_t10())
			{
				add("privatematch", []()
				{
					execute("setgamemode mp;xstartprivateparty;luiOpenMenu privatematchlobby;xstartlobby_patched");
				});
			}
		}
	};
}

REGISTER_COMPONENT(command::component)
