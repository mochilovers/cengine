#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "game/game.hpp"

#include "weapon.hpp"

#include "call_spoofer.hpp"

#include <identification/game.hpp>

#include "scheduler.hpp"

#include <utils/hook.hpp>

namespace weapon
{
	game::dvar_t_IW9* sprint_swaps_dvar = nullptr;
	game::dvar_t_IW9* instashoots_dvar = nullptr;
	game::dvar_t_IW9* always_canswap_dvar = nullptr;
	game::dvar_t_IW9* freeze_anim_dvar = nullptr;
	game::dvar_t_IW9* canzooms_dvar = nullptr;
	game::dvar_t_IW9* always_altswap_dvar = nullptr;

	std::uint32_t pmove_weaponMap_offset     = 0x658;
	std::uint32_t pmove_weapState_offset     = 0x8B8;
	std::uint32_t pmove_weapState_stride     = 0x8C;
	std::uint32_t pmove_buttons_offset       = 0x10;
	std::uint32_t ps_weapEquippedData_offset = 0x9D0;
	std::uint32_t ps_sprintState_offset      = 0x31C;

	constexpr std::uint32_t weap_equipped_data_stride = 60;

	bool button_pressed(const game::pmove_t* pm, unsigned int button)
	{
		const auto* words = reinterpret_cast<const std::uint32_t*>(
			reinterpret_cast<const std::uint8_t*>(pm) + pmove_buttons_offset);
		return (words[button >> 5] & (0x80000000u >> (button & 31))) != 0;
	}

	constexpr unsigned int button_ads = 10;
	constexpr unsigned int button_fire_modifier = 48;

	void* get_weapon_map(game::pmove_t* pm)
	{
		return *reinterpret_cast<void**>(reinterpret_cast<std::uint8_t*>(pm) + pmove_weaponMap_offset);
	}

	game::PlayerActiveWeaponState* get_weap_state_ptr(game::pmove_t* pm, int index)
	{
		return reinterpret_cast<game::PlayerActiveWeaponState*>(
			reinterpret_cast<std::uint8_t*>(pm->ps) + pmove_weapState_offset + (index * pmove_weapState_stride));
	}

	game::PlayerActiveWeaponState get_weap_state(game::pmove_t* pm, int index)
	{
		return *get_weap_state_ptr(pm, index);
	}

	game::PlayerEquippedWeaponState* get_weap_equipped_data_ptr(game::pmove_t* pm, int index)
	{
		return reinterpret_cast<game::PlayerEquippedWeaponState*>(
			reinterpret_cast<std::uint8_t*>(pm->ps) + ps_weapEquippedData_offset + (index * weap_equipped_data_stride));
	}

	/*
		ok now actual code :D
	*/

	constexpr std::uint64_t weapon_swap_states = 0x1E7F9F;

	bool is_weapon_swap_state(int weaponState)
	{
		const auto bit = static_cast<unsigned int>(weaponState - 1);
		return bit < 64 && ((weapon_swap_states >> bit) & 1) != 0;
	}

	int forced_weap_anim = -1;
	bool forced_weap_anim_both_hands = false;

	void set_forced_weapon_anim(int anim, bool both_hands)
	{
		forced_weap_anim = anim;
		forced_weap_anim_both_hands = both_hands;
	}

	utils::hook::detour PM_BeginWeaponChange_hook;
	void PM_BeginWeaponChange_stub(game::pmove_t* pm, game::pml_t* pml,
		const game::Weapon* newweapon, bool isNewAlternate, bool quick)
	{
		if (game::dvar_is_enabled_safe(always_altswap_dvar))
		{
			quick = true;
		}

		if (!game::dvar_is_enabled_safe(sprint_swaps_dvar))
		{
			call_spoofer::spoof_hook_invoke<void>(PM_BeginWeaponChange_hook, pm, pml, newweapon, isNewAlternate, quick);
			return;
		}

		game::PlayerActiveWeaponState prevWeapState[2] = {
			*get_weap_state_ptr(pm, 0),
			*get_weap_state_ptr(pm, 1)
		};

		call_spoofer::spoof_hook_invoke<void>(PM_BeginWeaponChange_hook, pm, pml, newweapon, isNewAlternate, quick);

		if (game::PM_IsSprinting(pm->ps))
		{
			for (int i = 0; i < 2; i++)
			{
				auto weap_state = get_weap_state_ptr(pm, i);
				weap_state->weapAnim = prevWeapState[i].weapAnim;
				weap_state->prevWeapAnim = prevWeapState[i].prevWeapAnim;
			}
		}
	}

	void instashoots_check(game::pmove_t* pm, int hand)
	{
		if (!game::dvar_is_enabled_safe(instashoots_dvar))
			return;

		int state = get_weap_state_ptr(pm, hand)->weaponState;
		if (state != game::WEAPON_RAISING && state != game::WEAPON_RAISING_ALTSWITCH)
			return;

		const game::Weapon* currentWeapon = game::BG_GetCurrentWeaponForPlayer_sig(
			get_weapon_map(pm), pm->ps);

		const auto fire_button = game::PM_GetWeaponFireButton_sig(
			pm, currentWeapon, hand, button_pressed(pm, button_fire_modifier));

		if (button_pressed(pm, fire_button))
		{
			int lastHand = game::BG_PlayerLastWeaponHand_sig(get_weapon_map(pm), pm->ps);
			for (int i = 0; i <= lastHand; i++)
				game::PM_Weapon_Idle_sig(pm, i);
		}
	}

	utils::hook::detour PM_Weapon_ProcessHand_hook;
	void PM_Weapon_ProcessHand_stub(game::pmove_t* pm, game::pml_t* pml,
		int delayedAction, int hand)
	{
		instashoots_check(pm, hand);
		PM_Weapon_ProcessHand_hook.invoke<void>(pm, pml, delayedAction, hand);
	}

	void canzooms_check(game::pmove_t* pm)
	{
		if (!game::dvar_is_enabled_safe(canzooms_dvar))
			return;

		auto weap_state = get_weap_state_ptr(pm, 0);
		if (!weap_state || !is_weapon_swap_state(weap_state->weaponState))
			return;

		const game::Weapon* currentWeapon = game::BG_GetCurrentWeaponForPlayer_sig(get_weapon_map(pm), pm->ps);
		const bool dualWielding = game::BG_PlayerDualWieldingWeapon(get_weapon_map(pm), pm->ps, currentWeapon);
		if (dualWielding)
			return;

		if (button_pressed(pm, button_ads))
		{
			weap_state->weaponState = game::WEAPON_READY;
			weap_state->weaponTime = 0;
			weap_state->weaponDelay = 0;
		}
	}

	utils::hook::detour PM_Weapon_hook;
	void PM_Weapon_stub(game::pmove_t* pm, game::pml_t* pml)
	{
		if (game::dvar_is_enabled_safe(always_canswap_dvar))
		{
			for (int i = 0; i < 15; i++)
			{
				get_weap_equipped_data_ptr(pm, i)->usedBefore = false;
			}
		}

		canzooms_check(pm);

		PM_Weapon_hook.invoke<void>(pm, pml);

		if (forced_weap_anim >= 0)
		{
			const int last_hand = game::BG_PlayerLastWeaponHand_sig(get_weapon_map(pm), pm->ps);
			const int hands = forced_weap_anim_both_hands ? last_hand : 0;

			for (int i = 0; i <= hands; i++)
				get_weap_state_ptr(pm, i)->weapAnim = forced_weap_anim;
		}
	}

	utils::hook::detour CG_UpdateViewWeaponAnim_hook;
	void CG_UpdateViewWeaponAnim_stub(unsigned int localClientNum)
	{
		if (game::dvar_is_enabled_safe(freeze_anim_dvar))
			return;

		call_spoofer::spoof_hook_invoke<void>(CG_UpdateViewWeaponAnim_hook, localClientNum);
	}

	void* nop_target_1 = nullptr; // was base + 0x11440A5, NOP 3 bytes

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			batch.add(SETUP_POINTER(game::PM_Weapon_sig),
				"48 8B D5 48 8B CF E8 ? ? ? ? 48 8B 4F 08 4C 8B ?? 24",
				SETUP_MOD(add(7).rip())); // IW8, S4, IW9

			batch.add(SETUP_POINTER(game::PM_Weapon_ProcessHand_sig),
				"48 8B F9 E8 ? ? ? ? 84 C0 0F 85 ? ? 00 00 48 89 9C 24 ? ? 00 00 B9 50 00 00 00",
				SETUP_MOD(add(4).rip()));

			batch.add(SETUP_POINTER(game::PM_IsSprinting),
				"8B 81 ? ? 00 00 85 C0 74 ? 3B 81 ? ? 00 00 0F");

			batch.add(SETUP_POINTER(game::PM_BeginWeaponChange_sig),
				"48 8B CE 4C 8B 44 24 48 88 44 24 20 E8 ? ? ? ? 48 83 C4 78 41",
				SETUP_MOD(add(13).rip()));

			batch.add(SETUP_POINTER(game::CG_UpdateViewWeaponAnim),
				"E8 ? ? ? ? E8 ? ? ? ? 8B CB E8 ? ? ? ? 8B CB E8 ? ? ? ? 8B CB 48 83 C4 20",
				SETUP_MOD(add(20).rip()));

			batch.add(SETUP_POINTER(game::PM_Weapon_Idle_sig),
				"7F 0A 33 D2 48 8B ? E8 ? ? ? ? 4C 8B",
				SETUP_MOD(add(8).rip())); // IW8, S4, IW9 is all same

			// B8 00 ? ? ? 85 ? B9 01 00 00 00 0F on all builds
			batch.add(SETUP_POINTER(game::PM_GetWeaponFireButton_sig),
				"E8 ? ? ? ? 8B C8 BE 00 00 00 80 83 E1 1F 8B", GRAB_CALL);

			batch.add(SETUP_POINTER(game::BG_GetCurrentWeaponForPlayer_sig),
				"48 8B 51 08 48 8B 89 ? ? 00 00 E8 ? ? ? ? 48 8B C8 E8 ? ? ? ? 85 C0 B9 18 00 00 00 BA 16 00 00 00 0F 44 CA",
				SETUP_MOD(add(12).rip())); // ???

			batch.add(SETUP_POINTER(game::BG_PlayerLastWeaponHand_sig),
				"48 8B 8E ? ? 00 00 48 8B D7 E8 ? ? ? ? 4C",
				SETUP_MOD(add(11).rip())); // ???

			// prologue plus the argument shuffle alone is not unique on IW9 - it also matches an unrelated
			// function that lands first, so the skydive/ladder/hang guard chain has to be part of the pattern
			batch.add(SETUP_POINTER(game::BG_PlayerDualWieldingWeapon),
				"48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F1 49 8B F8 48 8B CA 48 8B DA E8 ? ? ? ? "
				"84 C0 75 ? 48 8B CB E8 ? ? ? ? 84 C0 74 ? 48 8B CB E8 ? ? ? ? 84 C0 74 ? 66 83 3F 00");

			// nop targets that are both inside PM_Weapon_CheckForChangeWeapon
			batch.add("nop_target_1", reinterpret_cast<void**>(&nop_target_1),
				"?? ?? ?? 85 ?? 75 ?? 48 8B 4C 24 ?? 41 0F B6 ?? E8");
		
			// offsets
			batch.add(SETUP_OFFSET(pmove_weapState_stride),
				"49 63 C0 48 69 F8 ? ? ? ?",
				SETUP_OFFSET_MOD(add(6).as<std::uint32_t&>()));

			batch.add(SETUP_OFFSET(ps_weapEquippedData_offset),
				"66 83 3F 00 74 ? 4C 8B C7 48 8B D3 48 8B CE E8 ? ? ? ? 85 C0 78 ? 48 98 48 6B C0 3C "
				"48 05 ? ? 00 00 48 03 C3",
				SETUP_OFFSET_MOD(add(32).as<std::uint32_t&>()));

			batch.add(SETUP_OFFSET(pmove_buttons_offset),
				"BE 00 00 00 80 83 E1 1F 8B C0 D3 EE ? ? 48 C1 E8 05 48 8B ? 23 74 83 ?",
				SETUP_OFFSET_MOD(add(24).as<std::uint8_t&>()));

			batch.add(SETUP_OFFSET(pmove_weaponMap_offset),
				"4D 8B ? 48 8B ? ? ? 00 00 ? 8B ? E8 ? ? ? ? 85 C0 78 ?? 48",
				SETUP_OFFSET_MOD(add(6).as<std::uint32_t&>()));

			// this seems to work for every game lol
			batch.add(SETUP_OFFSET(pmove_weapState_offset),
				"8B 89 ? ? 00 00 8B D1 44 8B 83 ? ? 00 00 0F",
				SETUP_OFFSET_MOD(add(2).as<std::uint32_t&>()));

			// ps_sprintState_offset: cmp [rbx+disp32], 0 — disp at byte 12
			// 1.20: 0x31C, 1.38: 0x32C — single sig covers both
			//batch.add(SETUP_OFFSET(ps_sprintState_offset),
			//	"F6 ? 10 02 0F ? ? ? 00 00 ? BB ? ? 00 00 00 0F 85",
			//	SETUP_OFFSET_MOD(add(12).as<std::uint32_t&>()));
		}

		void post_unpack() override
		{
			scheduler::once([]
			{
				sprint_swaps_dvar = game::Dvar_RegisterBool("pan_sprintswaps", false, game::DVAR_NOFLAG, "");
				instashoots_dvar = game::Dvar_RegisterBool("pan_instashoots", false, game::DVAR_NOFLAG, "");
				always_canswap_dvar = game::Dvar_RegisterBool("pan_alwayscanswap", false, game::DVAR_NOFLAG, "");
				freeze_anim_dvar = game::Dvar_RegisterBool("pan_freezeanim", false, game::DVAR_NOFLAG, "");
				canzooms_dvar = game::Dvar_RegisterBool("pan_canzooms", false, game::DVAR_NOFLAG, "");
				always_altswap_dvar = game::Dvar_RegisterBool("pan_alwaysaltswap", false, game::DVAR_NOFLAG, "");
			}, scheduler::main);

			if (nop_target_1)
				utils::hook::nop(nop_target_1, 3);

			if (game::PM_Weapon_sig)
				PM_Weapon_hook.create(game::PM_Weapon_sig, PM_Weapon_stub);

			if (game::PM_Weapon_ProcessHand_sig)
				PM_Weapon_ProcessHand_hook.create(game::PM_Weapon_ProcessHand_sig, PM_Weapon_ProcessHand_stub);

			// these 2 functions below are protected by Arxan :P
			if (game::PM_BeginWeaponChange_sig)
				PM_BeginWeaponChange_hook.create(game::PM_BeginWeaponChange_sig, PM_BeginWeaponChange_stub);

			//
			if (game::CG_UpdateViewWeaponAnim)
				CG_UpdateViewWeaponAnim_hook.create(game::CG_UpdateViewWeaponAnim, CG_UpdateViewWeaponAnim_stub);
		}
	};
}

REGISTER_COMPONENT(weapon::component)
