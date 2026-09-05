#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "command.hpp"
#include "scheduler.hpp"
//#include "scripting.hpp"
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
		utils::hook::detour get_bot_name_hook;
		std::vector<std::string> bot_names{};

		void load_bot_data()
		{
			std::string bots_content;
			if (!utils::io::read_file("neura/bots.txt", &bots_content) || !utils::io::read_file("bots.txt", &bots_content))
			{
				// add cool people n contributors
				bot_names = {
					"mjkzy", "ethan", "blue"
				};

				return;
			}

			auto names = utils::string::split(bots_content, '\n');

			printf("loading %d custom bot names...\n", static_cast<int>(names.size()));

			for (auto& name : names)
			{
				name = utils::string::replace(name, "\r", "");
				if (!name.empty())
				{
					bot_names.emplace_back(name);
				}
			}
		}

		size_t bot_id = 0;

		const char* get_random_bot_name()
		{
			if (bot_names.empty())
			{
				load_bot_data();
			}

			// only use bot names once, no dupes in names
			if (!bot_names.empty() && bot_id < bot_names.size())
			{
				bot_id %= bot_names.size();
				const auto& entry = bot_names.at(bot_id++);
				return utils::string::va("%.*s", static_cast<int>(entry.size()), entry.data());
			}

			return call_spoofer::spoof_hook_invoke<const char*>(get_bot_name_hook);
		}

		utils::hook::detour sv_kick_client_num_hook;
		void sv_kick_client_num_stub(const int client_num, const char* reason, bool kicked_for_inactivity)
		{
			if (!strcmp(reason, "EXE_PLAYERKICKED_BOT_BALANCE"))
			{
				return;
			}

			sv_kick_client_num_hook.invoke<void>(client_num, reason, kicked_for_inactivity);
		}

		utils::hook::detour SV_ClientMP_ConnectBot_hook;
		void* SV_ClientMP_ConnectBot_call(void* result, const char* name, const int headModelIndex, const int bodyModelIndex, __int64 lol)
		{
			if (bot_names.empty())
			{
				load_bot_data();
			}

			// only use bot names once, no dupes in names
			if (!bot_names.empty() && bot_id < bot_names.size())
			{
				bot_id %= bot_names.size();
				const auto& entry = bot_names.at(bot_id++);
				name = utils::string::va("%.*s", static_cast<int>(entry.size()), entry.data());
			}

			return call_spoofer::spoof_hook_invoke<void*>(SV_ClientMP_ConnectBot_hook, result, name, headModelIndex, bodyModelIndex, lol);
		}

		std::vector<std::function<void(bool, bool)>> shutdown_callbacks;

		void on_shutdown(const std::function<void(bool, bool)>& callback)
		{
			shutdown_callbacks.push_back(callback);
		}

		utils::hook::detour g_main_mp_shutdowngame_hook;

		void g_main_mp_shutdowngame_stub(bool full_clear)
		{
			for (const auto& callback : shutdown_callbacks)
			{
				callback(full_clear, false);
			}

			g_main_mp_shutdowngame_hook.invoke<void>(full_clear);

			for (const auto& callback : shutdown_callbacks)
			{
				callback(full_clear, true);
			}
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			batch.add(SETUP_POINTER(game::SV_ClientMP_ConnectBot), "E8 ? ? ? ? 48 8D 3D ? ? ? ? 48 8B 48 08 48 8B C1", 
				GRAB_CALL);
		}

		void post_unpack() override
		{
			// don't kick bot to equalize team balance
			//sv_kick_client_num_hook.create(game::SV_CmdsMP_KickClientNum, sv_kick_client_num_stub);

			g_main_mp_shutdowngame_hook.create(game::G_MainMP_ShutdownGame, g_main_mp_shutdowngame_stub);

			SV_ClientMP_ConnectBot_hook.create(game::SV_ClientMP_ConnectBot, SV_ClientMP_ConnectBot_call);

			// clear bot names and reset ID on game shutdown to allow new names to be added without restarting
			on_shutdown([](bool /*free_scripts*/, bool post_shutdown)
			{
				if (!post_shutdown)
				{
					bot_names.clear();
					bot_id = 0;
				}
			});
		}
	};
}

REGISTER_COMPONENT(bots::component)
