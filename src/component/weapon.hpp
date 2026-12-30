#pragma once

#include "game/game.hpp"

namespace weapon
{
	void* get_weapon_map(game::pmove_t* pm);
	game::PlayerActiveWeaponState* get_weap_state_ptr(game::playerState_s* ps, int index);
	void set_forced_weapon_anim(int anim, bool both_hands);
}
