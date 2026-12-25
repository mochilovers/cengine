#include <std_include.hpp>

#include "game/game.hpp"
#include <identification/game.hpp>
#include "loader/component_loader.hpp"

class pointers final : public component_interface
{
public:
	void find_signatures(memory::signature_store& batch) override
	{
		static const auto& game_ = identification::game::get_target_game().client_name;

		if (game_ == "t10-mod"s)
		{
			find_t10_signatures(batch);
			return;
		}

		if (game_ == "sat-mod"s)
		{
			find_sat_signatures(batch);
			return;
		}

		batch.add(SETUP_POINTER(game::Com_Error),
			"48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 53 48 83 EC 30 4C 8B CA 48 8D 44 24 50 BA");

		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader_IW9), "45 8B C8 45 33 C0 E9 ? 00 00 00");
		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader_impl), "45 8B C8 45 33 C0 E9 ? 00 00 00", SETUP_MOD(add(7).rip()));

		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader), "E8 ? ? ? ? 45 33 ? 48 8B ? 41 8D 48 ? E8 ? ? ? ? 48 85 C0 74 1A 48 8D 54 24 20 48",
			SETUP_MOD(add(16).rip()));

		batch.add(SETUP_POINTER(game::DB_IsXAssetDefault), "B9 ? 00 00 00 48 8B 12 E8 ? ? ? ? 84 C0 75 ? 48 89 5C 24 ? 33 DB",
			SETUP_MOD(add(9).rip()));
		batch.add(SETUP_POINTER(game::DB_XAssetExists),
			"B9 ? 00 00 00 E8 ? ? ? 00 ? C0 0F 84 ? ? 00 00 45 33 C0 ? 89 ? ? ? 01 00 00 48",
			SETUP_MOD(add(6).rip()));

		batch.add(SETUP_POINTER(game::NetConstStrings_GetIndexPlusOneFromName), "B9 ? 00 00 00 E8 ? ? ? ? 33 C9 84 C0 0F 45 4C 24 ? 89 0B", SETUP_MOD(add(6).rip()));
		batch.add(SETUP_POINTER(game::NetConstStrings_GetNameFromIndexPlusOne), "B9 0C 00 00 00 E8 ? ? ? ?? 84 C0 74 ? 48 ? ? ? ? B2", SETUP_MOD(add(6).rip()));

		batch.add(SETUP_POINTER(game::Com_FrontEnd_IsInFrontEnd), "E8 ? ? ? ? 84 C0 44 8B FF 41 0F ? ? 41 83 ? 03", GRAB_CALL);
		batch.add(SETUP_POINTER(game::Com_FrontEnd_IsEnteringOrIsInFrontend), "E8 ? ? ? ? 84 C0 74 ? 81 3D ? ? ? ? 00 58 02 00", GRAB_CALL);

		batch.add(SETUP_POINTER(game::ScriptContext_Server), "48 83 EC ? E8 ? ? ? ? 48 8B F0 48 8D ? ? ? ? ? 33 ? ? 8B", SETUP_MOD(add(5).rip()));

		batch.add(SETUP_POINTER(game::Scr_ExecThread), "48 83 EC ? 33 C0 45 8B C8");
		batch.add(SETUP_POINTER(game::Scr_FreeThread), "E8 ? ? ? ? 48 8B 4F ? 48 63 81", GRAB_CALL);

		batch.add(SETUP_POINTER(game::Dvar_FindVarByName_IW9), "40 53 48 83 EC 20 48 8B D9 F0 FF 05 ? ? ? ? 8B 05 ? ? ? ? 85 C0 74 ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 8B CB 48 B8 ? ? ? ? ? ? ? ? 48 F7 E3");

		batch.add(SETUP_POINTER(game::Dvar_RegisterBool_IW9), "E8 ? ? ? ? C5 FA 10 0D ? ? ? ? C5 FA 10 1D ? ? ? ? C5 F8 28 D1", GRAB_CALL);

		batch.add(SETUP_POINTER(game::Dvar_RegisterVariant_IW9), "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 48 89 7C 24 ? 41 54 41 56 41 57 48 83 EC ? 8B 05 ? ? ? ? ? 8B ? B9 ? ? 00 00");
		batch.add(SETUP_POINTER(game::Dvar_SetBool_Internal_IW9), "B2 01 48 83 C4 28 E9 ? ? ? 00 48 83 C4 28 C3", SETUP_MOD(add(7).rip()));

		batch.add(SETUP_POINTER(game::Core_strcpy),
			"24 40 49 81 C0 ? ? 00 00 BA 40 00 00 00 E8", SETUP_MOD(add(15).rip()));
		batch.add(SETUP_POINTER(game::I_CleanStr),
			"24 40 49 81 C0 ? ? 00 00 BA 40 00 00 00 E8", SETUP_MOD(add(25).rip()));

		batch.add(SETUP_POINTER(game::Sys_Milliseconds), "E8 ? ? ? 00 89 87 ? ? 00 00 FF 87", GRAB_CALL);

		batch.add(SETUP_POINTER(game::ScrLinker_Link), "48 83 EC 28 E8 ? ? ? ? 33 C9 85 C0 0F 99 C1 8B C1 48 83 C4 28 C3",
			SETUP_MOD(add(5).rip()));

		batch.add(SETUP_POINTER(game::GameStateInfo_Get), "48 83 EC 28 E8 ? ? ? ? 33 D2 41 B8 ? ? 00 00 48 ? ? ? E8",
			SETUP_MOD(add(5).rip()));

		batch.add(SETUP_POINTER(game::Scr_LinkedForcedIncludes), "74 ? B2 01 48 8B CB E8 ? ? ? ? C6",
			SETUP_MOD(add(8).rip()));

		batch.add(SETUP_POINTER(game::SV_AgentSetupAgentCount), "48 8B 0D ? ? ? ? 48 89 ? ? ? 8B ? ? 48 8B C8 E8 ? ? ? ? 49",
			SETUP_MOD(add(19).rip()));
	}

private:
	// T10 dropped ScriptContext_Server for a global, so it stays unresolved
	static void find_t10_signatures(memory::signature_store& batch)
	{
		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader_IW9), "45 8B C8 45 33 C0 E9 ? 00 00 00");
		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader_impl), "45 8B C8 45 33 C0 E9 ? 00 00 00", SETUP_MOD(add(7).rip()));

		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader),
			"48 89 5C 24 10 57 48 81 EC ? ? ? ? 48 8B 05 ? ? ? ? 48 33 C4 48 89 84 24 ? ? ? ? 8B F9 "
			"4C 8D 4C 24 ? 0F B6 0A 45 33 D2 41 8B D8");

		batch.add(SETUP_POINTER(game::DB_IsXAssetDefault), "B9 ? 00 00 00 48 8B 12 E8 ? ? ? ? 84 C0 75 ? 48 89 5C 24 ? 33 DB",
			SETUP_MOD(add(9).rip()));
		batch.add(SETUP_POINTER(game::DB_XAssetExists),
			"48 89 5C 24 08 57 48 83 EC 20 48 8B C2 8B F9 48 8B C8 B2 01 E8");

		batch.add(SETUP_POINTER(game::NetConstStrings_GetNameFromIndexPlusOne),
			"4C 8D 44 24 20 B9 07 00 00 00 E8 ? ? ? ? 4C 8B 44 24 20 84 C0 75", SETUP_MOD(add(11).rip()));
		batch.add(SETUP_POINTER(game::NetConstStrings_GetIndexPlusOneFromHash),
			"4C 8D 44 24 ? B9 07 00 00 00 E8 ? ? ? ? 33 C9 84 C0 0F 45 4C 24", SETUP_MOD(add(11).rip()));

		batch.add(SETUP_POINTER(game::Com_FrontEnd_IsInFrontEnd), "E8 ? ? ? ? 84 C0 75 ? B9 F6 00 00 00 E8", GRAB_CALL);
		batch.add(SETUP_POINTER(game::Com_FrontEnd_IsEnteringOrIsInFrontend), "E8 ? ? ? ? 84 C0 74 ? 81 3D ? ? ? ? 00 58 02 00", GRAB_CALL);

		batch.add(SETUP_POINTER(game::Scr_ExecThread), "48 83 EC ? 33 C0 45 8B C8");
		batch.add(SETUP_POINTER(game::Scr_FreeThread), "E8 ? ? ? ? 8B D0 48 8B CF E8 ? ? ? ? 48 8B 7C 24",
			SETUP_MOD(add(11).rip()));

		batch.add(SETUP_POINTER(game::Dvar_FindVarByName_IW9),
			"48 89 5C 24 08 57 48 83 EC 20 48 8B D9 B8 01 00 00 00 66 F0 0F C1 05 ? ? ? ? 66 0F BA E0 0E 73 ? "
			"48 8D 0D ? ? ? ? E8 ? ? ? ? 8B CB 48 B8 ? ? ? ? ? ? ? ? 48 F7 E3");

		// other loaders detour these prologues before we scan, so they resolve through call sites
		batch.add(SETUP_POINTER(game::Dvar_RegisterBool_IW9),
			"48 B9 2A B3 5A F4 D4 5F 99 CF 4C 8B CF 45 33 C0 B2 01 E8", SETUP_MOD(add(19).rip()));
		batch.add(SETUP_POINTER(game::Dvar_RegisterVariant_IW9),
			"4C 8D 4C 24 30 C5 F9 7F 44 24 40 C5 F8 10 44 24 30 C5 F9 7F 44 24 30 48 89 44 24 20 E8", SETUP_MOD(add(29).rip()));
		batch.add(SETUP_POINTER(game::Dvar_SetBool_Internal_IW9), "B2 01 48 83 C4 28 E9 ? ? ? 00 48 83 C4 28 C3", SETUP_MOD(add(7).rip()));
		batch.add(SETUP_POINTER(game::Dvar_SetStringFromSource_IW9),
			"48 8B 0D ? ? ? ? 48 8D 15 ? ? ? ? 45 33 C0 E8 ? ? ? ? 48 8B 0D ? ? ? ? 48 83 C4 28 E9", SETUP_MOD(add(18).rip()));

		batch.add(SETUP_POINTER(game::Core_strcpy),
			"49 81 C0 ? ? ? ? 48 8D 4C 24 ? BA 40 00 00 00 E8 ? ? ? ? 48 8D 4C 24 ? E8", SETUP_MOD(add(18).rip()));
		batch.add(SETUP_POINTER(game::I_CleanStr),
			"49 81 C0 ? ? ? ? 48 8D 4C 24 ? BA 40 00 00 00 E8 ? ? ? ? 48 8D 4C 24 ? E8", SETUP_MOD(add(28).rip()));

		batch.add(SETUP_POINTER(game::Sys_Milliseconds), "E8 ? ? ? ? 89 87 ? ? 00 00 48 8B 87", GRAB_CALL);

		batch.add(SETUP_POINTER(game::ScrLinker_Link),
			"44 0F B6 C5 48 8B CE E8 ? ? ? ? FF C3 3B 5C 24 20", SETUP_MOD(add(8).rip()));

		batch.add(SETUP_POINTER(game::GameStateInfo_Get), "E8 ? ? ? ? 4C 8B 38 4D 85 FF 74 ? 4D 8B 7F 28", GRAB_CALL);

		batch.add(SETUP_POINTER(game::Scr_LinkedForcedIncludes),
			"48 89 6C 24 20 56 B8 ? ? ? ? E8 ? ? ? ? 48 2B E0 48 8B 05 ? ? ? ? 48 33 C4 48 89 84 24 ? ? ? ? "
			"0F B6 EA 48 8B F1 E8");

		batch.add(SETUP_POINTER(game::SV_AgentSetupAgentCount),
			"40 53 48 81 EC ? ? ? ? 48 8B 05 ? ? ? ? 48 33 C4 48 89 84 24 ? ? ? ? 80 3D ? ? ? ? 00 48 8B D9 74 ? "
			"48 8B 0D ? ? ? ? E8 ? ? ? ? 8B C8 85 C0 0F 89");
	}

	static void find_sat_signatures(memory::signature_store& batch)
	{
		static constexpr auto find_asset_header =
			"89 44 24 20 45 33 C9 4C 8B C2 8B D1 48 8D 4C 24 30 E8 ? ? ? ? C5 F8 10 00 C5 F8 11 44 24 30 "
			"48 8B 44 24 30 48 83 C4 48 C3";
		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader_IW9), find_asset_header, SETUP_MOD(sub(5)));

		batch.add(SETUP_POINTER(game::NetConstStrings_GetNameFromIndexPlusOne),
			"4C 8D 44 24 20 B9 07 00 00 00 E8 ? ? ? ? 4C 8B 44 24 20 84 C0 75", SETUP_MOD(add(11).rip()));
		batch.add(SETUP_POINTER(game::NetConstStrings_GetIndexPlusOneFromHash),
			"4C 8D 44 24 ? B9 07 00 00 00 E8 ? ? ? ? 33 C9 84 C0 0F 45 4C 24", SETUP_MOD(add(11).rip()));

		batch.add(SETUP_POINTER(game::Com_FrontEnd_IsInFrontEnd),
			"0F B6 EA 48 8B F1 E8 ? ? ? ? 84 C0 0F 85", SETUP_MOD(add(7).rip()));
		batch.add(SETUP_POINTER(game::Com_FrontEnd_IsEnteringOrIsInFrontend),
			"57 48 83 EC 20 48 8B F9 33 DB E8 ? ? ? ? 84 C0 75 09 E8", SETUP_MOD(add(11).rip()));

		batch.add(SETUP_POINTER(game::Dvar_FindVarByName_IW9),
			"48 8B D9 B8 01 00 00 00 66 F0 0F C1 05 ? ? ? ? 66 0F BA E0 0E 73 ? 48 8D 0D ? ? ? ? E8 ? ? ? ? "
			"8B 05 ? ? ? ? 48 8D 34 C5 00 00 00 00 41 BE ? ? 00 00 65 48 8B 04 25 58 00 00 00 48 8B 0C 30 "
			"48 B8 ? ? ? ? ? ? ? ? 48 F7 E3", SETUP_MOD(sub(0x15)));
		batch.add(SETUP_POINTER(game::Dvar_RegisterVariant_IW9),
			"4C 8D 4C 24 30 C5 F9 7F 44 24 40 C5 F8 10 44 24 30 C5 F9 7F 44 24 30 48 89 44 24 20 E8", SETUP_MOD(add(29).rip()));
		batch.add(SETUP_POINTER(game::Dvar_SetBool_Internal_IW9), "B2 01 48 83 C4 28 E9 ? ? ? 00 48 83 C4 28 C3", SETUP_MOD(add(7).rip()));
		batch.add(SETUP_POINTER(game::Dvar_SetStringFromSource_IW9),
			"48 8B 0D ? ? ? ? 48 8D 15 ? ? ? ? 45 33 C0 E8 ? ? ? ? 48 8B 0D ? ? ? ? 48 83 C4 28 E9", SETUP_MOD(add(18).rip()));

		batch.add(SETUP_POINTER(game::Core_strcpy),
			"49 81 C0 ? ? ? ? 48 8D 4C 24 ? BA 40 00 00 00 E8 ? ? ? ? 48 8D 4C 24 ? E8", SETUP_MOD(add(18).rip()));
		batch.add(SETUP_POINTER(game::I_CleanStr),
			"49 81 C0 ? ? ? ? 48 8D 4C 24 ? BA 40 00 00 00 E8 ? ? ? ? 48 8D 4C 24 ? E8", SETUP_MOD(add(28).rip()));

		batch.add(SETUP_POINTER(game::Sys_Milliseconds),
			"48 03 C1 48 83 C4 28 C3 ? ? ? ? ? ? ? ? ? ? 48 83 EC 28 E8 ? ? ? ? E8 ? ? ? ? 48 8B C8 48 2B 0D "
			"? ? ? ? C5 F8 57 C0 78 07", SETUP_MOD(add(18)));

		batch.add(SETUP_POINTER(game::SL_ConvertToString),
			"3C 0A 75 08 48 8B 02 48 89 03 EB ? 3C 02 75 ? 8B 0A E8 ? ? ? ? 48 8B D0 41 B0 01 48 8B CB E8",
			SETUP_MOD(add(19).rip()));

		batch.add(SETUP_POINTER(game::ScrLinker_Link),
			"44 0F B6 C5 48 8B CE E8 ? ? ? ? FF C3 3B 5C 24 20", SETUP_MOD(add(8).rip()));
		batch.add(SETUP_POINTER(game::Scr_LinkedForcedIncludes),
			"48 89 6C 24 20 56 B8 ? ? ? ? E8 ? ? ? ? 48 2B E0 48 8B 05 ? ? ? ? 48 33 C4 48 89 84 24 ? ? ? ? "
			"0F B6 EA 48 8B F1 E8");
		batch.add(SETUP_POINTER(game::scr_server_context),
			"48 8B 1D ? ? ? ? E8 ? ? ? ? 48 8D 4C 24 20 E8 ? ? ? ? E8 ? ? ? ? E8 ? ? ? ? 48 8B CB E8",
			SETUP_MOD(add(3).rip()));
	}
};

REGISTER_COMPONENT(pointers)
