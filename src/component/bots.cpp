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
		std::unordered_set<std::string> bot_names{};
		std::unordered_set<std::string> handed_out_names{};
		bool bot_names_loaded = false;

		void* SV_BotGetRandomNameRange = nullptr;
		utils::hook::detour SV_BotGetRandomNameRange_hook;

		game::SvClient** SvClient_ms_clients = nullptr;
		std::uint32_t* SvClient_ms_clientCount = nullptr;

		std::uint32_t client_gentity_offset = 0;
		std::uint32_t gentity_gclient_offset = 0;
		std::uint32_t gclient_name_offset = 0;

		void load_bot_data()
		{
			bot_names.clear();
			bot_names_loaded = true;

			std::string bots_content;
			for (const auto* path : { "cicada/bots.txt", "neura/bots.txt", "bots.txt" })
			{
				if (utils::io::read_file(path, &bots_content))
				{
					break;
				}
			}

			for (auto& name : utils::string::split(bots_content, '\n'))
			{
				name = utils::string::replace(name, "\r", "");
				if (name.size() > 31)
				{
					name.resize(31);
				}

				if (!name.empty())
				{
					bot_names.emplace(name);
				}
			}

			printf("loaded %d bot names\n", static_cast<int>(bot_names.size()));
		}

		std::span<game::SvClient*> get_clients()
		{
			if (!SvClient_ms_clients || !SvClient_ms_clientCount)
			{
				return {};
			}

			return { SvClient_ms_clients, *SvClient_ms_clientCount };
		}

		bool client_connected(const game::SvClient* client)
		{
			return client && client->state != game::CS_FREE;
		}

		std::uint8_t* read_pointer(void* base, const std::uint32_t offset)
		{
			return *reinterpret_cast<std::uint8_t**>(static_cast<std::uint8_t*>(base) + offset);
		}

		const char* get_client_name(game::SvClient* client)
		{
			if (!client_connected(client))
			{
				return nullptr;
			}

			const auto gentity = read_pointer(client, client_gentity_offset);
			const auto gclient = gentity ? read_pointer(gentity, gentity_gclient_offset) : nullptr;
			return gclient ? reinterpret_cast<const char*>(gclient + gclient_name_offset) : nullptr;
		}

		bool name_in_use(const std::string& name)
		{
			static auto* sv_running = game::Dvar_FindVarByName_IW9(game::iw9::hash_dvar("sv_running"));
			return game::dvar_is_enabled_safe(sv_running) && std::ranges::any_of(get_clients(), [&](game::SvClient* client)
			{
				const auto* client_name = get_client_name(client);
				return client_name && _stricmp(client_name, name.data()) == 0;
			});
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
					if (!name_in_use(entry) && !handed_out_names.contains(entry))
					{
						handed_out_names.emplace(entry);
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

		// SAT adds a flag after the xuid, so we just template those args
		template <typename... Args>
		void* SV_ClientMP_ConnectBot_call(void* result, const char* name, const int headModelIndex, const int bodyModelIndex, Args... args)
		{
			if (name && !bot_names.contains(name))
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
			if (dvar)
			{
				game::Dvar_SetBool_Internal_IW9(dvar, false, 0);
				dvar->reset.enabled = false;
			}
		}
	}

	int connected_client_count()
	{
		return static_cast<int>(std::ranges::count_if(get_clients(), client_connected));
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			static const auto& game_ = identification::game::get_target_game().client_name;

			if (game_ == "sat-mod"s)
			{
				batch.add(SETUP_POINTER(game::SV_ClientMP_ConnectBot),
					"40 88 6C 24 28 48 89 5C 24 20 E8 ? ? ? ? 48 8D 3D ? ? ? ? 8B 48 08 8B C1 C1 E8 10", SETUP_MOD(add(11).rip()));

				static constexpr auto bot_name_check =
					"8B 3D ? ? ? ? ? ? ? ? ? ? ? ? 85 FF 0F 8E ? ? ? ? 4C 8D 3D ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? "
					"4D 8B 04 F7 41 80 78 08 07 0F 85 ? ? ? ? 4D 85 F6 74 ? 49 8B 06 49 8B 88 ? ? ? ? 0F B7 00 66 39 01 0F 84";
				batch.add(SETUP_POINTER(SvClient_ms_clientCount), bot_name_check, SETUP_MOD(add(2).rip()));
				batch.add(SETUP_POINTER(SvClient_ms_clients), bot_name_check, SETUP_MOD(add(25).rip()));
				batch.add(SETUP_OFFSET(client_gentity_offset), bot_name_check, SETUP_OFFSET_MOD(add(67).as<std::uint32_t&>()));
				batch.add(SETUP_OFFSET(gentity_gclient_offset), bot_name_check, SETUP_OFFSET_MOD(add(126).as<std::uint32_t&>()));
				batch.add(SETUP_OFFSET(gclient_name_offset), bot_name_check, SETUP_OFFSET_MOD(add(133).as<std::uint32_t&>()));

				return;
			}

			batch.add(SETUP_POINTER(game::SV_ClientMP_ConnectBot), "E8 ? ? ? ? 48 8D 3D ? ? ? ? 48 8B 48 08 48 8B C1",
				GRAB_CALL);

			if (game_ == "t10-mod"s)
			{
				batch.add(SETUP_POINTER(SV_BotGetRandomNameRange),
					"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 40 "
					"45 8B F9 4D 8B E0 44 8B F2 8B E9 85 C9 0F 88");

				static constexpr auto bot_name_check =
					"44 8B 05 ? ? ? ? ? ? ? ? ? ? ? ? 45 85 C0 0F 8E ? ? ? ? 4C 8D 3D ? ? ? ? ? ? ? ? ? ? ? ? ? ? "
					"49 8B 14 F7 80 7A 08 ? 0F 85 ? ? ? ? 4D 85 F6 74 ? 49 8B 06 48 8B 8A ? ? ? ? 0F B7 00 66 39 01 "
					"0F 84 ? ? ? ? 48 8B 82 ? ? ? ? 48 C7 C3 FF FF FF FF 48 8B B8 ? ? ? ? ? ? 48 FF C3 80 BC 1F ? ? ? ? 00 75";
				batch.add(SETUP_POINTER(SvClient_ms_clientCount), bot_name_check, SETUP_MOD(add(3).rip()));
				batch.add(SETUP_POINTER(SvClient_ms_clients), bot_name_check, SETUP_MOD(add(27).rip()));
				batch.add(SETUP_OFFSET(client_gentity_offset), bot_name_check, SETUP_OFFSET_MOD(add(66).as<std::uint32_t&>()));
				batch.add(SETUP_OFFSET(gentity_gclient_offset), bot_name_check, SETUP_OFFSET_MOD(add(99).as<std::uint32_t&>()));
				batch.add(SETUP_OFFSET(gclient_name_offset), bot_name_check, SETUP_OFFSET_MOD(add(111).as<std::uint32_t&>()));

				return;
			}

			// JUP
			batch.add(SETUP_POINTER(SV_BotGetRandomNameRange),
				"4C 89 44 24 18 53 57 41 55 41 57 48 83 EC 48 45 8B E9 49 8B F8 8B DA 44 8B F9 85 C9 0F 88 ? ? ? ? 48 8B 0D");

			static constexpr auto bot_name_check =
				"8B 1D ? ? ? ? 85 DB 0F 8E ? ? ? ? 4C 8D 25 ? ? ? ? ? ? "
				"8B C6 49 8B 0C C4 80 79 08 ? 72 ? 48 8B 89 ? ? ? ? 48 85 C9 74 ? 0F B7 07 66 39 01 74 ? "
				"48 8B 89 ? ? ? ? 49 8D 97 ? ? ? ? 48 81 C1 ? ? ? ? E8";
			batch.add(SETUP_POINTER(SvClient_ms_clientCount), bot_name_check, SETUP_MOD(add(2).rip()));
			batch.add(SETUP_POINTER(SvClient_ms_clients), bot_name_check, SETUP_MOD(add(17).rip()));
			batch.add(SETUP_OFFSET(client_gentity_offset), bot_name_check, SETUP_OFFSET_MOD(add(38).as<std::uint32_t&>()));
			batch.add(SETUP_OFFSET(gentity_gclient_offset), bot_name_check, SETUP_OFFSET_MOD(add(58).as<std::uint32_t&>()));
			batch.add(SETUP_OFFSET(gclient_name_offset), bot_name_check, SETUP_OFFSET_MOD(add(65).as<std::uint32_t&>()));
		}

		void post_unpack() override
		{
			load_bot_data();

			g_main_mp_shutdowngame_hook.create(game::G_MainMP_ShutdownGame, g_main_mp_shutdowngame_stub);

			if (identification::game::get_target_game().client_name == "sat-mod"s)
			{
				SV_ClientMP_ConnectBot_hook.create(game::SV_ClientMP_ConnectBot, SV_ClientMP_ConnectBot_call<std::uint64_t, bool>);
			}
			else
			{
				SV_ClientMP_ConnectBot_hook.create(game::SV_ClientMP_ConnectBot, SV_ClientMP_ConnectBot_call<std::uint64_t>);
			}

			if (SV_BotGetRandomNameRange)
			{
				SV_BotGetRandomNameRange_hook.create(SV_BotGetRandomNameRange, SV_BotGetRandomNameRange_stub);
			}

			scheduler::once(hide_bot_tag, scheduler::main, 1s);
		}
	};
}

REGISTER_COMPONENT(bots::component)
