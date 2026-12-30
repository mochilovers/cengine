#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "game/game.hpp"

#include "scheduler.hpp"

#include <utils/hook.hpp>

namespace bounces
{
	namespace
	{
		game::dvar_t_IW9* bounces_dvar = nullptr;
		std::uint8_t* walkability_check = nullptr;
		std::uint8_t* collision_query = nullptr;
		std::uint8_t* collision_slide = nullptr;
		std::uint8_t* collision_ground = nullptr;

		// StepSlideMove checks the trace before it projects velocity. Accept steep
		// slopes without changing the trace used to choose between sliding and bouncing.
		void install_walkability_hook()
		{
			const auto check = utils::hook::assemble([](utils::hook::assembler& a)
			{
				const auto accept = a.newLabel();
				const auto check_size = game::is_jup() ? 8 : 4;
				const auto branch = walkability_check + check_size;

				// The comparison is frame-relative. Jup also loads EBX before the JNE.
				a.embed(walkability_check, check_size);
				a.jne(accept);
				a.test_bool(&bounces_dvar->current.enabled);
				a.jne(accept);
				a.jmp(branch + 2);

				a.bind(accept);
				a.jmp(utils::hook::follow_branch(branch));
			});

			utils::hook::jump(walkability_check, check);
		}

		void install_collision_hooks(const void* mode)
		{
			// These three tests select the old step-slide path when the collision
			// mode is zero. Leave the shared mode untouched, including while enabled.
			const auto check = utils::hook::assemble([mode](utils::hook::assembler& a)
			{
				const auto stock = a.newLabel();
				a.test_bool(&bounces_dvar->current.enabled);
				a.je(stock);
				a.cmp(eax, eax);
				a.ret();

				a.bind(stock);
				a.push(rax);
				a.mov(rax, reinterpret_cast<std::uintptr_t>(mode));
				a.cmp(dword_ptr(rax), 0);
				a.pop(rax);
				a.ret();
			});

			// CALL, RET and NOP preserve the flags consumed by SETNE / Jcc.
			for (auto* site : { collision_query, collision_slide })
			{
				utils::hook::call(site, check);
				utils::hook::nop(site + 5, 2);
			}

			// The ground test uses the zero in EAX instead of an immediate.
			utils::hook::call(collision_ground, check);
			utils::hook::nop(collision_ground + 5, 1);
		}

		struct velocity_t
		{
			float x, y, z;

			velocity_t operator+(const velocity_t& other) const
			{
				return { x + other.x, y + other.y, z + other.z };
			}

			float dot_xy(const velocity_t& other) const
			{
				return x * other.x + y * other.y;
			}

			float dot(const velocity_t& other) const
			{
				return dot_xy(other) + z * other.z;
			}
		};

		constexpr std::uint16_t entitynum_none = 0x7FF;
		constexpr float min_impact_speed = 50.0f;
		constexpr float leave_ground_speed = 10.0f;

		struct pmove_ground
		{
			char pad[0x5D];
			bool touched;
		};

		void (*PM_ProjectVelocity)(game::pmove_t*, const velocity_t*, const velocity_t*, velocity_t*);
		std::uint8_t* step_entry = nullptr;
		std::uint8_t* step_call = nullptr;
		std::uint8_t* step_height = nullptr;
		std::uint8_t* reject_step = nullptr;
		std::uint8_t* accept_step = nullptr;
		std::uint8_t* step_slowdown = nullptr;
		std::uint32_t arrival_slot = 0;
		std::uint32_t correction_slot = 0;
		std::uint8_t* air_clip_call = nullptr;
		std::uint32_t ground_entity_offset = 0;
		std::uint32_t other_flags_offset = 0;
		std::uint32_t ground_offset = 0;
		std::uint32_t velocity_offset = 0;
		std::uint32_t step_velocity_offset = 0;
		std::uint32_t walkable_offset = 0;
		utils::hook::detour clip_velocity_hook;

		bool airborne(game::pmove_t* pm)
		{
			const auto* ps = reinterpret_cast<const std::uint8_t*>(pm->ps);
			return *reinterpret_cast<const std::uint16_t*>(ps + ground_entity_offset) == entitynum_none;
		}

		std::optional<velocity_t> bounce_velocity(game::pmove_t* pm, const velocity_t& velocity, const velocity_t& normal)
		{
			if (velocity.z >= 0.0f || velocity.dot_xy(normal) >= 0.0f ||
				-velocity.dot(normal) < min_impact_speed || !airborne(pm))
				return {};

			velocity_t result{};
			PM_ProjectVelocity(pm, &velocity, &normal, &result);
			if (result.z > 0.0f)
				return result;

			return {};
		}

		enum class step_result
		{
			stock,
			slide,
			bounce
		};

		step_result choose_step(game::pmove_t* pm, game::pml_t* pml, const velocity_t& normal,
			const velocity_t& arrival, velocity_t& correction)
		{
			const auto* movement = reinterpret_cast<const std::uint8_t*>(pm);
			const auto* ground = *reinterpret_cast<const pmove_ground* const*>(movement + ground_offset);
			if (ground->touched && arrival.z > 0.0f && arrival.dot(normal) > leave_ground_speed && airborne(pm))
				return step_result::slide;

			const auto* trace = reinterpret_cast<const std::uint8_t*>(&normal);
			if (*reinterpret_cast<const bool*>(trace + walkable_offset))
				return step_result::stock;

			const auto projected = bounce_velocity(pm, arrival, normal);
			if (!projected)
				return step_result::stock;

			// The incoming velocity excludes the collision push, so there is
			// nothing to subtract or clamp in UpdatePlayerCollision.
			correction = {};

			// StepSlideMove adds a separate velocity on entry and removes it on
			// exit. Express the projection in the same frame as the step.
			const auto* local = reinterpret_cast<const std::uint8_t*>(pml);
			const auto& step_velocity = *reinterpret_cast<const velocity_t*>(local + step_velocity_offset);
			auto* ps = reinterpret_cast<std::uint8_t*>(pm->ps);
			*reinterpret_cast<velocity_t*>(ps + velocity_offset) = *projected + step_velocity;

			if (game::is_jup())
				pml->impact_speed = 0.0f;

			// Keep this velocity even if the impact happened late in the move
			// and the player travelled less than half the expected distance.
			*reinterpret_cast<std::uint32_t*>(ps + other_flags_offset) |= 1;
			return step_result::bounce;
		}

		void install_step_hooks()
		{
			// StepSlideMove sets RBP relative to its entry RSP. Only its call
			// from UpdatePlayerCollision owns the two velocity slots below.
			const auto return_slot = -memory::scanned_result<>(step_entry).add(21).as<std::int32_t&>();
			const auto caller = return_slot + static_cast<int>(sizeof(void*));

			const auto choose = utils::hook::assemble([=](utils::hook::assembler& a)
			{
				const auto stock = a.newLabel();
				const auto slide = a.newLabel();
				a.test_bool(&bounces_dvar->current.enabled);
				a.je(stock);
				a.mov(rax, reinterpret_cast<std::uintptr_t>(step_call + 5));
				a.cmp(qword_ptr(rbp, return_slot), rax);
				a.jne(stock);

				// This is the first argument load for the height test. All live
				// movement values are in nonvolatile registers or on the stack.
				a.sub(rsp, 0x30);
				a.mov(rcx, game::is_jup() ? rdi : rsi);
				a.mov(rdx, game::is_jup() ? rsi : r14);
				a.lea(r8, ptr(rbp, game::is_jup() ? 0x10 : -0x10));
				a.lea(r9, ptr(rbp, caller + arrival_slot));
				a.lea(rax, ptr(rbp, caller + correction_slot));
				a.mov(qword_ptr(rsp, 0x20), rax);
				a.call(choose_step);
				a.add(rsp, 0x30);
				a.cmp(eax, static_cast<int>(step_result::stock));
				a.je(stock);
				a.cmp(eax, static_cast<int>(step_result::slide));
				a.je(slide);

				// Skip the height and distance tests and the game's second projection.
				a.jmp(accept_step);

				a.bind(slide);
				a.jmp(reject_step);

				a.bind(stock);
				a.embed(step_height, 5);
				a.jmp(step_height + 5);
			});

			const auto slowdown = utils::hook::assemble([](utils::hook::assembler& a)
			{
				const auto stock = a.newLabel();
				const auto done = a.newLabel();

				// The original JE skips step friction when slow_down is false.
				a.test_bool(&bounces_dvar->current.enabled);
				a.je(stock);
				a.cmp(word_ptr(game::is_jup() ? r13 : rdi, ground_entity_offset), entitynum_none);
				a.je(done);
				a.bind(stock);
				a.embed(step_slowdown, 5);
				a.bind(done);
				a.jmp(step_slowdown + 5);
			});

			utils::hook::jump(step_height, choose);
			utils::hook::jump(step_slowdown, slowdown);
		}

		void clip_velocity_stub(game::pmove_t* pm, const velocity_t* velocity, const velocity_t* normal,
			const velocity_t* up, float overclip, velocity_t* result)
		{
			if (up && pm && game::dvar_is_enabled_safe(bounces_dvar) && airborne(pm))
				up = nullptr;

			clip_velocity_hook.invoke<void>(pm, velocity, normal, up, overclip, result);
		}

		void air_clip_stub(game::pmove_t* pm, const velocity_t* velocity, const velocity_t* normal,
			const velocity_t* up, float overclip, velocity_t* result)
		{
			// AirMove clips in place before stepping. Keep the incoming velocity for a possible bounce.
			if (!game::dvar_is_enabled_safe(bounces_dvar) || !bounce_velocity(pm, *velocity, *normal))
				clip_velocity_hook.invoke<void>(nullptr, velocity, normal, up, overclip, result);
		}

		void install_velocity_hooks()
		{
			// AirMove passes a null first argument to the clip routine, but still
			// has its pmove in RDI. Forward that to the bounce check.
			const auto stub = utils::hook::assemble([](utils::hook::assembler& a)
			{
				a.mov(rcx, rdi);
				a.jmp(air_clip_stub);
			});

			clip_velocity_hook.create(utils::hook::follow_branch(air_clip_call), clip_velocity_stub);
			utils::hook::call(air_clip_call, stub);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			batch.add(SETUP_POINTER(collision_ground), "39 05 ? ? ? ? C5 FA 11 4C 24 70");
			static constexpr auto air_clip =
				"4C 8B 87 ? ? 00 00 48 8D 53 ? C5 FA 10 05 ? ? ? ? 48 89 54 24 28 49 83 C0 10 45 33 C9 33 C9 C5 FA 11 44 24 20 E8";
			batch.add(SETUP_POINTER(air_clip_call), air_clip, SETUP_MOD(add(39)));
			batch.add(SETUP_OFFSET(ground_offset), air_clip, SETUP_OFFSET_MOD(add(3).as<std::uint32_t&>()));
			batch.add(SETUP_OFFSET(velocity_offset), air_clip, SETUP_OFFSET_MOD(add(10).as<std::uint8_t&>()));

			if (game::is_t10() || game::is_sat())
			{
				batch.add(SETUP_POINTER(collision_query), "E8 ? ? ? ? 84 C0 0F 85 ? ? ? ? F6 47 1C 01 C5 78 29 ? 24 ? 01 00 00", GRAB_CALL);
				batch.add(SETUP_POINTER(collision_slide), "83 3D ? ? ? ? 00 0F 85 ? ? ? ? 4C 89 ? 24 ? 01 00 00 4C 8B ? 08");
				static constexpr auto slope = "80 7D ? 00 75 2F 48 8B CF E8 ? ? ? ? 84 C0 75 ? 45 84 ED 75";
				batch.add(SETUP_POINTER(walkability_check), slope);
				// The normal is at RBP-0x10, the walkable byte at RBP+disp8.
				batch.add(SETUP_OFFSET(walkable_offset), slope, SETUP_OFFSET_MOD(add(2).as<std::uint8_t&>() + 0x10));
				batch.add(SETUP_POINTER(step_entry), "48 8B C4 48 89 58 18 55 56 57 41 54 41 55 41 56 41 57 48 8D A8 ? ? FF FF 48 81 EC F0 01 00 00 C5 F8 29 70 B8 C5 78 29 40 98");
				batch.add(SETUP_OFFSET(step_velocity_offset), "C4 C1 7A 10 86 ? ? 00 00 48 8D 5F ? C5 FA 58 0B C5 FA 11 0B C4 C1 7A 10 86",
					SETUP_OFFSET_MOD(add(5).as<std::uint32_t&>()));
				batch.add(SETUP_POINTER(step_height), "48 8D 54 24 60 48 8D 8E ? ? 00 00 E8 ? ? ? ? 48 8D 54 24 70 48 8D 8E ? ? 00 00 C5 F8 28 F8");
				batch.add(SETUP_POINTER(reject_step), "C4 C1 0A 58 CE C5 FA 59 C1 C5 F8 2F F0 0F 87 ? ? ? ? ? 8D ? ? 48 8B CE", SETUP_MOD(add(15).rip()));
				batch.add(SETUP_POINTER(accept_step), "45 84 ED 74 10 4C 8D 44 24 70 48 8B D7 48 8B CE E8 ? ? ? ? 48 8D 57 ? 48 8D 8E");
				batch.add(SETUP_POINTER(step_slowdown), "80 7C 24 52 00 0F 84 ? ? ? ? 45 84 FF 75 ? 45 84 ED 0F 84");
				batch.add(SETUP_OFFSET(ground_entity_offset), "0F B7 87 ? ? 00 00 66 41 3B C0 74 ? 66 85 C0 75 ? 48 8B CF E8",
					SETUP_OFFSET_MOD(add(3).as<std::uint32_t&>()));

				if (game::is_sat())
				{
					batch.add(SETUP_POINTER(PM_ProjectVelocity), "48 8D 57 64 48 8B CE 4C 8B CA 4C 8D 45 F0 E8 ? ? ? ? EB", SETUP_MOD(add(15).rip()));
					batch.add(SETUP_POINTER(step_call), "E8 ? ? ? ? 44 0F B6 44 24 40 48 8B D7 48 8B 8F ? ? 00 00 E8 ? ? ? ? 48 8B 05");
					batch.add(SETUP_OFFSET(arrival_slot), "C5 FA 10 4B 64 C5 FA 11 4C 24 ? C5 FA 10 43 68 C5 FA 11 44 24 ? C5 FA 10 4B 6C",
						SETUP_OFFSET_MOD(add(10).as<std::uint8_t&>()));
					batch.add(SETUP_OFFSET(correction_slot), "C5 FA 10 5C 24 ? C4 C1 78 2E DB C5 FA 10 4C 24 ? C5 FA 10 54 24 ?",
						SETUP_OFFSET_MOD(add(5).as<std::uint8_t&>()));
					batch.add(SETUP_OFFSET(other_flags_offset), "F6 86 ? ? 00 00 01 0F 85 ? ? ? ? F7 46 20 00 00 40 00 0F 85",
						SETUP_OFFSET_MOD(add(2).as<std::uint32_t&>()));
				}
				else
				{
					batch.add(SETUP_POINTER(PM_ProjectVelocity), "4C 8D 4F 60 48 8B CE 48 8D 57 60 4C 8D 45 F0 E8 ? ? ? ? EB", SETUP_MOD(add(16).rip()));
					batch.add(SETUP_POINTER(step_call), "E8 ? ? ? ? 48 8B 05 ? ? ? ? 80 78 28 00 74 ? C5 FA 10 47 60 C5 FA 10 1D ? ? ? ? C5 FA 5C CF");
					batch.add(SETUP_OFFSET(arrival_slot), "C5 FA 10 4F 60 C5 FA 11 4C 24 ? C5 FA 10 47 64 C5 FA 11 44 24 ? C5 FA 10 4F 68",
						SETUP_OFFSET_MOD(add(10).as<std::uint8_t&>()));
					batch.add(SETUP_OFFSET(correction_slot), "C5 FA 10 4C 24 ? C4 C1 78 2E CB C5 7A 10 2D ? ? ? ? C5 FA 10 54 24 ? C5 FA 10 5C 24 ?",
						SETUP_OFFSET_MOD(add(5).as<std::uint8_t&>()));
					batch.add(SETUP_OFFSET(other_flags_offset), "F6 87 ? ? 00 00 01 0F 85 ? ? ? ? 8B 47 20 C1 E8 16 A8 01 0F 85",
						SETUP_OFFSET_MOD(add(2).as<std::uint32_t&>()));
				}
				return;
			}

			batch.add(SETUP_POINTER(collision_query), "E8 ? ? ? ? 84 C0 0F 85 ? ? ? ? 41 0F B6 45 18 33 C9", GRAB_CALL);
			batch.add(SETUP_POINTER(collision_slide), "83 3D ? ? ? ? 00 0F 85 ? ? ? ? 8B 05 ? ? ? ? 49 89 5B 18");
			static constexpr auto slope = "80 7D ? 00 8B 5C 24 ? 75 ? 84 DB 75 ? 48 8D 55 10";
			batch.add(SETUP_POINTER(walkability_check), slope);
			batch.add(SETUP_OFFSET(walkable_offset), slope, SETUP_OFFSET_MOD(add(2).as<std::uint8_t&>() - 0x10));
			batch.add(SETUP_POINTER(PM_ProjectVelocity), "4C 8B DC 55 56 57 48 81 EC 90 00 00 00 C4 C1 78 29 73 D8");
			batch.add(SETUP_POINTER(step_entry), "48 8B C4 48 89 58 18 55 56 57 41 54 41 55 41 56 41 57 48 8D A8 ? ? FF FF 48 81 EC 10 02 00 00 C5 F8 29 78 A8");
			batch.add(SETUP_POINTER(step_call), "E8 ? ? ? ? 40 84 F6 74 ? 48 8B 83 ? ? 00 00 83 60 0C F7");
			batch.add(SETUP_OFFSET(arrival_slot), "C4 C1 7A 10 4F 4C C5 FA 11 4C 24 ? C4 C1 7A 10 47 50 C5 FA 11 44 24 ? C4 C1 7A 10 47 54",
				SETUP_OFFSET_MOD(add(11).as<std::uint8_t&>()));
			batch.add(SETUP_OFFSET(correction_slot), "C5 FA 10 44 24 ? C4 C1 78 2E C3 75 ? C5 FA 10 44 24 ? C4 C1 78 2E C3 75 ?",
				SETUP_OFFSET_MOD(add(5).as<std::uint8_t&>()));
			batch.add(SETUP_OFFSET(step_velocity_offset), "4D 8D 7D 4C C4 C1 7A 10 07 C5 FA 58 8E ? ? 00 00 C4 C1 7A 11 0F C4 C1 7A 10 47 04",
				SETUP_OFFSET_MOD(add(13).as<std::uint32_t&>()));
			batch.add(SETUP_POINTER(step_height), "48 8D 54 24 68 49 8B CC E8 ? ? ? ? 48 8D 54 24 78 49 8B CC C5 F8 28 F8");
			batch.add(SETUP_POINTER(reject_step), "C5 F2 58 C9 C5 FA 59 C1 C5 F8 2F F0 0F 87 ? ? ? ? 4D 8B CF 4C 8D 45 10", SETUP_MOD(add(14).rip()));
			batch.add(SETUP_POINTER(accept_step), "84 DB 74 10 4C 8D 44 24 78 49 8B D5 48 8B CF E8 ? ? ? ? 49 8B D6 49 8B CC");
			batch.add(SETUP_POINTER(step_slowdown), "80 7C 24 53 00 0F 84 ? ? ? ? 80 7C 24 50 00 75 ? 84 DB 0F 84");
			batch.add(SETUP_OFFSET(ground_entity_offset), "0F BF 86 ? ? 00 00 3B C8 0F 84 ? ? ? ? E8 ? ? ? ? 84 C0 0F 84",
				SETUP_OFFSET_MOD(add(3).as<std::uint32_t&>()));
			batch.add(SETUP_OFFSET(other_flags_offset), "83 8E ? ? 00 00 01 C5 FA 11 56 54 C5 7A 10 25",
				SETUP_OFFSET_MOD(add(2).as<std::uint32_t&>()));
		}

		void post_unpack() override
		{
			scheduler::once([]
			{
				bounces_dvar = game::Dvar_RegisterBool("pan_bounces", true, game::DVAR_NOFLAG, "");
				if (!bounces_dvar || !walkability_check || !collision_query || !collision_slide || !collision_ground ||
					!step_entry || !step_call || !step_height || !reject_step || !accept_step || !step_slowdown ||
					!arrival_slot || !correction_slot || !PM_ProjectVelocity || !air_clip_call ||
					!ground_entity_offset || !other_flags_offset || !ground_offset || !velocity_offset || !step_velocity_offset || !walkable_offset)
					return;

				if (utils::hook::follow_branch(step_call) != step_entry)
					return;

				// CMP [rip+disp32], 0 has one trailing byte. Verify both immediate
				// comparisons reference the same mode as CMP [rip+disp32], EAX.
				const auto mode = memory::scanned_result<>(collision_ground).add(2).rip().get();
				for (auto* site : { collision_query, collision_slide })
				{
					if (memory::scanned_result<>(site).add(2).rip().add(1).get() != mode)
						return;
				}

				install_walkability_hook();
				install_collision_hooks(mode);
				install_step_hooks();
				install_velocity_hooks();
			}, scheduler::main);
		}
	};
}

REGISTER_COMPONENT(bounces::component)
