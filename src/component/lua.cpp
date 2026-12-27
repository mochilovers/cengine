#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "call_spoofer.hpp"
#include "command.hpp"
#include "lua.hpp"

#include "game/game.hpp"
#include <identification/game.hpp>

#include <utils/io.hpp>

namespace lua
{
	namespace
	{
		struct lua_State;

		constexpr auto globals_index = -10002;

		lua_State** lui_vm{};
		void* call_trampoline{};

		void (*getfield)(lua_State* state, int index, const char* name){};
		void (*pushstring)(lua_State* state, const char* value){};
		const char* (*tolstring)(lua_State* state, int index, std::size_t* length){};
		void (*settop)(lua_State* state, int index){};
		int (*gettop)(lua_State* state){};
		const char* (*traceback)(lua_State* state){};
		int (*protected_call)(lua_State* state, int arguments, int results){};
		void (*enter_lui_lock)(){};
		void (*leave_lui_lock)(){};

		template <typename Ret, typename... Args>
		Ret call(Ret (*function)(Args...), std::type_identity_t<Args>... args)
		{
			return call_spoofer::spoof_call_trampoline<Ret, Args...>(call_trampoline, function, args...);
		}

		std::string error_text(lua_State* state, const int top)
		{
			const auto* text = call(gettop, state) > top ? call(tolstring, state, -1, nullptr) : nullptr;
			if (!text)
			{
				text = call(traceback, state);
			}

			return text ? text : "";
		}

		bool call_function(lua_State* state, const int top, const int arguments, const int results, std::string& text)
		{
			if (call(protected_call, state, arguments, results) != 0)
			{
				text = error_text(state, top);
				return false;
			}

			const auto* value = call(tolstring, state, -1, nullptr);
			text = value ? value : "";
			return true;
		}

		void run(const std::string& code)
		{
			std::string result;
			const auto success = execute(code, &result);
			printf("[lua] %s%s\n", success ? "" : "error: ", result.data());
		}
	}

	bool is_available()
	{
		return lui_vm && *lui_vm && call_trampoline && enter_lui_lock && leave_lui_lock;
	}

	bool execute(const std::string& code, std::string* result)
	{
		if (!is_available())
		{
			return false;
		}

		enter_lui_lock();
		const auto _ = gsl::finally([] { leave_lui_lock(); });

		auto* const state = *lui_vm;
		const auto top = call(gettop, state);
		std::string text;

		call(getfield, state, globals_index, "load");
		call(pushstring, state, code.data());

		auto success = call_function(state, top, 1, 2, text) && text.empty();
		if (success)
		{
			call(settop, state, top + 1);
			success = call_function(state, top, 0, 1, text);
		}

		call(settop, state, top);

		if (result)
		{
			*result = text;
		}

		return success;
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			if (identification::game::get_target_game().client_name != "t10-mod"s)
			{
				return;
			}

			batch.add("lua::call_trampoline", &call_trampoline, "44 8D 40 FF 41 81 F8 FF 27", SETUP_MOD(add(7)));

			batch.add("lua::pushstring", reinterpret_cast<void**>(&pushstring),
				"48 8B D3 E8 ? ? ? ? 0F B6 94 24 A0 00 00 00 48 8B 0D", SETUP_MOD(add(4).rip()));

			static constexpr auto queue_input = "48 8B 0D ? ? ? ? BA 0C 00 00 00 41 B8 01 00 00 00 E8";
			batch.add("lua::lui_vm", reinterpret_cast<void**>(&lui_vm), queue_input, SETUP_MOD(add(3).rip()));
			batch.add("lua::protected_call", reinterpret_cast<void**>(&protected_call), queue_input, SETUP_MOD(add(19).rip()));

			batch.add("lua::getfield", reinterpret_cast<void**>(&getfield),
				"4C 8D 05 ? ? ? ? BA EE D8 FF FF 48 8B D9 E8 ? ? ? ? 4C 8D 05 ? ? ? ? BA FF FF FF FF 48 8B CB E8 ? ? ? ? 4C 8B C7",
				SETUP_MOD(add(16).rip()));

			batch.add("lua::enter_lui_lock", reinterpret_cast<void**>(&enter_lui_lock),
				"48 83 EC 28 B9 3B 00 00 00 E8 ? ? ? ? 84 C0 75 ? B9 3B 00 00 00 E8");
			batch.add("lua::leave_lui_lock", reinterpret_cast<void**>(&leave_lui_lock),
				"8B 05 ? ? ? ? 85 C0 7E ? 83 E8 01 89 05 ? ? ? ? 75 ? C6 05 ? ? ? ? 00 C6 05 ? ? ? ? 00 B9 3B 00 00 00 E9");

			static constexpr auto print_error =
				"45 33 C0 BA FF FF FF FF 48 8B CB E8 ? ? ? ? BA FE FF FF FF 48 8B CB 48 8B F8 E8 ? ? ? ? EB ? 48 8B CB E8 ? ? ? ? 48 8B F8 4C 8B C3 48 8B D7 48 8B CE";
			batch.add("lua::tolstring", reinterpret_cast<void**>(&tolstring), print_error, SETUP_MOD(add(12).rip()));
			batch.add("lua::settop", reinterpret_cast<void**>(&settop), print_error, SETUP_MOD(add(28).rip()));
			batch.add("lua::gettop", reinterpret_cast<void**>(&gettop), print_error, SETUP_MOD(sub(25).rip()));
			batch.add("lua::traceback", reinterpret_cast<void**>(&traceback), print_error, SETUP_MOD(add(38).rip()));
		}

		void post_unpack() override
		{
			if (!lui_vm)
			{
				return;
			}

			command::add("lua", []
			{
				std::string code;
				for (auto i = 1; i < game::Cmd_Argc(); ++i)
				{
					code += game::Cmd_Argv(i) + " "s;
				}

				run(code);
			});

			command::add("luafile", []
			{
				std::string code;
				if (game::Cmd_Argc() < 2 || !utils::io::read_file(game::Cmd_Argv(1), &code))
				{
					printf("usage: luafile <file>\n");
					return;
				}

				run(code);
			});
		}
	};
}

REGISTER_COMPONENT(lua::component)
