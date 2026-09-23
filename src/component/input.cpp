#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "game/game.hpp"

#include "scheduler.hpp"

#include <utils/hook.hpp>

namespace input
{
	namespace
	{
		game::dvar_t_IW9* mixed_input_dvar = nullptr;

		// read by the CreateCmd trampolines, refreshed from the dvar once per frame
		volatile std::uint8_t mixed_input_active = 0;
		volatile std::uint8_t stick_look_pending = 0;
		float stick_look[2] = {};

		void* mouse_zero_patch = nullptr;
		void* mouse_sens_gate = nullptr;
		void* createcmd_gamepad_tail = nullptr;
		void* createcmd_mouse_check = nullptr;
		void* createcmd_move_start = nullptr;

		bool (*CL_Input_IsGamepadEnabled)(int localClientNum) = nullptr;
		std::uint8_t (*KeyBindsDef_FindCtxByName)(const char* name) = nullptr;
		void (*KeyBinds_AddCtxToSet)(void* set, std::uint8_t ctx) = nullptr;
		void* CL_KeyBinds_AddInputMethodCtxToSet = nullptr;
		const char* kbm_ctx_name = nullptr;

		constexpr std::uint8_t ctx_not_found = 0x40;

		utils::hook::detour add_input_method_ctx_hook;
		void add_input_method_ctx_stub(int localClientNum, void* set)
		{
			add_input_method_ctx_hook.invoke<void>(localClientNum, set);

			if (!game::dvar_is_enabled_safe(mixed_input_dvar) || !CL_Input_IsGamepadEnabled(localClientNum))
			{
				return;
			}

			const auto ctx = KeyBindsDef_FindCtxByName(kbm_ctx_name);
			if (ctx != ctx_not_found)
			{
				KeyBinds_AddCtxToSet(set, ctx);
			}
		}

		std::uint8_t* rel32_target(void* branch, const std::size_t opcode_size)
		{
			auto* const bytes = static_cast<std::uint8_t*>(branch);
			return bytes + opcode_size + 4 + *reinterpret_cast<std::int32_t*>(bytes + opcode_size);
		}

		// gamepad look sits in [rsp+38h]/[rsp+3Ch] when the gamepad path ends; stash it,
		// run the mouse block as if kbm, then add the stick back once the mouse block is done
		void install_createcmd_trampolines()
		{
			auto* const gamepad_tail = static_cast<std::uint8_t*>(createcmd_gamepad_tail) + 17;
			auto* const original_target = rel32_target(gamepad_tail, 1);
			auto* const mouse_body = static_cast<std::uint8_t*>(createcmd_mouse_check) + 4;

			auto* const stash_stick = utils::hook::assemble([=](utils::hook::assembler& a)
			{
				auto passthrough = a.newLabel();

				a.mov(rax, reinterpret_cast<std::uint64_t>(&mixed_input_active));
				a.cmp(byte_ptr(rax), 0);
				a.jz(passthrough);

				a.mov(rax, reinterpret_cast<std::uint64_t>(stick_look));
				a.vmovss(xmm0, dword_ptr(rsp, 0x38));
				a.vmovss(dword_ptr(rax), xmm0);
				a.vmovss(xmm0, dword_ptr(rsp, 0x3C));
				a.vmovss(dword_ptr(rax, 4), xmm0);

				a.mov(rax, reinterpret_cast<std::uint64_t>(&stick_look_pending));
				a.mov(byte_ptr(rax), 1);
				a.jmp(mouse_body);

				a.bind(passthrough);
				a.jmp(original_target);
			});

			auto* const move_start = static_cast<std::uint8_t*>(createcmd_move_start) + 6;
			auto* const move_resume = move_start + 7;

			auto* const add_stick = utils::hook::assemble([=](utils::hook::assembler& a)
			{
				auto skip = a.newLabel();

				a.mov(rax, reinterpret_cast<std::uint64_t>(&stick_look_pending));
				a.cmp(byte_ptr(rax), 0);
				a.jz(skip);
				a.mov(byte_ptr(rax), 0);

				a.mov(rax, reinterpret_cast<std::uint64_t>(stick_look));
				a.vmovss(xmm0, dword_ptr(rsp, 0x38));
				a.vaddss(xmm0, xmm0, dword_ptr(rax));
				a.vmovss(dword_ptr(rsp, 0x38), xmm0);
				a.vmovss(xmm0, dword_ptr(rsp, 0x3C));
				a.vaddss(xmm0, xmm0, dword_ptr(rax, 4));
				a.vmovss(dword_ptr(rsp, 0x3C), xmm0);

				a.bind(skip);
				a.mov(rax, game::base_address);
				a.jmp(move_resume);
			});

			utils::hook::jump(gamepad_tail, stash_stick);
			utils::hook::nop(move_start, 7);
			utils::hook::jump(move_start, add_stick);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			batch.add("input::mouse_zero_patch", &mouse_zero_patch,
				"3C 04 75 09 33 C0 41 89 04 24 41 89 07 48 81 C4",
				SETUP_MOD(add(4)));

			batch.add("input::mouse_sens_gate", &mouse_sens_gate,
				"8B C8 E8 ? ? ? ? 3C 02 0F 84 ? ? 00 00 8B CF E8 ? ? ? ? 8B C8 E8 ? ? ? ? 3C 04 74 ?");

			batch.add("input::createcmd_gamepad_tail", &createcmd_gamepad_tail,
				"BA 05 00 00 00 41 8B CC E8 ? ? ? ? C5 78 28 C8 E9 ? ? ? ? 48 03 C7 41 81 4D 00 00 00 00 80");

			batch.add("input::createcmd_mouse_check", &createcmd_mouse_check,
				"3C 01 75 ? C5 FA 10 85 80 00 00 00 C5 FA 10 8D 88 00 00 00 4C 8D 44 24 38 41 8B CC "
				"48 8D 54 24 3C C5 FA 11 44 24 3C C5 FA 11 4C 24 38 E8");

			batch.add("input::createcmd_move_start", &createcmd_move_start,
				"C5 FA 11 44 24 3C 48 8D 05 ? ? ? ? 48 8D 88 ? ? ? ? 48 03 CF E8");

			batch.add("input::CL_KeyBinds_AddInputMethodCtxToSet", &CL_KeyBinds_AddInputMethodCtxToSet,
				"48 89 5C 24 08 57 48 83 EC 20 48 8B DA BF 80 08 00 00 E8 ? ? ? ? 65 48 8B 0C 25 58 00 00 00 84 C0");

			batch.add("input::CL_Input_IsGamepadEnabled", reinterpret_cast<void**>(&CL_Input_IsGamepadEnabled),
				"48 89 5C 24 08 57 48 83 EC 20 48 8B DA BF 80 08 00 00 E8 ? ? ? ? 65 48 8B 0C 25 58 00 00 00 84 C0",
				SETUP_MOD(add(19).rip()));

			// gpad branch of AddInputMethodCtxToSet: lea name / call FindCtxByName / ... / jmp AddCtxToSet
			batch.add("input::KeyBindsDef_FindCtxByName", reinterpret_cast<void**>(&KeyBindsDef_FindCtxByName),
				"48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8D 0D ? ? ? ? 88 05 ? ? ? ? E8 ? ? ? ? 0F B6 15 ? ? ? ? "
				"48 8B CB 48 8B 5C 24 30 48 83 C4 20 5F E9",
				SETUP_MOD(add(8).rip()));

			batch.add("input::KeyBinds_AddCtxToSet", reinterpret_cast<void**>(&KeyBinds_AddCtxToSet),
				"48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8D 0D ? ? ? ? 88 05 ? ? ? ? E8 ? ? ? ? 0F B6 15 ? ? ? ? "
				"48 8B CB 48 8B 5C 24 30 48 83 C4 20 5F E9",
				SETUP_MOD(add(51).rip()));

			// kbm branch follows the gpad branch's tail jmp
			batch.add("input::kbm_ctx_string", reinterpret_cast<void**>(const_cast<char**>(&kbm_ctx_name)),
				"E9 ? ? ? ? 39 05 ? ? ? ? 7E ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 83 3D ? ? ? ? FF 75 ? 48 8D 0D ? ? ? ? E8",
				SETUP_MOD(add(37).rip()));
		}

		void post_unpack() override
		{
			scheduler::once([]
			{
				mixed_input_dvar = game::Dvar_RegisterBool("pan_mixedinput", false, game::DVAR_NOFLAG, "");
			}, scheduler::main);

			scheduler::loop([]
			{
				mixed_input_active = game::dvar_is_enabled_safe(mixed_input_dvar) ? 1 : 0;
			}, scheduler::main);

			if (mouse_zero_patch)
			{
				utils::hook::nop(mouse_zero_patch, 9);
			}

			if (mouse_sens_gate)
			{
				utils::hook::nop(static_cast<std::uint8_t*>(mouse_sens_gate) + 9, 6);
				utils::hook::nop(static_cast<std::uint8_t*>(mouse_sens_gate) + 31, 2);
			}

			if (createcmd_gamepad_tail && createcmd_mouse_check && createcmd_move_start)
			{
				install_createcmd_trampolines();
			}

			if (CL_KeyBinds_AddInputMethodCtxToSet && CL_Input_IsGamepadEnabled &&
				KeyBindsDef_FindCtxByName && KeyBinds_AddCtxToSet && kbm_ctx_name)
			{
				add_input_method_ctx_hook.create(CL_KeyBinds_AddInputMethodCtxToSet, add_input_method_ctx_stub);
			}
		}
	};
}

//REGISTER_COMPONENT(input::component)
