#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "game/game.hpp"

#include "scheduler.hpp"
#include "weapon.hpp"

#include <utils/hook.hpp>

namespace nacs
{
	namespace
	{
		game::dvar_t_IW9* nacs_dvar = nullptr;
		std::uint8_t* delayed_action = nullptr;

		// ProcessHand normally discards an expired delay if the weapon state changed
		// during this command. A NAC lets the new state consume that action instead.
		void install_delayed_action_hook()
		{
			const auto stub = utils::hook::assemble([](utils::hook::assembler& a)
			{
				const auto keep_action = a.newLabel();
				a.je(keep_action);
				a.test_bool(&nacs_dvar->current.enabled);
				a.jne(keep_action);
				a.xor_(r8b, r8b);
				a.jmp(delayed_action + 5);

				a.bind(keep_action);
				a.jmp(utils::hook::follow_branch(delayed_action));
			});

			utils::hook::jump(delayed_action, stub);
		}

		bool (*BG_PlayerWeaponNeedsRechamber)(game::playerState_s*, const game::Weapon*, int);
		int (*BG_GetAmmoInClip)(game::playerState_s*, const game::Weapon*, bool, int);
		int (*BG_RechamberBoltTime)(game::playerState_s*, void*, const game::Weapon*, bool, bool);
		void (*PM_SetWeaponReloadAddAmmoDelay)(void*, game::playerState_s*, void*, int, bool, int);
		void (*PM_Weapon_ReloadRechamber)(game::pmove_t*, int, const game::Weapon*, bool);
		void (*PM_Weapon_ReloadDelayedAction)(game::pmove_t*, int);
		std::uint8_t* reload_limit = nullptr;
		std::uint8_t* reload_action = nullptr;
		std::uint32_t handler_offset = 0;
		std::uint32_t map_offset = 0;

		void (*schedule_remaining_ammo)(void*, game::playerState_s*, void*, int);

		struct reload_layout
		{
			std::uint32_t hand_stride;
			std::uint32_t weapon_state;
			std::uint32_t weapon_delay;
			int reloading;
		};

		constexpr reload_layout t10_layout{ 0x98, 0x12F0, 0x12E0, 0x1E };
		constexpr reload_layout sat_layout{ 0x138, 0x5B4, 0x5A4, 0x1E };

		const reload_layout* layout = nullptr;
		constexpr int jup_reloading = 0x1A;

		bool can_rechamber(game::playerState_s* ps, const game::Weapon* weap, bool alt, int hand)
		{
			return BG_PlayerWeaponNeedsRechamber(ps, weap, hand) && BG_GetAmmoInClip(ps, weap, alt, hand) > 0;
		}

		struct reload_hand
		{
			const int& state;
			const int& delay;

			bool reloading() const
			{
				return state == (layout ? layout->reloading : jup_reloading);
			}
		};

		reload_hand get_reload_hand(game::playerState_s* ps, int hand)
		{
			if (!layout)
			{
				const auto* state = weapon::get_weap_state_ptr(ps, hand);
				return { state->weaponState, state->weaponDelay };
			}

			const auto* base = reinterpret_cast<const std::uint8_t*>(ps) + hand * layout->hand_stride;
			return {
				*reinterpret_cast<const int*>(base + layout->weapon_state),
				*reinterpret_cast<const int*>(base + layout->weapon_delay)
			};
		}

		int first_reload_delay(game::playerState_s* ps, void* handler, const game::Weapon* weap,
			int hand, bool alt, bool dual, int ammo_delay)
		{
			if (!game::dvar_is_enabled_safe(nacs_dvar) || !get_reload_hand(ps, hand).reloading() ||
				!can_rechamber(ps, weap, alt, hand))
				return ammo_delay;

			// A zero ammo delay means the game uses the full reload duration.
			const auto bolt = std::max(1, BG_RechamberBoltTime(ps, handler, weap, alt, dual));
			return ammo_delay ? std::min(bolt, ammo_delay) : bolt;
		}

		void reload_action_stub(game::pmove_t* pm, int hand, const game::Weapon* weap, bool alt)
		{
			const auto reload = get_reload_hand(pm->ps, hand);
			if (reload.reloading() && !reload.delay && can_rechamber(pm->ps, weap, alt, hand))
			{
				// Only the initial delay depends on the toggle. The remaining ammo
				// time tells us whether this action is the bolt or the transfer.
				auto* base = reinterpret_cast<std::uint8_t*>(pm);
				auto* handler = *reinterpret_cast<void**>(base + handler_offset);
				auto* map = map_offset ? *reinterpret_cast<void**>(base + map_offset) : weapon::get_weapon_map(pm);
				schedule_remaining_ammo(map, pm->ps, handler, hand);
				if (reload.delay > 0)
				{
					PM_Weapon_ReloadRechamber(pm, hand, weap, alt);
					return;
				}
			}

			PM_Weapon_ReloadDelayedAction(pm, hand);
		}

		struct reload_registers
		{
			Gpq player, handler, weapon;
			Gpd hand;
			GpbLo dual_wield;
			Gpq action_weapon;
			GpbLo action_alt;
			int load_size;
			int clamp_size;
			int subtract_elapsed;
		};

		reload_registers get_reload_registers()
		{
			if (game::is_sat())
				return { rdi, r13, r12, r15d, r14b, rbp, r14b, 7, 16, 0x2E };
			if (game::is_t10())
				return { rbx, r12, r15, r14d, r13b, r12, r13b, 6, 19, 0x22 };

			return { rdi, r13, r14, r15d, r12b, r12, r13b, 5, 14, 0x16 };
		}

		// Request the first transfer again from a distinct call site. The game can
		// select a different animation on retry, so comparing durations is ambiguous.
		const std::uint8_t* install_ammo_continuation()
		{
			std::size_t return_offset = 0;
			const auto stub = utils::hook::assemble([&](utils::hook::assembler& a)
			{
				a.sub(rsp, 0x38);
				a.mov(byte_ptr(rsp, 0x20), 0);
				a.mov(dword_ptr(rsp, 0x28), -1);
				a.call(PM_SetWeaponReloadAddAmmoDelay);
				return_offset = a.offset();
				a.add(rsp, 0x38);
				a.ret();
			});

			schedule_remaining_ammo = reinterpret_cast<decltype(schedule_remaining_ammo)>(stub);
			return static_cast<const std::uint8_t*>(stub) + return_offset;
		}

		void install_reload_hooks()
		{
			if (!reload_limit || !reload_action || !handler_offset || !BG_GetAmmoInClip ||
				!BG_PlayerWeaponNeedsRechamber || !BG_RechamberBoltTime || !PM_Weapon_ReloadRechamber ||
				!PM_SetWeaponReloadAddAmmoDelay)
				return;

			if (layout && !map_offset)
				return;

			PM_Weapon_ReloadDelayedAction = reinterpret_cast<decltype(PM_Weapon_ReloadDelayedAction)>(utils::hook::follow_branch(reload_action));
			const auto regs = get_reload_registers();
			const auto continuation = install_ammo_continuation();
			const auto limit = utils::hook::assemble([=](utils::hook::assembler& a)
			{
				const auto remaining = a.newLabel();
				const auto stock = a.newLabel();

				// All three setters establish RBP after seven pushes. Only our
				// continuation needs elapsed time on the first ammo transfer.
				a.mov(rcx, reinterpret_cast<std::uintptr_t>(continuation));
				a.cmp(qword_ptr(rbp, 0x38), rcx);
				a.je(remaining);
				a.cmp(byte_ptr(rbp, 0x60), 0);
				a.jne(stock);

				a.sub(rsp, 0x40);
				a.mov(rcx, regs.player);
				a.mov(rdx, regs.handler);
				a.mov(r8, regs.weapon);
				a.mov(r9d, regs.hand);
				a.mov(byte_ptr(rsp, 0x20), sil);
				a.mov(byte_ptr(rsp, 0x28), regs.dual_wield);
				a.mov(dword_ptr(rsp, 0x30), eax);
				a.call(first_reload_delay);
				a.add(rsp, 0x40);

				a.bind(stock);
				a.embed(reload_limit, regs.load_size);
				a.jmp(reload_limit + regs.load_size);

				// Replay the native duration clamp including its local short jump,
				// then enter the subtraction directly without changing the transfer flag.
				a.bind(remaining);
				a.embed(reload_limit, regs.clamp_size);
				a.jmp(reload_limit + regs.subtract_elapsed);
			});

			// The game only passes pmove and hand to the delayed action. Its caller
			// still holds the weapon and alternate-fire flag needed to cycle the bolt.
			const auto action = utils::hook::assemble([=](utils::hook::assembler& a)
			{
				a.mov(r8, regs.action_weapon);
				a.movzx(r9d, regs.action_alt);
				a.jmp(reload_action_stub);
			});

			utils::hook::call(reload_action, action);
			utils::hook::jump(reload_limit, limit);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			if (game::is_t10() || game::is_sat())
			{
				batch.add(SETUP_POINTER(delayed_action), "74 05 45 32 C0 EB 06 44 0F B6 44 15 ? 44 0F B6 CB 49 8B");
				layout = game::is_sat() ? &sat_layout : &t10_layout;

				// CheckRechamber calls the clip count and pending-bolt checks consecutively.
				static constexpr auto ammo_check = "E8 ? ? ? ? 85 C0 0F 8E ? ? ? ? 45 0F B6 ? 49 8B D4 48 8B ? E8 ? ? ? ? 84 C0 0F 84";
				batch.add(SETUP_POINTER(BG_GetAmmoInClip), ammo_check, GRAB_CALL);
				batch.add(SETUP_POINTER(BG_PlayerWeaponNeedsRechamber), ammo_check, SETUP_MOD(add(24).rip()));

				static constexpr auto transfer = "4C 8B 86 ? ? 00 00 48 8B ? 48 8B 8E ? ? 00 00 C6 44 24 20 01 E8";
				batch.add(SETUP_OFFSET(handler_offset), transfer, SETUP_OFFSET_MOD(add(3).as<std::uint32_t&>()));
				batch.add(SETUP_OFFSET(map_offset), transfer, SETUP_OFFSET_MOD(add(13).as<std::uint32_t&>()));
				batch.add(SETUP_POINTER(PM_SetWeaponReloadAddAmmoDelay), transfer, SETUP_MOD(add(23).rip()));

				if (game::is_sat())
				{
					batch.add(SETUP_POINTER(BG_RechamberBoltTime), "E8 ? ? ? ? 8B D8 48 69 C7 38 01 00 00 48 69 CF 38 01 00 00 C7 84 28 B4 05 00 00 1C 00 00 00", GRAB_CALL);
					batch.add(SETUP_POINTER(PM_Weapon_ReloadRechamber), "E8 ? ? ? ? 48 69 CF 38 01 00 00 33 D2 44 0F B6 C7 44 89 A4 19 B4 05 00 00", GRAB_CALL);
					batch.add(SETUP_POINTER(reload_limit), "44 8B 75 F0 41 8B DE 85 C0 74 05 3B C3 0F 4C D8 85 DB 74 ? 80 7D 60 00 75 14");
					batch.add(SETUP_POINTER(reload_action), "45 84 C0 74 ? 40 0F B6 D7 48 8B CE E8 ? ? ? ? 45 39 A4 1F A0 05 00 00", SETUP_MOD(add(12)));
					return;
				}

				batch.add(SETUP_POINTER(BG_RechamberBoltTime), "E8 ? ? ? ? 41 0F B6 CE 44 8B C8 48 69 D1 98 00 00 00 41 0F B6 CE C7 84 32 F0 12 00 00 1C 00 00 00", GRAB_CALL);
				batch.add(SETUP_POINTER(PM_Weapon_ReloadRechamber), "E8 ? ? ? ? 48 69 CE 98 00 00 00 33 D2 44 0F B6 C6 44 89 B4 19 F0 12 00 00", GRAB_CALL);
				batch.add(SETUP_POINTER(reload_limit), "8B 55 E8 44 8B CA 85 C0 74 06 3B C2 44 0F 4C C8 45 33 D2 45 85 C9 0F 84 ? ? ? ? 80 7D 60 00 74 ? 85 D2");
				batch.add(SETUP_POINTER(reload_action), "44 38 B4 24 B0 00 00 00 74 ? 40 0F B6 D6 48 8B CD E8 ? ? ? ? 49 69 C7 98 00 00 00", SETUP_MOD(add(17)));
				return;
			}

			batch.add(SETUP_POINTER(delayed_action), "74 05 45 32 C0 EB 05 45 0F B6 45 00 44 8B CB");
			batch.add(SETUP_POINTER(BG_PlayerWeaponNeedsRechamber), "E8 ? ? ? ? 84 C0 0F 84 ? ? ? ? 45 33 ED 83 BE ? ? ? ? 18", GRAB_CALL);
			batch.add(SETUP_POINTER(BG_GetAmmoInClip), "E8 ? ? ? ? 85 C0 0F 8E ? ? ? ? 45 8B C7 49 8B D4 48 8B CF E8", GRAB_CALL);
			batch.add(SETUP_POINTER(BG_RechamberBoltTime), "E8 ? ? ? ? 8B D8 C7 86 ? ? ? ? 18 00 00 00", GRAB_CALL);
			batch.add(SETUP_POINTER(PM_SetWeaponReloadAddAmmoDelay), "E8 ? ? ? ? 4C 8B 64 24 ? 48 83 C4 70", GRAB_CALL);
			batch.add(SETUP_POINTER(PM_Weapon_ReloadRechamber), "E8 ? ? ? ? 45 8B C6 C7 86 ? ? ? ? 00 00 00 00", GRAB_CALL);
			batch.add(SETUP_POINTER(reload_limit), "8B 4D F0 8B F1 85 C0 74 05 3B C1 0F 4C F0 85 F6 74 ? 84 DB 74 ? 85 C9");
			batch.add(SETUP_POINTER(reload_action), "45 84 C0 74 ? 41 8B D6 E8 ? ? ? ? 48 69 C6 8C 00 00 00", SETUP_MOD(add(8)));
			batch.add(SETUP_OFFSET(handler_offset), "4C 8B 87 ? ? 00 00 48 8B D3 48 8B 8F ? ? 00 00 C6 44 24 20 01 E8",
				SETUP_OFFSET_MOD(add(3).as<std::uint32_t&>()));
		}

		void post_unpack() override
		{
			scheduler::once([]
			{
				nacs_dvar = game::Dvar_RegisterBool("pan_nacs", true, game::DVAR_NOFLAG, "");
				if (!nacs_dvar || !delayed_action)
					return;

				install_delayed_action_hook();
				install_reload_hooks();
			}, scheduler::main);
		}
	};
}

REGISTER_COMPONENT(nacs::component)
