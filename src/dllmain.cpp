#include <std_include.hpp>

#include "loader/component_loader.hpp"
#include "game/game.hpp"
#include "identification/game.hpp"

#include <utils/flags.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>
#include <utils/nt.hpp>
#include <utils/hook.hpp>
#include <component/gpc/gpc_engine.hpp>
#include <component/command.hpp>

//#define HINA_BUILD

extern "C" __declspec(dllexport) DWORD XInputGetState(DWORD dwUserIndex, struct XINPUT_STATE* pState);

namespace
{
	DECLSPEC_NORETURN void WINAPI exit_hook(const int code)
	{
		component_loader::pre_destroy();
		std::exit(code);
	}

	BOOL WINAPI system_parameters_info_a(const UINT uiAction, const UINT uiParam, const PVOID pvParam, const UINT fWinIni)
	{
		static bool has_ran_unpack = false;
		if (!has_ran_unpack)
		{
			try
			{
				component_loader::find_signatures();
				component_loader::post_unpack();
			}
			catch (const std::exception& e)
			{
				MSG_BOX_ERROR(e.what());
				std::exit(1);
			}

			has_ran_unpack = true;
		}

		return SystemParametersInfoA(uiAction, uiParam, pvParam, fWinIni);
	}

	void remove_crash_file()
	{
		utils::io::remove_file("__cod23-cod");
		utils::io::remove_file("__cod");
		utils::io::remove_file("__cod25-cod");
		utils::io::remove_file("Data/data/CASCRepair.mrk"); // E_REPAIR (28)
	}

	void enable_dpi_awareness()
	{
		const utils::nt::library user32{"user32.dll"};

		{
			const auto set_dpi = user32
				? user32.get_proc<BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT)>(
					"SetProcessDpiAwarenessContext")
				: nullptr;
			if (set_dpi)
			{
				set_dpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
				return;
			}
		}

		{
			const utils::nt::library shcore{"shcore.dll"};
			const auto set_dpi = shcore
				? shcore.get_proc<HRESULT(WINAPI*)(PROCESS_DPI_AWARENESS)>(
					"SetProcessDpiAwareness")
				: nullptr;
			if (set_dpi)
			{
				set_dpi(PROCESS_PER_MONITOR_DPI_AWARE);
				return;
			}
		}

		{
			const auto set_dpi = user32
				? user32.get_proc<BOOL(WINAPI*)()>(
					"SetProcessDPIAware")
				: nullptr;
			if (set_dpi)
			{
				set_dpi();
			}
		}
	}

	void limit_parallel_dll_loading()
	{
		const utils::nt::library self;
		const auto registry_path = R"(Software\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\)" + self.
			get_name();

		HKEY key = nullptr;
		if (RegCreateKeyA(HKEY_LOCAL_MACHINE, registry_path.data(), &key) == ERROR_SUCCESS)
		{
			RegCloseKey(key);
		}

		key = nullptr;
		if (RegOpenKeyExA(
			HKEY_LOCAL_MACHINE, registry_path.data(), 0,
			KEY_ALL_ACCESS, &key) != ERROR_SUCCESS)
		{
			return;
		}

		DWORD value = 1;
		RegSetValueExA(key, "MaxLoaderThreads", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));

		RegCloseKey(key);
	}

	decltype(&XInputGetState) next_xinput_get_state = nullptr;

	DWORD xinput_get_state_stub(const DWORD user_index, XINPUT_STATE* state)
	{
		const auto result = next_xinput_get_state(user_index, state);
		if (result == ERROR_SUCCESS && state)
		{
			gpc::engine::instance().on_xinput_get_state(user_index, state);
		}

		return result;
	}

	void** find_game_xinput_import()
	{
		return utils::nt::library{}.get_iat_entry("XINPUT9_1_0.dll", "XInputGetState");
	}

	void chain_foreign_xinput_proxy()
	{
		auto* import = find_game_xinput_import();
		if (*import == reinterpret_cast<void*>(&XInputGetState))
		{
			return;
		}

		next_xinput_get_state = reinterpret_cast<decltype(next_xinput_get_state)>(*import);
		utils::hook::set<void*>(import, xinput_get_state_stub);
	}

	void main()
	{
		//enable_dpi_awareness();

		// This requires admin privilege, but I suppose many
		// people will start with admin rights if it crashes.
		//limit_parallel_dll_loading();

		command::ensure_console();
		srand(uint32_t(time(nullptr)));
#ifndef HINA_BUILD
		remove_crash_file();
#endif

		{
			auto premature_shutdown = true;
			const auto _ = gsl::finally([&premature_shutdown]()
				{
					if (premature_shutdown)
					{
						component_loader::pre_destroy();
					}
				});

			try
			{
				if (!component_loader::post_start())
				{
					return;
				}

				auto* system_parameters_info = utils::nt::library{}.get_iat_entry("user32.dll", "SystemParametersInfoA");
				if (!system_parameters_info)
					MSG_BOX_ERROR("could not find import SystemParametersInfoA");
				else
					printf("SystemParametersInfoA hooked\n");

				utils::hook::set(system_parameters_info, system_parameters_info_a);
				chain_foreign_xinput_proxy();

				if (!component_loader::post_load())
				{
					return;
				}

				premature_shutdown = false;
			}
			catch (std::exception& e)
			{
				MSG_BOX_ERROR(e.what());
			}
		}
	}
}

template <typename T>
inline T GetProxyExport(const std::string& libName, const std::string& exportName) {
	char dir[MAX_PATH]{ 0 };
	GetSystemDirectoryA(dir, sizeof(dir));

	const auto lib = utils::nt::library::load(dir + "/"s + libName);
	return lib.get_proc<T>(exportName.c_str());
}

extern "C" {
	__declspec(dllexport) DWORD XInputGetCapabilities(DWORD dwUserIndex, DWORD dwFlags, struct XINPUT_CAPABILITIES* pCapabilities) {
		static auto func = GetProxyExport<decltype(&XInputGetCapabilities)>("XInput9_1_0.dll", "XInputGetCapabilities");
		return func(dwUserIndex, dwFlags, pCapabilities);
	}

	__declspec(dllexport) DWORD XInputSetState(DWORD dwUserIndex, struct XINPUT_VIBRATION* pVibration) {
		static auto func = GetProxyExport<decltype(&XInputSetState)>("XInput9_1_0.dll", "XInputSetState");
		return func(dwUserIndex, pVibration);
	}

	__declspec(dllexport) DWORD XInputGetState(DWORD dwUserIndex, struct XINPUT_STATE* pState) {
		static auto func = GetProxyExport<decltype(&XInputGetState)>("XInput9_1_0.dll", "XInputGetState");
		const DWORD result = func(dwUserIndex, pState);
		if (result == ERROR_SUCCESS && pState)
		{
			gpc::engine::instance().on_xinput_get_state(dwUserIndex, pState);
		}
		return result;
	}

	__declspec(dllexport) int DiscordCreate()
	{
		//CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)entry_point, 0, 0, 0);
		return 1;
	}
}

BOOL WINAPI DllMain(HMODULE hModule, DWORD reason, LPVOID lpVoid)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		//while (!IsDebuggerPresent())
		//	Sleep(100);

		if (find_game_xinput_import())
		{
			game::load_base_address();
			main();
		}
	}

	return TRUE;
}
