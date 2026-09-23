#include <std_include.hpp>

#include "game/game.hpp"
#include <identification/game.hpp>
#include "loader/component_loader.hpp"

class pointers final : public component_interface
{
public:
	void find_signatures(memory::signature_store& batch) override
	{
		// Example: direct function address
		//batch.add(SETUP_POINTER(game::Cbuf_AddText_sig),
		//	"48 89 5C 24 ? 48 89 74 24 ? 57 48 83 EC ? 48 8B F2 41 8B F8");

		// Example: E8 <rel32> call — grab operand via add(1).rip()
		//batch.add(SETUP_POINTER(game::Com_Error_sig),
		//	"E8 ? ? ? ? 84 C0 74 ? 48 8B CB",
		//	GRAB_CALL);

		static const auto& game_ = identification::game::get_target_game().client_name;

		// IW9: [sig] MISS: game::Com_Error (E8 ? ? ? ? 41 8D 46 ? 44 3B F8)
		// 48 8D 15 ? ? ? ? 8D 4F 01 E8 ? ? ? ? 48 8B ? E8 ? ? ? 00
		batch.add(SETUP_POINTER(game::Com_Error), 
			"48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 53 48 83 EC 30 4C 8B CA 48 8D 44 24 50 BA");

		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader_IW9), "45 8B C8 45 33 C0 E9 ? 00 00 00"); // uses std::uint64_t duplicate for a2 name
		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader_impl), "45 8B C8 45 33 C0 E9 ? 00 00 00", SETUP_MOD(add(7).rip()));
		
		batch.add(SETUP_POINTER(game::DB_FindXAssetHeader), "E8 ? ? ? ? 45 33 ? 48 8B ? 41 8D 48 ? E8 ? ? ? ? 48 85 C0 74 1A 48 8D 54 24 20 48",
			SETUP_MOD(add(16).rip())); // this resolves for IW9 for the real one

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
	
		// same func
		batch.add(SETUP_POINTER(game::Core_strcpy),
			"24 40 49 81 C0 ? ? 00 00 BA 40 00 00 00 E8", SETUP_MOD(add(15).rip()));
		batch.add(SETUP_POINTER(game::I_CleanStr),
			"24 40 49 81 C0 ? ? 00 00 BA 40 00 00 00 E8", SETUP_MOD(add(25).rip()));

		//batch.add(SETUP_POINTER(game::FindVariable_IW9), "E8 ? ? ? 00 8B ? 85 C0 75 15 41 B8 75 04 00 00 48", GRAB_CALL);
		//batch.add(SETUP_POINTER(game::SL_ConvertToString), "E8 ? ? ? ? 45 33 F6 4C 8B E0", GRAB_CALL);

		batch.add(SETUP_POINTER(game::Sys_Milliseconds), "E8 ? ? ? 00 89 87 ? ? 00 00 FF 87", GRAB_CALL);

		// ScrLinker_Link
		batch.add(SETUP_POINTER(game::ScrLinker_Link), "48 83 EC 28 E8 ? ? ? ? 33 C9 85 C0 0F 99 C1 8B C1 48 83 C4 28 C3",
			SETUP_MOD(add(5).rip()));

		batch.add(SETUP_POINTER(game::GameStateInfo_Get), "48 83 EC 28 E8 ? ? ? ? 33 D2 41 B8 ? ? 00 00 48 ? ? ? E8",
			SETUP_MOD(add(5).rip()));

		batch.add(SETUP_POINTER(game::Scr_LinkedForcedIncludes), "74 ? B2 01 48 8B CB E8 ? ? ? ? C6",
			SETUP_MOD(add(8).rip()));

		batch.add(SETUP_POINTER(game::SV_AgentSetupAgentCount), "48 8B 0D ? ? ? ? 48 89 ? ? ? 8B ? ? 48 8B C8 E8 ? ? ? ? 49",
			SETUP_MOD(add(19).rip()));
	}
};

REGISTER_COMPONENT(pointers)
