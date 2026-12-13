#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "game/game.hpp"
#include <identification/game.hpp>

#include "gsc_builtins.hpp"

#include <utils/hook.hpp>

#include <array>
#include <unordered_map>

namespace weapon_anim
{
	namespace
	{
		// WeaponAnimPackage::anims is a flat XAnimParts*[0x804]
		constexpr std::size_t anim_slot_count = 0x804;
		constexpr std::size_t anim_package_anims_offset = 8;
		constexpr std::size_t anim_override_stride = 48;
		constexpr std::size_t anim_override_package_offset = 0x10;
		constexpr std::size_t anim_override_alt_package_offset = 0x18;
		constexpr auto rebuild_window = std::chrono::milliseconds(300);

		void** bg_weaponDefs = nullptr;
		std::uint32_t weaponDef_animPackage_offset = 0xB8;
		std::uint32_t weaponDef_numAnimOverrides_offset = 0x2EB0;
		std::uint32_t weaponDef_animOverrides_offset = 0x2EB8;

		void* bg_memcmp_right_site = nullptr;
		void* bg_memcmp_left_site = nullptr;
		void* cg_memcmp_site = nullptr;
		int (*weapon_memcmp)(const void* a, const void* b, std::size_t size) = nullptr;
		std::uint64_t (*DB_GetXAssetNameHash)(int type, const void* asset) = nullptr;
		void* BG_MapWeaponAnimStateToAnimIndex = nullptr;
		utils::hook::detour map_anim_state_hook;

		// WeaponAnimNumber (ps->weapAnim) -> weapAnimFiles_t slot per weapon and state dependent
		constexpr std::size_t anim_state_count = 0x100;
		std::mutex anim_states_mutex;
		const void* anim_states_def = nullptr;
		std::array<std::int32_t, anim_state_count> anim_state_slots{};

		std::atomic<std::uint16_t> current_weapon_index = 0;
		std::atomic<std::uint16_t> previous_weapon_index = 0;
		std::atomic<std::int64_t> rebuild_until_ms = 0;

		std::mutex originals_mutex;
		std::unordered_map<void**, std::vector<void*>> originals;

		std::int64_t now_ms()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		bool rebuild_forced()
		{
			return now_ms() < rebuild_until_ms.load();
		}

		void request_rebuild()
		{
			rebuild_until_ms = now_ms() + rebuild_window.count();
		}

		int bg_memcmp_stub(const void* fresh, const void* cached, const std::size_t size)
		{
			return rebuild_forced() ? 1 : weapon_memcmp(fresh, cached, size);
		}

		int cg_memcmp_stub(const void* fresh, const void* cached, const std::size_t size)
		{
			const auto index = *static_cast<const std::uint16_t*>(fresh);
			if (index && index != current_weapon_index.load())
			{
				previous_weapon_index = current_weapon_index.exchange(index);
			}

			return rebuild_forced() ? 1 : weapon_memcmp(fresh, cached, size);
		}

		std::uint8_t* weapon_def(const std::uint16_t index)
		{
			if (!bg_weaponDefs || !index)
			{
				return nullptr;
			}

			return static_cast<std::uint8_t*>(bg_weaponDefs[index]);
		}

		std::uint8_t* current_weapon_def()
		{
			return weapon_def(current_weapon_index.load());
		}

		int map_anim_state_stub(void* weapon_map, void* ps, const int state, const bool previous_melee,
			const std::uint16_t* weapon, const bool alternate, const int hand, void* handler)
		{
			const auto result = map_anim_state_hook.invoke<int>(weapon_map, ps, state, previous_melee, weapon,
				alternate, hand, handler);

			const auto index = weapon ? *weapon : std::uint16_t{0};
			if (!index || index != current_weapon_index.load())
			{
				return result;
			}

			std::lock_guard lock(anim_states_mutex);
			const auto* def = weapon_def(index);
			if (def == anim_states_def)
			{
				return result;
			}

			for (std::size_t i = 0; i < anim_state_count; i++)
			{
				const auto slot = map_anim_state_hook.invoke<int>(weapon_map, ps, static_cast<int>(i), false, weapon,
					alternate, hand, handler);
				anim_state_slots[i] = slot >= 0 && static_cast<std::size_t>(slot) < anim_slot_count ? slot : -1;
			}

			anim_states_def = def;
			return result;
		}

		int anim_state_slot(const int state)
		{
			if (state < 0 || static_cast<std::size_t>(state) >= anim_state_count)
			{
				return -1;
			}

			std::lock_guard lock(anim_states_mutex);
			if (!anim_states_def || anim_states_def != current_weapon_def())
			{
				return -1;
			}

			return anim_state_slots[state];
		}

		void** package_anims(void* package)
		{
			if (!package)
			{
				return nullptr;
			}

			return *reinterpret_cast<void***>(static_cast<std::uint8_t*>(package) + anim_package_anims_offset);
		}

		std::vector<void**> current_anim_arrays()
		{
			std::vector<void**> arrays;

			auto* const def = current_weapon_def();
			if (!def)
			{
				return arrays;
			}

			auto push = [&](void* package)
			{
				auto* const anims = package_anims(package);
				if (anims)
				{
					arrays.push_back(anims);
				}
			};

			push(*reinterpret_cast<void**>(def + weaponDef_animPackage_offset));

			const auto override_count = *reinterpret_cast<std::uint32_t*>(def + weaponDef_numAnimOverrides_offset);
			auto* const overrides = *reinterpret_cast<std::uint8_t**>(def + weaponDef_animOverrides_offset);
			for (std::uint32_t i = 0; overrides && i < override_count; i++)
			{
				auto* const entry = overrides + i * anim_override_stride;
				push(*reinterpret_cast<void**>(entry + anim_override_package_offset));
				push(*reinterpret_cast<void**>(entry + anim_override_alt_package_offset));
			}

			return arrays;
		}

		void snapshot(void** anims)
		{
			if (!originals.contains(anims))
			{
				originals.emplace(anims, std::vector<void*>(anims, anims + anim_slot_count));
			}
		}

		bool set_slot(const std::size_t slot, void* parts)
		{
			if (slot >= anim_slot_count)
			{
				return false;
			}

			const auto arrays = current_anim_arrays();
			if (arrays.empty())
			{
				return false;
			}

			std::lock_guard lock(originals_mutex);
			for (auto* anims : arrays)
			{
				snapshot(anims);
				anims[slot] = parts;
			}

			request_rebuild();
			return true;
		}

		void* find_xanim(const std::string& name)
		{
			if (!game::DB_FindXAssetHeader_IW9)
			{
				return nullptr;
			}

			const auto is_hex = name.size() <= 16 && !name.empty() &&
				std::all_of(name.begin(), name.end(), [](const char c) { return std::isxdigit(static_cast<unsigned char>(c)); });
			const auto hash = is_hex ? std::strtoull(name.c_str(), nullptr, 16) : game::iw9::hash_asset(name);

			const auto header = game::DB_FindXAssetHeader_IW9(game::ASSET_TYPE_XANIM, hash, 0);
			return header.scriptfile;
		}

		void nengine_weapon_anim_set(game::scrContext_t* context)
		{
			const auto slot = gsc_builtins::get_param_int(context, 0);
			const auto name = gsc_builtins::get_param_string(context, 1);
			if (!slot || !name)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			auto* const parts = find_xanim(*name);
			if (!parts)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			gsc_builtins::push_int(context, set_slot(static_cast<std::size_t>(*slot), parts) ? 1 : 0);
		}

		void nengine_weapon_anim_remap(game::scrContext_t* context)
		{
			const auto dst = gsc_builtins::get_param_int(context, 0);
			const auto src = gsc_builtins::get_param_int(context, 1);
			if (!dst || !src || *src < 0 || static_cast<std::size_t>(*src) >= anim_slot_count)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			const auto arrays = current_anim_arrays();
			if (arrays.empty())
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			void* parts = nullptr;
			{
				std::lock_guard lock(originals_mutex);
				const auto it = originals.find(arrays[0]);
				parts = it != originals.end() ? it->second[*src] : arrays[0][*src];
			}

			if (!parts)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			gsc_builtins::push_int(context, set_slot(static_cast<std::size_t>(*dst), parts) ? 1 : 0);
		}

		// slot ids are global weapAnim indices so the same slot means the same anim on every weapon
		void nengine_weapon_anim_copy(game::scrContext_t* context)
		{
			const auto dst = gsc_builtins::get_param_int(context, 0);
			const auto src = gsc_builtins::get_param_int(context, 1);
			auto* const donor = weapon_def(previous_weapon_index.load());
			if (!dst || !src || *src < 0 || static_cast<std::size_t>(*src) >= anim_slot_count || !donor)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			auto* const donor_anims = package_anims(*reinterpret_cast<void**>(donor + weaponDef_animPackage_offset));
			if (!donor_anims)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			void* parts = nullptr;
			{
				std::lock_guard lock(originals_mutex);
				const auto it = originals.find(donor_anims);
				parts = it != originals.end() ? it->second[*src] : donor_anims[*src];
			}

			if (!parts)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			gsc_builtins::push_int(context, set_slot(static_cast<std::size_t>(*dst), parts) ? 1 : 0);
		}

		void nengine_weapon_anim_slot(game::scrContext_t* context)
		{
			const auto state = gsc_builtins::get_param_int(context, 0);
			gsc_builtins::push_int(context, state ? anim_state_slot(*state) : -1);
		}

		void nengine_weapon_anim_has(game::scrContext_t* context)
		{
			const auto slot = gsc_builtins::get_param_int(context, 0);
			const auto arrays = current_anim_arrays();
			if (!slot || *slot < 0 || static_cast<std::size_t>(*slot) >= anim_slot_count || arrays.empty())
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			gsc_builtins::push_int(context, arrays[0][*slot] ? 1 : 0);
		}

		void push_hash(game::scrContext_t* context, const std::uint64_t hash)
		{
			char text[24];
			_snprintf_s(text, _TRUNCATE, "%llx", hash);
			gsc_builtins::push_string(context, text);
		}

		void nengine_weapon_anim_hash(game::scrContext_t* context)
		{
			const auto slot = gsc_builtins::get_param_int(context, 0);
			const auto arrays = current_anim_arrays();
			if (!slot || *slot < 0 || static_cast<std::size_t>(*slot) >= anim_slot_count || arrays.empty() ||
				!arrays[0][*slot])
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			const auto* parts = arrays[0][*slot];
			push_hash(context, DB_GetXAssetNameHash
				? DB_GetXAssetNameHash(game::ASSET_TYPE_XANIM, parts)
				: *static_cast<const std::uint64_t*>(parts));
		}

		void nengine_weapon_anim_next(game::scrContext_t* context)
		{
			const auto from = gsc_builtins::get_param_int(context, 0).value_or(-1);
			const auto arrays = current_anim_arrays();
			if (arrays.empty())
			{
				gsc_builtins::push_int(context, -1);
				return;
			}

			for (auto slot = static_cast<std::size_t>(std::max(from + 1, 0)); slot < anim_slot_count; slot++)
			{
				if (arrays[0][slot])
				{
					gsc_builtins::push_int(context, static_cast<int>(slot));
					return;
				}
			}

			gsc_builtins::push_int(context, -1);
		}

		void nengine_asset_hash(game::scrContext_t* context)
		{
			const auto name = gsc_builtins::get_param_string(context, 0);
			if (!name)
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			push_hash(context, game::iw9::hash_asset(*name));
		}

		void nengine_weapon_anim_reset(game::scrContext_t* context)
		{
			std::lock_guard lock(originals_mutex);
			for (auto& [anims, saved] : originals)
			{
				std::copy(saved.begin(), saved.end(), anims);
			}

			originals.clear();
			request_rebuild();
			gsc_builtins::push_int(context, 1);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			static const auto& game_ = identification::game::get_target_game().client_name;
			if (game_ == "t10-mod"s)
			{
				return;
			}

			// mov r8, rva bg_weaponDefs[rcx+rdx*8] with rcx = __ImageBase, then mov r14, [r8+animPackage]
			batch.add("weapon_anim::bg_weaponDefs", reinterpret_cast<void**>(&bg_weaponDefs),
				"4C 8B 84 D1 ? ? ? ? 0F B7 17 49 8B E8 4A 8B B4 C9 ? ? ? ? 4C 89 44 24 ? 4D 8B B0 ? ? 00 00",
				SETUP_MOD(add(4).based_rel()));

			batch.add(SETUP_OFFSET(weaponDef_animPackage_offset),
				"4C 8B 84 D1 ? ? ? ? 0F B7 17 49 8B E8 4A 8B B4 C9 ? ? ? ? 4C 89 44 24 ? 4D 8B B0 ? ? 00 00",
				SETUP_OFFSET_MOD(add(30).as<std::uint32_t&>()));

			batch.add(SETUP_OFFSET(weaponDef_numAnimOverrides_offset),
				"8B 8D ? ? 00 00 33 C0 89 84 24 ? ? 00 00 8B F0 8B F8 85 C9 74 ? 8B C7 48 8D 1C 40 48 C1 E3 04 "
				"48 03 9D ? ? 00 00 48 83 7B 10 00 75 ? 48 83 7B 18 00",
				SETUP_OFFSET_MOD(add(2).as<std::uint32_t&>()));

			batch.add(SETUP_OFFSET(weaponDef_animOverrides_offset),
				"8B 8D ? ? 00 00 33 C0 89 84 24 ? ? 00 00 8B F0 8B F8 85 C9 74 ? 8B C7 48 8D 1C 40 48 C1 E3 04 "
				"48 03 9D ? ? 00 00 48 83 7B 10 00 75 ? 48 83 7B 18 00",
				SETUP_OFFSET_MOD(add(36).as<std::uint32_t&>()));

			batch.add("weapon_anim::bg_memcmp_right_site", &bg_memcmp_right_site,
				"41 B8 50 00 00 00 48 8D 4C 24 ? C5 F8 77 E8 ? ? ? ? 85 C0 74 04 B0 01 EB 2E",
				SETUP_MOD(add(14)));

			batch.add("weapon_anim::bg_memcmp_left_site", &bg_memcmp_left_site,
				"41 B8 50 00 00 00 48 8D 4C 24 ? C5 F8 77 E8 ? ? ? ? 85 C0 74 04 B0 01 EB 02",
				SETUP_MOD(add(14)));

			batch.add("weapon_anim::cg_memcmp_site", &cg_memcmp_site,
				"41 B8 50 00 00 00 48 8B CB C5 F8 77 E8 ? ? ? ? 85 C0 0F 94 C2 40 0F B6 C6",
				SETUP_MOD(add(12)));

			batch.add("weapon_anim::DB_GetXAssetNameHash", reinterpret_cast<void**>(&DB_GetXAssetNameHash),
				"48 63 C1 48 8D 0D ? ? ? ? 48 8D 04 40 48 03 C0 48 8B 04 C1 48 8B CA 48 FF E0");

			batch.add("weapon_anim::weapon_memcmp", reinterpret_cast<void**>(&weapon_memcmp),
				"41 B8 50 00 00 00 48 8B CB C5 F8 77 E8 ? ? ? ? 85 C0 0F 94 C2 40 0F B6 C6",
				SETUP_MOD(add(12).add(1).rip()));

			batch.add("weapon_anim::BG_MapWeaponAnimStateToAnimIndex", &BG_MapWeaponAnimStateToAnimIndex,
				"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 83 EC 40 "
				"0F B6 AC 24 98 00 00 00 48 8B DA 48 8B B4 24 90 00 00 00 45 0F B6 E1 8B BC 24 A0 00 00 00 "
				"4C 8B F1 4D 63 F8");
		}

		void post_unpack() override
		{
			if (!bg_weaponDefs || !weapon_memcmp || !cg_memcmp_site)
				return;

			utils::hook::call(cg_memcmp_site, cg_memcmp_stub);

			if (bg_memcmp_right_site)
				utils::hook::call(bg_memcmp_right_site, bg_memcmp_stub);

			if (bg_memcmp_left_site)
				utils::hook::call(bg_memcmp_left_site, bg_memcmp_stub);

			if (BG_MapWeaponAnimStateToAnimIndex)
				map_anim_state_hook.create(BG_MapWeaponAnimStateToAnimIndex, map_anim_state_stub);

			gsc_builtins::add_function("nengine_weapon_anim_set", nengine_weapon_anim_set);
			gsc_builtins::add_function("nengine_weapon_anim_remap", nengine_weapon_anim_remap);
			gsc_builtins::add_function("nengine_weapon_anim_copy", nengine_weapon_anim_copy);
			gsc_builtins::add_function("nengine_weapon_anim_slot", nengine_weapon_anim_slot);
			gsc_builtins::add_function("nengine_weapon_anim_has", nengine_weapon_anim_has);
			gsc_builtins::add_function("nengine_weapon_anim_hash", nengine_weapon_anim_hash);
			gsc_builtins::add_function("nengine_weapon_anim_next", nengine_weapon_anim_next);
			gsc_builtins::add_function("nengine_asset_hash", nengine_asset_hash);
			gsc_builtins::add_function("nengine_weapon_anim_reset", nengine_weapon_anim_reset);
		}
	};
}

REGISTER_COMPONENT(weapon_anim::component)
