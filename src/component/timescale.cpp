#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "scheduler.hpp"

#include "game/game.hpp"

#include <utils/hook.hpp>

namespace timescale
{
	namespace
	{
		constexpr auto t10_mode_feature_stride = 0x68;
		constexpr auto t10_timescale_feature_offset = 8;
		constexpr auto t10_timescale_feature_bit = 0x40000000u;

		struct sat_game_mode_flags
		{
			char pad00[0x1A];
			std::uint8_t timescale;
		};

		struct sat_game_mode_definition
		{
			char pad00[0x18];
			sat_game_mode_flags* flags;
		};

		struct sat_game_mode
		{
			sat_game_mode_definition* definition;
			char pad08[0x18];
		};

		static_assert(sizeof(sat_game_mode) == 0x20);

		std::uint8_t* current_game_mode{};
		void* game_modes{};

		float (*Com_GetFullTimeScale)(){};
		float (*Com_GetTimeScale)(){};
		void (*Com_UpdateSlowMotion)(int msec){};

		game::dvar_t_IW9* sv_cheats{};
		game::dvar_t_IW9* timescale{};
		std::atomic_bool scaled{};

		utils::hook::detour com_get_time_scale_hook;
		utils::hook::detour com_update_slow_motion_hook;

		void set_feature(const bool enabled)
		{
			if (game::is_sat())
			{
				const auto* definition = static_cast<sat_game_mode*>(game_modes)[*current_game_mode].definition;
				if (definition)
				{
					auto& flags = definition->flags->timescale;
					flags = static_cast<std::uint8_t>(enabled ? flags | 1u : flags & ~1u);
				}

				return;
			}

			auto& features = *reinterpret_cast<std::uint32_t*>(static_cast<char*>(game_modes)
				+ *current_game_mode * t10_mode_feature_stride + t10_timescale_feature_offset);
			features = enabled ? features | t10_timescale_feature_bit : features & ~t10_timescale_feature_bit;
		}

		bool should_scale()
		{
			return sv_cheats && timescale && sv_cheats->current.enabled && timescale->current.value != 1.0f;
		}

		float com_get_time_scale_stub()
		{
			return scaled ? Com_GetFullTimeScale() : com_get_time_scale_hook.invoke<float>();
		}

		void com_update_slow_motion_stub(const int msec)
		{
			if (scaled)
			{
				set_feature(false);
			}

			com_update_slow_motion_hook.invoke<void>(msec);

			scaled = should_scale();
			if (scaled)
			{
				set_feature(true);
			}
		}

		void find_dvars()
		{
			timescale = game::Dvar_FindVarByName_IW9(game::iw9::hash_dvar("timescale"));
			sv_cheats = game::Dvar_FindVarByName_IW9(game::iw9::hash_dvar("sv_cheats"));
			if (!sv_cheats)
			{
				sv_cheats = game::Dvar_RegisterBool("sv_cheats", false, game::DVAR_NOFLAG, "Enable cheat commands and dvars");
			}
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			if (game::is_t10())
			{
				static constexpr auto supports_feature = "0F B6 05 ? ? ? ? 48 6B D0 68 44 8B C1 B8 00 00 00 80 49 C1 E8 05 83 E1 1F 4C 03 C2 D3 E8 48 8D 15";
				batch.add(SETUP_POINTER(current_game_mode), supports_feature, SETUP_MOD(add(3).rip()));
				batch.add(SETUP_POINTER(game_modes), supports_feature, SETUP_MOD(add(34).rip()));

				batch.add(SETUP_POINTER(Com_GetTimeScale), "48 83 EC 28 B9 41 00 00 00 E8 ? ? ? ? 84 C0 74 1D 48 8B 05 ? ? ? ? C5 FA 10 40 28");
				batch.add(SETUP_POINTER(Com_GetFullTimeScale), "48 83 EC 38 C5 F8 29 74 24 20 B8 01 00 00 00 66 F0 0F C1 05 ? ? ? ? "
					"66 0F BA E0 0E 73 0C 48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8D 0D ? ? ? ? BA FF FF FF FF 33 0D");
				batch.add(SETUP_POINTER(Com_UpdateSlowMotion),
					"48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 30 8B F1 B9 41 00 00 00 E8");
			}
			else if (game::is_sat())
			{
				static constexpr auto update_slow_motion = "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 41 56 48 83 EC 30 0F B6 05 ? ? ? ? "
					"4C 8D 35 ? ? ? ? 48 C1 E0 05 8B F1 48 8D 0D";
				batch.add(SETUP_POINTER(Com_UpdateSlowMotion), update_slow_motion);
				batch.add(SETUP_POINTER(current_game_mode), update_slow_motion, SETUP_MOD(add(24).rip()));
				batch.add(SETUP_POINTER(game_modes), update_slow_motion, SETUP_MOD(add(44).rip()));

				batch.add(SETUP_POINTER(Com_GetTimeScale), "48 83 EC 28 0F B6 05 ? ? ? ? 48 8D 0D ? ? ? ? 48 C1 E0 05 48 8B 04 08 "
					"48 85 C0 74 27 48 8B 40 18 F6 40 1A 01 74 1D 48 8B 05 ? ? ? ? C5 FA 10 40 28");
				batch.add(SETUP_POINTER(Com_GetFullTimeScale), "48 83 EC 28 B8 01 00 00 00 66 F0 0F C1 05 ? ? ? ? 66 0F BA E0 0E 73 0C "
					"48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8D 05 ? ? ? ? 33 05 ? ? ? ? 8D 50 02 0F AF D0 33 15");
			}
		}

		void post_unpack() override
		{
			if (!current_game_mode || !game_modes || !Com_GetTimeScale || !Com_GetFullTimeScale || !Com_UpdateSlowMotion)
			{
				return;
			}

			com_get_time_scale_hook.create(Com_GetTimeScale, com_get_time_scale_stub);
			com_update_slow_motion_hook.create(Com_UpdateSlowMotion, com_update_slow_motion_stub);
			scheduler::once(find_dvars, scheduler::main);
		}
	};
}

REGISTER_COMPONENT(timescale::component)
