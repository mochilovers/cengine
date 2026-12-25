#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "bots.hpp"
#include "command.hpp"
#include "scheduler.hpp"
#include "call_spoofer.hpp"

#include "game/game.hpp"
#include <identification/game.hpp>

#include <utils/hook.hpp>
#include <utils/string.hpp>
#include <utils/io.hpp>

namespace bots
{
	namespace
	{
		constexpr size_t MAX_BOT_NAME_LENGTH = 31;

		std::vector<std::string> bot_names{};
		bool bot_names_loaded = false;
		std::vector<std::string> handed_out_names{};

		void* SV_BotGetRandomNameRange = nullptr;
		utils::hook::detour SV_BotGetRandomNameRange_hook;

		void* bot_name_dedupe_loop = nullptr;

		struct
		{
			void** clients = nullptr;
			int* client_count = nullptr;
			std::uint32_t gentity = 0;
			std::uint32_t gclient = 0;
			std::uint32_t name = 0;

			bool valid() const
			{
				return clients && client_count && gentity && gclient && name;
			}
		} client_layout;

		struct dedupe_site
		{
			std::uint32_t gentity;
			std::uint32_t gclient;
			std::uint32_t name;
			std::string_view clients_opcode;
			std::string_view count_opcode;
			std::uint32_t scan_back;
		};

		constexpr dedupe_site jup_dedupe_site{ 15, 35, 42, "\x4C\x8D\x25", "\x8B\x1D", 32 };
		constexpr dedupe_site t10_dedupe_site{ 0x19, 0x3A, 0x47, "\x4C\x8D\x3D", "\x44\x8B\x05", 0x30 };
		constexpr dedupe_site sat_dedupe_site{ 0x1A, 0x55, 0x5C, "\x4C\x8D\x3D", "\x8B\x3D", 0x30 };

		const dedupe_site* dedupe = &jup_dedupe_site;

		template <typename T>
		T* find_rip_operand_before(std::uint8_t* site, const std::string_view opcode, const std::uint32_t scan_back)
		{
			for (auto* p = site - opcode.size(); p >= site - scan_back; --p)
			{
				if (std::memcmp(p, opcode.data(), opcode.size()) == 0)
				{
					return memory::scanned_result<void>(p + opcode.size()).rip().as<T*>();
				}
			}

			return nullptr;
		}

		void load_bot_data()
		{
			bot_names.clear();
			bot_names_loaded = true;

			std::string bots_content;
			if (!utils::io::read_file("neura/bots.txt", &bots_content) && !utils::io::read_file("bots.txt", &bots_content))
			{
				return;
			}

			for (auto& name : utils::string::split(bots_content, '\n'))
			{
				name = utils::string::replace(name, "\r", "");
				if (name.size() > MAX_BOT_NAME_LENGTH)
				{
					name.resize(MAX_BOT_NAME_LENGTH);
				}

				if (!name.empty())
				{
					bot_names.emplace_back(name);
				}
			}

			printf("loaded %d bot names\n", static_cast<int>(bot_names.size()));
		}

		bool resolve_client_layout()
		{
			if (!bot_name_dedupe_loop)
			{
				return false;
			}

			const auto loop = static_cast<std::uint8_t*>(bot_name_dedupe_loop);
			client_layout.gentity = *reinterpret_cast<std::uint32_t*>(loop + dedupe->gentity);
			client_layout.gclient = *reinterpret_cast<std::uint32_t*>(loop + dedupe->gclient);
			client_layout.name = *reinterpret_cast<std::uint32_t*>(loop + dedupe->name);
			client_layout.clients = find_rip_operand_before<void*>(loop, dedupe->clients_opcode, dedupe->scan_back);
			client_layout.client_count = find_rip_operand_before<int>(loop, dedupe->count_opcode, dedupe->scan_back);

			return client_layout.valid();
		}

		bool client_connected(void* client)
		{
			return client && static_cast<std::uint8_t*>(client)[8] != 0;
		}

		const char* client_name(void* client)
		{
			if (!client_connected(client))
			{
				return nullptr;
			}

			const auto base = static_cast<std::uint8_t*>(client);

			const auto gentity = *reinterpret_cast<std::uint8_t**>(base + client_layout.gentity);
			if (!gentity)
			{
				return nullptr;
			}

			const auto gclient = *reinterpret_cast<std::uint8_t**>(gentity + client_layout.gclient);
			if (!gclient)
			{
				return nullptr;
			}

			return reinterpret_cast<const char*>(gclient + client_layout.name);
		}

		bool server_running()
		{
			static game::dvar_t_IW9* sv_running = nullptr;
			if (!sv_running)
			{
				sv_running = reinterpret_cast<game::dvar_t_IW9*>(game::Dvar_FindVarByName_IW9(game::iw9::hash_dvar("sv_running")));
			}

			return game::dvar_is_enabled_safe(sv_running);
		}

		bool name_in_use(const std::string& name)
		{
			if (!client_layout.valid() || !server_running())
			{
				return false;
			}

			const auto count = *client_layout.client_count;
			for (auto i = 0; i < count; ++i)
			{
				const auto client = client_layout.clients[i];
				if (!client)
				{
					continue;
				}

				const auto current = client_name(client);
				if (current && _stricmp(current, name.data()) == 0)
				{
					return true;
				}
			}

			return false;
		}

		bool is_custom_name(const char* name)
		{
			return name && std::ranges::any_of(bot_names, [&](const std::string& entry)
			{
				return _stricmp(entry.data(), name) == 0;
			});
		}

		bool handed_out(const std::string& name)
		{
			return std::ranges::find(handed_out_names, name) != handed_out_names.end();
		}

		const char* pick_bot_name()
		{
			if (!bot_names_loaded)
			{
				load_bot_data();
			}

			if (bot_names.empty())
			{
				return nullptr;
			}

			for (auto pass = 0; pass < 2; ++pass)
			{
				for (const auto& entry : bot_names)
				{
					if (!name_in_use(entry) && !handed_out(entry))
					{
						handed_out_names.push_back(entry);
						return utils::string::va("%s", entry.data());
					}
				}

				handed_out_names.clear();
			}

			return nullptr;
		}

		const char* SV_BotGetRandomNameRange_stub(const int first_row, const int last_row, char* out, const int out_size)
		{
			if (const auto custom = pick_bot_name())
			{
				strncpy_s(out, out_size, custom, _TRUNCATE);
				return out;
			}

			return SV_BotGetRandomNameRange_hook.invoke<const char*>(first_row, last_row, out, out_size);
		}

		utils::hook::detour SV_ClientMP_ConnectBot_hook;

		// SAT adds a flag after the xuid
		template <typename... Args>
		void* SV_ClientMP_ConnectBot_call(void* result, const char* name, const int headModelIndex, const int bodyModelIndex, Args... args)
		{
			if (!is_custom_name(name))
			{
				if (const auto custom = pick_bot_name())
				{
					name = custom;
				}
			}

			return call_spoofer::spoof_hook_invoke<void*>(SV_ClientMP_ConnectBot_hook, result, name, headModelIndex, bodyModelIndex, args...);
		}

		utils::hook::detour g_main_mp_shutdowngame_hook;
		void g_main_mp_shutdowngame_stub(bool full_clear)
		{
			bot_names_loaded = false;
			handed_out_names.clear();
			g_main_mp_shutdowngame_hook.invoke<void>(full_clear);
		}

		void hide_bot_tag()
		{
			auto* dvar = game::Dvar_FindVarByName_IW9(game::iw9::hash_dvar("com_showBotTag"));
			if (dvar && dvar->current.enabled)
			{
				game::Dvar_SetBool_Internal_IW9(dvar, false, 0);
			}
		}
	}

	int connected_client_count()
	{
		if (!client_layout.valid())
		{
			return 0;
		}

		auto connected = 0;
		const auto count = *client_layout.client_count;
		for (auto i = 0; i < count; ++i)
		{
			connected += client_connected(client_layout.clients[i]) ? 1 : 0;
		}

		return connected;
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			static const auto& game_ = identification::game::get_target_game().client_name;

			// SAT inlines SV_BotGetRandomNameRange, renaming in SV_ClientMP_ConnectBot covers it
			if (game_ == "sat-mod"s)
			{
				dedupe = &sat_dedupe_site;

				batch.add(SETUP_POINTER(game::SV_ClientMP_ConnectBot),
					"40 88 6C 24 28 48 89 5C 24 20 E8 ? ? ? ? 48 8D 3D ? ? ? ? 8B 48 08 8B C1 C1 E8 10", SETUP_MOD(add(11).rip()));
				batch.add(SETUP_POINTER(bot_name_dedupe_loop),
					"4D 8B 04 F7 41 80 78 08 07 0F 85 ? ? ? ? 4D 85 F6 74 ? 49 8B 06 49 8B 88 ? ? ? ? 0F B7 00 66 39 01 0F 84");
				return;
			}

			batch.add(SETUP_POINTER(game::SV_ClientMP_ConnectBot), "E8 ? ? ? ? 48 8D 3D ? ? ? ? 48 8B 48 08 48 8B C1",
				GRAB_CALL);

			if (game_ == "t10-mod"s)
			{
				dedupe = &t10_dedupe_site;

				batch.add(SETUP_POINTER(SV_BotGetRandomNameRange),
					"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 40 "
					"45 8B F9 4D 8B E0 44 8B F2 8B E9 85 C9 0F 88");
				batch.add(SETUP_POINTER(bot_name_dedupe_loop),
					"49 8B 14 F7 80 7A 08 ? 0F 85 ? ? ? ? 4D 85 F6 74 ? 49 8B 06 48 8B 8A ? ? ? ? 0F B7 00 66 39 01 "
					"0F 84 ? ? ? ? 48 8B 82 ? ? ? ? 48 C7 C3 FF FF FF FF 48 8B B8 ? ? ? ? ? ? 48 FF C3 80 BC 1F ? ? ? ? 00 75");
				return;
			}

			batch.add(SETUP_POINTER(SV_BotGetRandomNameRange),
				"4C 89 44 24 18 53 57 41 55 41 57 48 83 EC 48 45 8B E9 49 8B F8 8B DA 44 8B F9 85 C9 0F 88 ? ? ? ? 48 8B 0D");
			batch.add(SETUP_POINTER(bot_name_dedupe_loop),
				"8B C6 49 8B 0C C4 80 79 08 ? 72 ? 48 8B 89 ? ? ? ? 48 85 C9 74 ? 0F B7 07 66 39 01 74 ? 48 8B 89 ? ? ? ? 49 8D 97 ? ? ? ? 48 81 C1 ? ? ? ? E8");
		}

		void post_unpack() override
		{
			resolve_client_layout();
			load_bot_data();

			g_main_mp_shutdowngame_hook.create(game::G_MainMP_ShutdownGame, g_main_mp_shutdowngame_stub);

			if (dedupe == &sat_dedupe_site)
				SV_ClientMP_ConnectBot_hook.create(game::SV_ClientMP_ConnectBot, SV_ClientMP_ConnectBot_call<std::uint64_t, bool>);
			else
				SV_ClientMP_ConnectBot_hook.create(game::SV_ClientMP_ConnectBot, SV_ClientMP_ConnectBot_call<std::uint64_t>);

			if (SV_BotGetRandomNameRange)
			{
				SV_BotGetRandomNameRange_hook.create(SV_BotGetRandomNameRange, SV_BotGetRandomNameRange_stub);
			}

			scheduler::loop(hide_bot_tag, scheduler::main, 1s);
		}
	};
}

REGISTER_COMPONENT(bots::component)
