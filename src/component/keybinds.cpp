#include <std_include.hpp>
/*
#include "loader/component_loader.hpp"
#include "command.hpp"

#include "game/game.hpp"

#include <utils/io.hpp>
#include <utils/string.hpp>

namespace keybinds
{
	namespace
	{
		constexpr std::uint16_t invalid_bind = 0x1FF;
		constexpr std::size_t bind_enum_count = 0xC9;

		struct bind_entry
		{
			const char* name;
			std::uint64_t pad0;
			const char* command;
			std::uint8_t default_keys[0x40];
			std::uint8_t pad1[4];
			std::uint16_t field_5c;
			std::uint16_t field_5e;
			std::uint8_t ctx_flags[0x10];
			std::uint8_t field_70[2];
			std::uint16_t field_72;
			std::uint8_t pad2[4];
			std::uint8_t field_78;
			std::uint8_t pad3[7];
		};
		static_assert(sizeof(bind_entry) == 0x80);

		struct ctx_entry
		{
			const char* name;
			std::uint8_t pad[0x40];
		};
		static_assert(sizeof(ctx_entry) == 0x48);

		struct keybinds_def
		{
			std::uint64_t pad0;
			std::uint32_t ctx_count;
			std::uint32_t pad1;
			ctx_entry* ctxs;
			std::uint32_t bind_count;
			std::uint32_t pad2;
			bind_entry* binds;
			std::uint8_t pad3[0x58];
			std::uint16_t enum_to_bind[bind_enum_count];
		};
		static_assert(offsetof(keybinds_def, binds) == 0x20);
		static_assert(offsetof(keybinds_def, enum_to_bind) == 0x80);

		keybinds_def** keybinds_def_ptr = nullptr;

		std::string safe_string(const char* str)
		{
			if (!str || IsBadReadPtr(str, 1))
			{
				return "<null>";
			}

			return str;
		}

		void dump()
		{
			if (!keybinds_def_ptr || !*keybinds_def_ptr)
			{
				printf("[keybinds] KeyBindsDef not loaded\n");
				return;
			}

			const auto* def = *keybinds_def_ptr;
			std::string out;

			out += utils::string::va("ctxs: %u\n", def->ctx_count);
			for (std::uint32_t i = 0; i < def->ctx_count; ++i)
			{
				out += utils::string::va("  ctx %2u %s\n", i, safe_string(def->ctxs[i].name).c_str());
			}

			out += utils::string::va("binds: %u\n", def->bind_count);
			for (std::uint32_t i = 0; i < def->bind_count; ++i)
			{
				const auto& bind = def->binds[i];
				out += utils::string::va("  bind %3u %-32s cmd=%s 5c=%04X 5e=%04X 72=%04X 78=%02X ctx=",
					i, safe_string(bind.name).c_str(), safe_string(bind.command).c_str(),
					bind.field_5c, bind.field_5e, bind.field_72, bind.field_78);

				for (std::uint32_t c = 0; c < def->ctx_count && c < std::size(bind.ctx_flags); ++c)
				{
					out += utils::string::va("%02X", bind.ctx_flags[c]);
				}

				out += '\n';
			}

			out += "enum -> bind:\n";
			for (std::size_t e = 0; e < bind_enum_count; ++e)
			{
				const auto index = def->enum_to_bind[e];
				if (index == invalid_bind || index >= def->bind_count)
				{
					continue;
				}

				out += utils::string::va("  enum %3zu -> bind %3u %s\n", e, index, safe_string(def->binds[index].name).c_str());
			}

			utils::io::write_file("neura/keybinds_dump.txt", out);
			printf("%s", out.c_str());
			printf("[keybinds] wrote neura/keybinds_dump.txt\n");
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			// KeyBindsDef_FindCtxByName prologue: mov rdx, cs:g_keyBindsDef
			batch.add("keybinds::g_keyBindsDef", reinterpret_cast<void**>(&keybinds_def_ptr),
				"48 89 6C 24 18 57 48 8B 15 ? ? ? ? 48 8B E9 48 85 D2 74 05 8B 7A 08",
				SETUP_MOD(add(9).rip()));
		}

		void post_unpack() override
		{
			command::add("bind_dump", dump);
		}
	};
}

//REGISTER_COMPONENT(keybinds::component)
*/