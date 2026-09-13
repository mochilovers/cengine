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
		constexpr size_t max_bot_name_length = 31;

		std::vector<std::string> bot_names{};
		bool bot_names_loaded = false;
		std::vector<std::string> handed_out_names{};

		// SV_BotGetRandomName core: writes a stringtable row into out and dedupes against connected clients
		void* SV_BotGetRandomNameRange = nullptr;
		utils::hook::detour SV_BotGetRandomNameRange_hook;

		// Bot_ThinkRoundRobin client loop; all offsets below are read from its instructions at runtime
		void* bot_name_dedupe_loop = nullptr;

		struct
		{
			void** clients = nullptr;
			int* client_count = nullptr;
			std::uint32_t gentity = 0;
			std::uint32_t gclient = 0;
			std::uint32_t name = 0;
			int (*stricmp)(const char*, const char*) = nullptr;

			bool valid() const
			{
				return clients && client_count && gentity && gclient && name && stricmp;
			}
		} client_layout;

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
				if (name.size() > max_bot_name_length)
				{
					name.resize(max_bot_name_length);
				}

				if (!name.empty())
				{
					bot_names.emplace_back(name);
				}
			}

			printf("loaded %d custom bot names\n", static_cast<int>(bot_names.size()));
		}

		bool resolve_client_layout()
		{
			if (!bot_name_dedupe_loop)
			{
				return false;
			}

			const auto loop = static_cast<std::uint8_t*>(bot_name_dedupe_loop);

			client_layout.gentity = *reinterpret_cast<std::uint32_t*>(loop + 15);
			client_layout.gclient = *reinterpret_cast<std::uint32_t*>(loop + 35);
			client_layout.name = *reinterpret_cast<std::uint32_t*>(loop + 42);
			client_layout.stricmp = memory::scanned_result<void>(loop + 53).add(1).rip().as<decltype(client_layout.stricmp)>();

			for (auto p = loop - 3; p >= loop - 32; --p)
			{
				if (!client_layout.clients && p[0] == 0x4C && p[1] == 0x8D && p[2] == 0x25)
				{
					client_layout.clients = memory::scanned_result<void>(p + 3).rip().as<void**>();
				}
				else if (!client_layout.client_count && p[0] == 0x8B && p[1] == 0x1D)
				{
					client_layout.client_count = memory::scanned_result<void>(p + 2).rip().as<int*>();
				}
			}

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

		// svs.clients keeps stale connected flags after a match ends, so lobby lookups must skip them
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
				if (current && client_layout.stricmp(current, name.data()) == 0)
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
				printf("bots: name request rows %d-%d -> %s\n", first_row, last_row, out);
				return out;
			}

			const auto name = SV_BotGetRandomNameRange_hook.invoke<const char*>(first_row, last_row, out, out_size);
			printf("bots: name request rows %d-%d -> engine %s\n", first_row, last_row, name ? name : "(null)");
			return name;
		}

		utils::hook::detour SV_ClientMP_ConnectBot_hook;
		void* SV_ClientMP_ConnectBot_call(void* result, const char* name, const int headModelIndex, const int bodyModelIndex, __int64 xuid)
		{
			if (!is_custom_name(name))
			{
				if (const auto custom = pick_bot_name())
				{
					name = custom;
				}
			}

			return call_spoofer::spoof_hook_invoke<void*>(SV_ClientMP_ConnectBot_hook, result, name, headModelIndex, bodyModelIndex, xuid);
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
			const auto dvar = reinterpret_cast<game::dvar_t_IW9*>(game::Dvar_FindVarByName_IW9(game::iw9::hash_dvar("com_showBotTag")));
			if (dvar && dvar->current.enabled)
			{
				game::Dvar_SetBool_Internal_IW9(reinterpret_cast<game::dvar_t*>(dvar), false, 0);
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
			batch.add(SETUP_POINTER(game::SV_ClientMP_ConnectBot), "E8 ? ? ? ? 48 8D 3D ? ? ? ? 48 8B 48 08 48 8B C1", 
				GRAB_CALL);
			batch.add(SETUP_POINTER(SV_BotGetRandomNameRange),
				"4C 89 44 24 18 53 57 41 55 41 57 48 83 EC 48 45 8B E9 49 8B F8 8B DA 44 8B F9 85 C9 0F 88 ? ? ? ? 48 8B 0D");
			batch.add(SETUP_POINTER(bot_name_dedupe_loop),
				"8B C6 49 8B 0C C4 80 79 08 ? 72 ? 48 8B 89 ? ? ? ? 48 85 C9 74 ? 0F B7 07 66 39 01 74 ? 48 8B 89 ? ? ? ? 49 8D 97 ? ? ? ? 48 81 C1 ? ? ? ? E8");
		}

		void post_unpack() override
		{
			if (!resolve_client_layout())
			{
				printf("bots: client layout unresolved, name dedupe against connected clients disabled\n");
			}

			load_bot_data();

			g_main_mp_shutdowngame_hook.create(game::G_MainMP_ShutdownGame, g_main_mp_shutdowngame_stub);
			SV_ClientMP_ConnectBot_hook.create(game::SV_ClientMP_ConnectBot, SV_ClientMP_ConnectBot_call);

			if (SV_BotGetRandomNameRange)
			{
				SV_BotGetRandomNameRange_hook.create(SV_BotGetRandomNameRange, SV_BotGetRandomNameRange_stub);
			}

			scheduler::loop(hide_bot_tag, scheduler::main, 1s);
		}
	};
}

REGISTER_COMPONENT(bots::component)
