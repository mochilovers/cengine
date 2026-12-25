#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "bots.hpp"
#include "scheduler.hpp"
#include "game/game.hpp"
#include <identification/game.hpp>

#include <utils/string.hpp>

#include <discord_rpc.h>

namespace discord
{
	namespace
	{
		constexpr auto application_id = "1497337188277551337";
		constexpr auto logo_image_key = "neura_image";
		constexpr auto logo_image_text = "neura";

		struct presence_strings
		{
			std::string state;
			std::string details;
			std::string large_image_key;
			std::string large_image_text;
			std::string small_image_key;
			std::string small_image_text;
			std::string party_id;
		};

		DiscordRichPresence presence{};
		presence_strings strings;
		std::int64_t match_start_timestamp = 0;

		// hardcoded, dont like it but its okay -mikey
		const std::unordered_map<std::string, std::string> map_display_names =
		{
			{"mp_jup_afghan_v2", "Afghan"},
			{"mp_jup_bigmap", "Urzikstan"},
			{"mp_jup_bigmap_wz2", "Urzikstan"},
			{"mp_jup_derail", "Derail"},
			{"mp_jup_estate", "Estate"},
			{"mp_jup_farm_18", "Farm 18"},
			{"mp_jup_favela", "Favela"},
			{"mp_jup_favela_alt", "Favela"},
			{"mp_jup_grandprix_pm_2", "Crown Raceway"},
			{"mp_jup_gw_fallout", "Confront Zakhaev"},
			{"mp_jup_gw_fallout_wz", "Popov Power"},
			{"mp_jup_highrise", "Highrise"},
			{"mp_jup_highrise_xmas", "Highrise (Holiday)"},
			{"mp_jup_home_01", "Home"},
			{"mp_jup_home_01_alt_toon", "Home (Toon)"},
			{"mp_jup_invasion", "Invasion"},
			{"mp_jup_karachi", "Karachi"},
			{"mp_jup_launchfacility", "Operation Spearhead"},
			{"mp_jup_quarry", "Quarry"},
			{"mp_jup_quarry_alt", "Quarry"},
			{"mp_jup_resort_gw", "Test Site"},
			{"mp_jup_resort_gw_wz", "Levin Resort"},
			{"mp_jup_rundown", "Rundown"},
			{"mp_jup_rust", "Rust"},
			{"mp_jup_rust_alt", "Rust"},
			{"mp_jup_rust_alt_toon", "Rust (Toon)"},
			{"mp_jup_scrapyard", "Scrapyard"},
			{"mp_jup_scrapyard_alt_v2", "Scrapyard"},
			{"mp_jup_shipment_alt", "Shipment"},
			{"mp_jup_shipment_alt_2", "Shipment"},
			{"mp_jup_shipment_alt_3", "Shipment"},
			{"mp_jup_shipment_alt_4", "Shipment"},
			{"mp_jup_shipment_alt_5", "Shipment"},
			{"mp_jup_shipment_alt_toon", "Shipment (Toon)"},
			{"mp_jup_shipment_iw9", "Shipment (MWII)"},
			{"mp_jup_shipment_xmas", "Shipment (Holiday)"},
			{"mp_jup_shoothouse2", "Shoot House"},
			{"mp_jup_skidrow", "Skidrow"},
			{"mp_jup_skidrow_alt", "Skidrow"},
			{"mp_jup_slaughterhouse", "Meat"},
			{"mp_jup_slaughterhouse_oct", "Meat (Halloween)"},
			{"mp_jup_st_c_gw", "Exfil Dr. Jansen"},
			{"mp_jup_st_c_gw_wz", "Orlov Military Base"},
			{"mp_jup_subbase", "Sub Base"},
			{"mp_jup_swap_meet", "Mercado Las Almas"},
			{"mp_jup_terminal", "Terminal"},
			{"mp_jup_terminal_alt", "Terminal"},
			{"mp_jup_trainingfacility", "Training Facility"},
			{"mp_jup_underpass", "Underpass"},
			{"mp_jup_urca", "Rio"},
			{"mp_jup_wasteland", "Wasteland"},
		};

		const std::unordered_map<std::string, std::string> gametype_display_names =
		{
			{"war", "Team Deathmatch"},
			{"dom", "Domination"},
			{"sd", "Search & Destroy"},
			{"hp", "Hardpoint"},
			{"koth", "Hardpoint"},
			{"conf", "Kill Confirmed"},
			{"ctf", "Capture the Flag"},
			{"dm", "Free-for-All"},
			{"gun", "Gun Game"},
			{"infect", "Infected"},
			{"grnd", "Ground War"},
			{"arm", "Ground War"},
			{"cyber", "Cyber Attack"},
			{"hq", "Headquarters"},
			{"control", "Control"},
			{"escort", "Escort"},
			{"tdef", "Team Defender"},
			{"grind", "Grind"},
			{"sr", "Search & Rescue"},
			{"jugg", "Juggernaut"},
			{"prop", "Prop Hunt"},
			{"vortex", "Vortex"},
			{"oic", "One in the Chamber"},
			{"arena", "Arena"},
			{"br", "Battle Royale"},
			{"plnd", "Plunder"},
			{"dmz", "DMZ"},
		};

		std::string title_case(const std::string& text)
		{
			std::string out;
			for (const auto& word : utils::string::split(text, '_'))
			{
				if (word.empty())
				{
					continue;
				}

				if (!out.empty())
				{
					out += ' ';
				}

				out += static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));
				out += word.substr(1);
			}

			return out;
		}

		std::string map_display_name(const std::string& mapname)
		{
			if (const auto it = map_display_names.find(mapname); it != map_display_names.end())
			{
				return it->second;
			}

			auto stripped = mapname;
			for (const auto* prefix : {"mp_jup_", "mp_"})
			{
				if (utils::string::starts_with(stripped, prefix))
				{
					stripped = stripped.substr(std::strlen(prefix));
					break;
				}
			}

			return title_case(stripped);
		}

		std::string gametype_display_name(const std::string& gametype)
		{
			if (const auto it = gametype_display_names.find(gametype); it != gametype_display_names.end())
			{
				return it->second;
			}

			return utils::string::to_upper(gametype);
		}

		game::dvar_t_IW9* find_dvar(const std::uint64_t hash)
		{
			return reinterpret_cast<game::dvar_t_IW9*>(game::Dvar_FindVarByName_IW9(hash));
		}

		std::string dvar_string(game::dvar_t_IW9* dvar)
		{
			if (!dvar || dvar->type != game::DVAR_TYPE_STRING)
			{
				return "";
			}

			return dvar->current.string ? dvar->current.string : "";
		}

		int dvar_int(game::dvar_t_IW9* dvar, const int fallback)
		{
			const auto* current = game::get_current(dvar);
			return current ? current->integer : fallback;
		}

		struct session_dvars
		{
			game::dvar_t_IW9* mapname;
			game::dvar_t_IW9* gametype;
			game::dvar_t_IW9* max_clients;
			game::dvar_t_IW9* sv_running;
			game::dvar_t_IW9* cl_ingame;
		};

		session_dvars& dvars()
		{
			static session_dvars cached{};
			if (!cached.mapname) cached.mapname = find_dvar(game::iw9::hash_dvar("ui_mapname"));
			if (!cached.gametype) cached.gametype = find_dvar(game::iw9::hash_dvar("ui_gametype"));
			if (!cached.max_clients) cached.max_clients = find_dvar(game::iw9::hash_dvar("ui_maxclients"));
			if (!cached.sv_running) cached.sv_running = find_dvar(game::iw9::hash_dvar("sv_running"));
			if (!cached.cl_ingame) cached.cl_ingame = find_dvar(game::iw9::hash_dvar("cl_ingame"));
			return cached;
		}

		int party_count(const game::PartyMemberTypes type)
		{
			if (!game::Party_GetActiveParty || !game::Party_CountMembersEvenIfInactive)
			{
				return 0;
			}

			return game::Party_CountMembersEvenIfInactive(game::Party_GetActiveParty(), type);
		}

		struct occupancy
		{
			int humans;
			int bots;

			int total() const
			{
				return humans + bots;
			}
		};

		occupancy lobby_occupancy()
		{
			return {party_count(game::PARTY_MEMBER_TYPE_PLAYER_ONLY), party_count(game::PARTY_MEMBER_TYPE_AI_ONLY)};
		}

		occupancy match_occupancy()
		{
			const auto humans = std::max(party_count(game::PARTY_MEMBER_TYPE_PLAYER_ONLY), 1);
			const auto connected = bots::connected_client_count();
			if (connected <= 0)
			{
				return lobby_occupancy();
			}

			return {std::min(humans, connected), std::max(connected - humans, 0)};
		}

		std::int64_t now_seconds()
		{
			return std::chrono::duration_cast<std::chrono::seconds>(
				std::chrono::system_clock::now().time_since_epoch()).count();
		}

		void set_party(const int players, const int max_players)
		{
			presence.partySize = players;
			presence.partyMax = max_players;
			presence.partyPrivacy = DISCORD_PARTY_PRIVATE;
			strings.party_id = std::format("neura-{}", match_start_timestamp);
		}

		void update_frontend()
		{
			match_start_timestamp = 0;

			strings.large_image_key = logo_image_key;
			strings.large_image_text = logo_image_text;

			const auto count = lobby_occupancy();
			if (count.humans <= 0)
			{
				strings.details = "Multiplayer";
				strings.state = "Main Menu";
				return;
			}

			const auto mapname = dvar_string(dvars().mapname);
			const auto gametype = dvar_string(dvars().gametype);
			strings.details = mapname.empty()
				? "Private Match Lobby"
				: std::format("Setting up {} on {}", gametype_display_name(gametype), map_display_name(mapname));
			strings.state = "In Lobby";
			set_party(count.total(), dvar_int(dvars().max_clients, 0));
		}

		void update_loading(const std::string& mapname)
		{
			match_start_timestamp = 0;

			strings.details = std::format("Loading {}", map_display_name(mapname));
			strings.state = "Please wait";
			strings.large_image_key = mapname;
			strings.large_image_text = map_display_name(mapname);
			strings.small_image_key = logo_image_key;
			strings.small_image_text = logo_image_text;

			const auto count = lobby_occupancy();
			if (count.total() > 0)
			{
				set_party(count.total(), dvar_int(dvars().max_clients, 0));
			}
		}

		void update_ingame()
		{
			const auto mapname = dvar_string(dvars().mapname);
			if (dvars().cl_ingame && !game::dvar_is_enabled_safe(dvars().cl_ingame))
			{
				update_loading(mapname);
				return;
			}

			if (match_start_timestamp == 0)
			{
				match_start_timestamp = now_seconds();
			}

			presence.startTimestamp = match_start_timestamp;

			const auto gametype = dvar_string(dvars().gametype);
			const auto count = match_occupancy();

			strings.details = std::format("{} on {}", gametype_display_name(gametype), map_display_name(mapname));
			strings.state = std::format("{}", game::dvar_is_enabled_safe(dvars().sv_running) ? "Hosting" : "Playing");
			strings.large_image_key = mapname;
			strings.large_image_text = map_display_name(mapname);
			strings.small_image_key = logo_image_key;
			strings.small_image_text = logo_image_text;

			set_party(count.total(), dvar_int(dvars().max_clients, 0));
		}

		void update_presence()
		{
			if (!game::Com_FrontEnd_IsInFrontEnd || !game::Dvar_FindVarByName_IW9)
			{
				return;
			}

			presence = {};
			strings = {};

			if (game::Com_FrontEnd_IsInFrontEnd())
			{
				update_frontend();
			}
			else
			{
				update_ingame();
			}

			presence.state = strings.state.c_str();
			presence.details = strings.details.c_str();
			presence.largeImageKey = strings.large_image_key.c_str();
			presence.largeImageText = strings.large_image_text.c_str();
			presence.smallImageKey = strings.small_image_key.c_str();
			presence.smallImageText = strings.small_image_text.c_str();
			presence.partyId = strings.party_id.empty() ? nullptr : strings.party_id.c_str();
			presence.instance = 1;

			Discord_UpdatePresence(&presence);
		}

		void ready(const DiscordUser* user)
		{
			printf("[discord] ready as %s (%s)\n", user->username, user->userId);
		}

		void errored(const int error_code, const char* message)
		{
			printf("[discord] %s (%i)\n", message, error_code);
		}

		void join_request(const DiscordUser* user)
		{
			Discord_Respond(user->userId, DISCORD_REPLY_IGNORE);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			batch.add(SETUP_POINTER(game::Party_GetActiveParty),
				"80 3D ? ? ? ? 00 74 ? 80 3D ? ? ? ? 00 74 ? 48 8D 05 ? ? ? ? C3 E9");
			static const auto& game_ = identification::game::get_target_game().client_name;

			if (game_ == "sat-mod"s)
			{
				batch.add(SETUP_POINTER(game::Party_CountMembersEvenIfInactive),
					"48 83 EC 38 45 33 C0 4C 63 D2 4C 8B D9 44 89 44 24 40 44 38 81 ? ? ? ? 75 ? 33 C0 48 83 C4 38 C3 48 63 91");
				return;
			}

			if (game_ == "t10-mod"s)
			{
				batch.add(SETUP_POINTER(game::Party_CountMembersEvenIfInactive),
					"48 83 EC 38 45 33 C0 44 8B DA 4C 8B C9 44 89 44 24 40 44 38 81 ? ? ? ? 75 ? 33 C0 48 83 C4 38 C3 4C 63 91");
				return;
			}

			batch.add(SETUP_POINTER(game::Party_CountMembersEvenIfInactive),
				"48 83 EC 38 45 33 C0 44 8B D2 44 89 44 24 40 44 38 81 ? ? ? ? 75 07 33 C0 48 83 C4 38 C3 4C 63 89");
		}

		void post_unpack() override
		{
			DiscordEventHandlers handlers{};
			handlers.ready = ready;
			handlers.errored = errored;
			handlers.disconnected = errored;
			handlers.joinRequest = join_request;

			Discord_Initialize(application_id, &handlers, 1, nullptr);
			initialized_ = true;

			scheduler::loop(Discord_RunCallbacks, scheduler::async, 500ms);
			scheduler::loop(update_presence, scheduler::main, 5s);
		}

		void pre_destroy() override
		{
			if (initialized_)
			{
				Discord_Shutdown();
			}
		}

	private:
		bool initialized_ = false;
	};
}

REGISTER_COMPONENT(discord::component)
