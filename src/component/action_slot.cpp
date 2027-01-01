#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "call_spoofer.hpp"

#include <utils/hook.hpp>

namespace action_slot
{
	namespace
	{
		constexpr auto action_name = "actionslot4"sv;
		constexpr std::uint8_t dpad_right = 0x13;
		constexpr std::uint16_t no_action = 0x1FF;
		constexpr std::uint32_t action_down = 1u << 16;
		constexpr std::uint32_t catcher_menu = 0x40;
		constexpr std::size_t action_count_offset = 0x18;
		constexpr std::size_t actions_offset = 0x20;
		constexpr std::size_t action_stride = 0xB8;

		void (*CL_KeyEvent)(int local_client, int controller, std::uint8_t key, std::uint8_t down, std::uint32_t time, std::uint8_t repeat) = nullptr;
		void (*CL_DispatchAction)(int local_client, std::uint32_t action, std::uint8_t key, std::uint8_t released_by_ui) = nullptr;
		std::uint16_t (*Key_GetAction)(int local_client, int layer, std::uint8_t key, std::uint8_t down) = nullptr;
		bool (*Key_IsCatcherActive)(int local_client, std::uint32_t mask) = nullptr;
		std::uint8_t** input_actions = nullptr;

		utils::hook::detour key_event_hook;
		utils::hook::detour dispatch_action_hook;

		std::optional<std::uint16_t> target_action;
		std::optional<std::uint8_t> held_key;
		bool dispatched = false;

		std::optional<std::uint16_t> find_action(const std::string_view name)
		{
			const auto* asset = *input_actions;
			if (!asset)
			{
				return {};
			}

			const auto count = *reinterpret_cast<const std::uint32_t*>(asset + action_count_offset);
			const auto* actions = *reinterpret_cast<const std::uint8_t* const*>(asset + actions_offset);
			for (auto i = 0u; i < count; ++i)
			{
				const auto* entry_name = *reinterpret_cast<const char* const*>(actions + i * action_stride);
				if (entry_name && entry_name == name)
				{
					return static_cast<std::uint16_t>(i);
				}
			}

			return {};
		}

		void dispatch_action_stub(const int local_client, const std::uint32_t action, const std::uint8_t key, const std::uint8_t released_by_ui)
		{
			dispatched |= target_action == static_cast<std::uint16_t>(action);
			call_spoofer::spoof_hook_invoke<void>(dispatch_action_hook, local_client, action, key, released_by_ui);
		}

		std::uint16_t get_action(const int local_client, const int layer, const std::uint8_t key)
		{
			return call_spoofer::spoof_call(Key_GetAction, local_client, layer, key, std::uint8_t{1});
		}

		bool is_bound_to_target(const int local_client, const std::uint8_t key)
		{
			const auto menu_action = get_action(local_client, 0, key);
			const auto game_action = get_action(local_client, 1, key);
			if (menu_action == *target_action || game_action == *target_action)
			{
				return true;
			}

			return key == dpad_right && menu_action == no_action && game_action == no_action;
		}

		void key_event_stub(const int local_client, const int controller, const std::uint8_t key, const std::uint8_t down, const std::uint32_t time, const std::uint8_t repeat)
		{
			if (!target_action)
			{
				target_action = find_action(action_name);
			}

			const auto pressed = target_action && down && !held_key && is_bound_to_target(local_client, key);
			const auto released = !down && held_key == key;

			dispatched = false;
			call_spoofer::spoof_hook_invoke<void>(key_event_hook, local_client, controller, key, down, time, repeat);

			if (pressed)
			{
				if (!dispatched && !call_spoofer::spoof_call(Key_IsCatcherActive, local_client, std::uint32_t{catcher_menu}))
				{
					CL_DispatchAction(local_client, *target_action | action_down, key, false);
				}

				if (dispatched)
				{
					held_key = key;
				}
			}
			else if (released)
			{
				held_key.reset();
				if (!dispatched)
				{
					CL_DispatchAction(local_client, *target_action, key, false);
				}
			}
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			if (!game::is_t10())
			{
				return;
			}

			batch.add(SETUP_POINTER(CL_KeyEvent),
				"40 55 53 56 41 54 41 56 48 8D AC 24 ? ? ? ? 48 81 EC ? ? ? ? 45 0F B6 E0 41 0F B6 F1 48 63 D9 44 8B F2");
			batch.add(SETUP_POINTER(CL_DispatchAction),
				"44 88 4C 24 20 44 88 44 24 18 89 54 24 10 55 53 56 57 41 56 41 57 48 8D 6C 24 ? 48 81 EC ? ? ? ? 48 63 F1 45 0F B6 F9 0F B7 CA");
			batch.add(SETUP_POINTER(Key_GetAction),
				"44 88 4C 24 20 53 57 41 54 41 55 41 56 41 57 48 83 EC ? 4C 63 E1 41 8B CC 45 0F B6 F0 44 8B EA");
			batch.add(SETUP_POINTER(Key_IsCatcherActive),
				"48 63 C1 48 69 C8 EC 01 00 00 48 8D 05 ? ? ? ? 85 14 01 0F 95 C0 C3");
			batch.add(SETUP_POINTER(input_actions),
				"B8 FF 01 00 00 66 3B C8 75 03 33 C0 C3 0F B7 C1 48 69 D0 B8 00 00 00 48 8B 05 ? ? ? ? 48 8B 48 20 "
				"0F B7 84 0A 96 00 00 00 C3", SETUP_MOD(add(0x1A).rip()));
		}

		void post_unpack() override
		{
			if (!CL_KeyEvent || !CL_DispatchAction || !Key_GetAction || !Key_IsCatcherActive || !input_actions)
			{
				return;
			}

			dispatch_action_hook.create(CL_DispatchAction, dispatch_action_stub);
			key_event_hook.create(CL_KeyEvent, key_event_stub);
		}
	};
}

REGISTER_COMPONENT(action_slot::component)
