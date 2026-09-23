#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "game/game.hpp"

#include <utils/hook.hpp>

namespace profile
{
	namespace
	{
		constexpr float default_stick_sensitivity = 4.0f;
		constexpr std::uint8_t setting_type_float = 8;

		struct setting_value
		{
			std::uint8_t type;
			std::uint8_t pad[7];
			float value;
			std::uint32_t pad2;
		};

		// ViewHorzSensitivity / ViewVertSensitivity descriptor registrations, resolved to their default fns
		std::vector<void*> stick_sensitivity_defaults;

		// profile dir = LocalUserData::platform_id_string_; offline driver swaps it after boot, so saves
		// land in a different players/<id> folder than the one loaded at startup
		constexpr std::size_t platform_id_offset = 0xB8;
		constexpr std::size_t platform_id_string_offset = 0xC0;
		constexpr std::size_t platform_id_string_size = 21;

		utils::hook::detour LocalUserData_GetByController_hook;
		std::uint64_t pinned_platform_id = 0;
		std::string pinned_platform_id_string;

		void* LocalUserData_GetByController_stub(const int controller)
		{
			const auto user = LocalUserData_GetByController_hook.invoke<std::uint8_t*>(controller);
			if (!user || controller != 0)
			{
				return user;
			}

			const auto platform_id = reinterpret_cast<std::uint64_t*>(user + platform_id_offset);
			const auto platform_id_string = reinterpret_cast<char*>(user + platform_id_string_offset);

			if (pinned_platform_id_string.empty())
			{
				if (*platform_id_string)
				{
					pinned_platform_id = *platform_id;
					pinned_platform_id_string = platform_id_string;
					printf("profile: pinned player folder %s\n", platform_id_string);
				}
			}
			else if (pinned_platform_id_string != platform_id_string)
			{
				*platform_id = pinned_platform_id;
				strncpy_s(platform_id_string, platform_id_string_size, pinned_platform_id_string.data(), _TRUNCATE);
			}

			return user;
		}

		void* (*Setting_StoreValue)(setting_value* value, void* descriptor, std::uint8_t type) = nullptr;

		void* stick_sensitivity_default_stub(void* descriptor)
		{
			setting_value value{};
			value.type = setting_type_float;
			value.value = default_stick_sensitivity;
			Setting_StoreValue(&value, descriptor, setting_type_float);
			return descriptor;
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			batch.add_multi("profile::stick_sensitivity_defaults", &stick_sensitivity_defaults,
				"48 8D 0D ? ? ? ? 48 89 48 10 C7 40 18 00 00 00 00 C7 40 1C C2 72 94 86", 2,
				SETUP_MOD(add(3).rip()));
			batch.add(SETUP_POINTER(game::LocalUserData_GetByController), "E8 ? ? ? ? 48 85 C0 74 ? 8B 08 85 C9 41 0F 9F C0", GRAB_CALL);
		}

		void post_unpack() override
		{
			if (game::LocalUserData_GetByController)
			{
				LocalUserData_GetByController_hook.create(game::LocalUserData_GetByController, LocalUserData_GetByController_stub);
			}

			if (stick_sensitivity_defaults.size() != 2)
			{
				printf("profile: stick sensitivity defaults unresolved (%zu)\n", stick_sensitivity_defaults.size());
				return;
			}

			const auto bytes = static_cast<std::uint8_t*>(stick_sensitivity_defaults[0]);
			const auto call = std::find(bytes, bytes + 0x40, 0xE8);
			if (call == bytes + 0x40)
			{
				printf("profile: setting store call not found in default fn\n");
				return;
			}

			Setting_StoreValue = memory::scanned_result<void>(call + 1).rip().as<decltype(Setting_StoreValue)>();
			std::ranges::sort(stick_sensitivity_defaults);
			const auto [first, last] = std::ranges::unique(stick_sensitivity_defaults);
			stick_sensitivity_defaults.erase(first, last);

			for (auto* const default_fn : stick_sensitivity_defaults)
			{
				utils::hook::jump(default_fn, stick_sensitivity_default_stub);
			}
		}
	};
}

//REGISTER_COMPONENT(profile::component)
