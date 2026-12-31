#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "game/game.hpp"

#include "gsc_builtins.hpp"

#include <utils/hook.hpp>

#include <array>
#include <unordered_map>

namespace weapon_anim
{
	namespace
	{
		constexpr auto rebuild_window = std::chrono::milliseconds(300);
		constexpr std::size_t anim_state_count = 0x100;

		namespace jup
		{
			constexpr std::size_t anim_slot_count = 0x804;

			struct anim_package
			{
				std::uint8_t pad[8];
				void** anims;
			};

			struct anim_override
			{
				std::uint8_t pad0[0x10];
				anim_package* package;
				anim_package* alt_package;
				std::uint8_t pad1[0x10];
			};

			static_assert(sizeof(anim_override) == 48);
		}

		namespace t10
		{
			constexpr std::size_t anim_slot_count = 0xB0D;
			constexpr std::size_t anim_block_stride = 0x58D8;
			constexpr std::size_t held_anim_blocks = 2;
		}

		namespace sat
		{
			constexpr std::size_t anim_slot_count = 0x125E;
			constexpr std::size_t anim_block_stride = 0x9430;
			constexpr std::size_t held_anim_blocks = 2;
			constexpr int xanim_asset_type = 6;
		}

		struct
		{
			std::uint32_t anim_package = 0xB8;
			std::uint32_t num_anim_overrides = 0x2EB0;
			std::uint32_t anim_overrides = 0x2EB8;
		} weapon_def_offsets;

		struct
		{
			utils::hook::detour map_anim_state;
			utils::hook::detour build_weapon_anims;
		} hooks;

		struct
		{
			std::mutex mutex;
			const void* def;
			std::array<std::int32_t, anim_state_count> slots;
		} anim_states;

		struct
		{
			std::atomic<std::uint16_t> current;
			std::atomic<std::uint16_t> previous;
		} weapon_index;

		std::atomic<std::chrono::steady_clock::time_point> rebuild_until;

		bool rebuild_forced()
		{
			return std::chrono::steady_clock::now() < rebuild_until.load();
		}

		void request_rebuild()
		{
			rebuild_until = std::chrono::steady_clock::now() + rebuild_window;
		}

		std::uint16_t weapon_index_default(const void* weapon)
		{
			return weapon ? *static_cast<const std::uint16_t*>(weapon) : std::uint16_t{0};
		}

		std::uint16_t sat_weapon_index_at(const void* ptr, const std::size_t offset)
		{
			if (!ptr)
			{
				return 0;
			}

			const auto word = *reinterpret_cast<const std::uint32_t*>(
				static_cast<const std::uint8_t*>(ptr) + offset);
			return static_cast<std::uint16_t>((word >> 10) & 0x7FFu);
		}

		std::uint16_t sat_weapon_index(const void* weapon)
		{
			return sat_weapon_index_at(weapon, 8);
		}

		std::uint16_t sat_memcmp_weapon_index(const void* fresh)
		{
			return sat_weapon_index_at(fresh, 4);
		}

		std::uint8_t* weapon_def(const std::uint16_t index)
		{
			if (!game::bg_weaponDefs || !index)
			{
				return nullptr;
			}

			return static_cast<std::uint8_t*>(game::bg_weaponDefs[index]);
		}

		std::uint8_t* current_weapon_def()
		{
			return weapon_def(weapon_index.current.load());
		}

		namespace package_patch
		{
			std::mutex originals_mutex;
			std::unordered_map<void**, std::vector<void*>> originals;

			void** def_anims(const std::uint8_t* def)
			{
				const auto* package = *reinterpret_cast<jup::anim_package* const*>(def + weapon_def_offsets.anim_package);
				return package ? package->anims : nullptr;
			}

			std::vector<void**> current_anim_arrays()
			{
				std::vector<void**> arrays;

				const auto* def = current_weapon_def();
				if (!def)
				{
					return arrays;
				}

				const auto push = [&](const jup::anim_package* package)
				{
					if (package && package->anims)
					{
						arrays.push_back(package->anims);
					}
				};

				push(*reinterpret_cast<jup::anim_package* const*>(def + weapon_def_offsets.anim_package));

				const auto override_count = *reinterpret_cast<const std::uint32_t*>(def + weapon_def_offsets.num_anim_overrides);
				const auto* overrides = *reinterpret_cast<jup::anim_override* const*>(def + weapon_def_offsets.anim_overrides);
				for (std::uint32_t i = 0; overrides && i < override_count; i++)
				{
					push(overrides[i].package);
					push(overrides[i].alt_package);
				}

				return arrays;
			}

			bool set_slot(const std::size_t slot, void* parts)
			{
				const auto arrays = current_anim_arrays();
				if (arrays.empty())
				{
					return false;
				}

				std::lock_guard lock(originals_mutex);
				for (auto* anims : arrays)
				{
					if (!originals.contains(anims))
					{
						originals.emplace(anims, std::vector<void*>(anims, anims + jup::anim_slot_count));
					}

					anims[slot] = parts;
				}

				return true;
			}

			void* base_parts(const std::uint8_t* def, const std::size_t slot)
			{
				auto* const anims = def_anims(def);
				if (!anims)
				{
					return nullptr;
				}

				std::lock_guard lock(originals_mutex);
				const auto it = originals.find(anims);
				return it != originals.end() ? it->second[slot] : anims[slot];
			}

			void* live_parts(const std::size_t slot)
			{
				auto* const def = current_weapon_def();
				auto* const anims = def ? def_anims(def) : nullptr;
				return anims ? anims[slot] : nullptr;
			}

			void reset()
			{
				std::lock_guard lock(originals_mutex);
				for (auto& [anims, saved] : originals)
				{
					std::copy(saved.begin(), saved.end(), anims);
				}

				originals.clear();
			}
		}

		namespace build_override
		{
			std::mutex mutex;
			std::unordered_map<const std::uint8_t*, std::vector<void*>> built;
			std::unordered_map<const std::uint8_t*, std::unordered_map<std::size_t, void*>> overrides;

			void apply_built_anims(const std::uint16_t index, void** anims, const std::size_t slot_count,
				const std::size_t block_stride, const std::size_t held_blocks)
			{
				const auto* def = weapon_def(index);
				if (!def)
				{
					return;
				}

				std::lock_guard lock(mutex);
				built[def].assign(anims, anims + slot_count);

				const auto it = overrides.find(def);
				if (it == overrides.end())
				{
					return;
				}

				for (std::size_t block = 0; block < held_blocks; block++)
				{
					auto* const block_anims = reinterpret_cast<void**>(
						reinterpret_cast<std::uint8_t*>(anims) + block * block_stride);
					for (const auto& [slot, parts] : it->second)
					{
						block_anims[slot] = parts;
					}
				}
			}

			void t10_build_weapon_anims_stub(void* ps, const void* weapon, const void* other_weapon,
				const bool unk4, const bool unk5, void** anims, void* unk7)
			{
				hooks.build_weapon_anims.invoke<void>(ps, weapon, other_weapon, unk4, unk5, anims, unk7);
				apply_built_anims(weapon_index_default(weapon), anims,
					t10::anim_slot_count, t10::anim_block_stride, t10::held_anim_blocks);
			}

			bool sat_build_weapon_anims_stub(void* ps, const void* weapon, const void* other_weapon,
				const bool dual_wield, const bool unk5, const bool unk6, const bool unk7,
				void* temp_anims, void* bitarrays, const int start_slot, const int slot_count,
				void** anims, void* handler)
			{
				const auto result = hooks.build_weapon_anims.invoke<bool>(ps, weapon, other_weapon,
					dual_wield, unk5, unk6, unk7, temp_anims, bitarrays, start_slot, slot_count,
					anims, handler);

				if (ps && anims && start_slot == 0 && slot_count == static_cast<int>(sat::anim_slot_count))
				{
					apply_built_anims(sat_weapon_index(weapon), anims,
						sat::anim_slot_count, sat::anim_block_stride, sat::held_anim_blocks);
				}

				return result;
			}

			bool set_slot(const std::size_t slot, void* parts)
			{
				const auto* def = current_weapon_def();
				if (!def)
				{
					return false;
				}

				std::lock_guard lock(mutex);
				overrides[def][slot] = parts;
				return true;
			}

			void* base_parts(const std::uint8_t* def, const std::size_t slot)
			{
				std::lock_guard lock(mutex);
				const auto it = built.find(def);
				return it != built.end() ? it->second[slot] : nullptr;
			}

			void* live_parts(const std::size_t slot)
			{
				const auto* def = current_weapon_def();
				if (!def)
				{
					return nullptr;
				}

				{
					std::lock_guard lock(mutex);
					const auto def_overrides = overrides.find(def);
					if (def_overrides != overrides.end())
					{
						const auto it = def_overrides->second.find(slot);
						if (it != def_overrides->second.end())
						{
							return it->second;
						}
					}
				}

				return base_parts(def, slot);
			}

			void reset()
			{
				std::lock_guard lock(mutex);
				overrides.clear();
			}
		}

		struct anim_backend
		{
			std::size_t slot_count;
			int xanim_asset_type;
			std::uint16_t (*weapon_index_from_weapon)(const void* weapon);
			std::uint16_t (*weapon_index_from_memcmp)(const void* fresh);
			bool (*set_slot)(std::size_t slot, void* parts);
			void* (*base_parts)(const std::uint8_t* def, std::size_t slot);
			void* (*live_parts)(std::size_t slot);
			void (*reset)();
		};

		constexpr anim_backend jup_backend{ jup::anim_slot_count, game::ASSET_TYPE_XANIM, weapon_index_default,
			weapon_index_default, package_patch::set_slot, package_patch::base_parts, package_patch::live_parts,
			package_patch::reset };
		constexpr anim_backend t10_backend{ t10::anim_slot_count, game::ASSET_TYPE_XANIM, weapon_index_default,
			weapon_index_default, build_override::set_slot, build_override::base_parts, build_override::live_parts,
			build_override::reset };
		constexpr anim_backend sat_backend{ sat::anim_slot_count, sat::xanim_asset_type, sat_weapon_index,
			sat_memcmp_weapon_index, build_override::set_slot, build_override::base_parts, build_override::live_parts,
			build_override::reset };

		const anim_backend* backend = &jup_backend;

		int bg_memcmp_stub(const void* fresh, const void* cached, const std::size_t size)
		{
			return rebuild_forced() ? 1 : game::weapon_memcmp(fresh, cached, size);
		}

		int cg_memcmp_stub(const void* fresh, const void* cached, const std::size_t size)
		{
			const auto index = backend->weapon_index_from_memcmp(fresh);
			if (index && index != weapon_index.current.load())
			{
				weapon_index.previous = weapon_index.current.exchange(index);
			}

			return rebuild_forced() ? 1 : game::weapon_memcmp(fresh, cached, size);
		}

		bool valid_slot(const std::optional<int>& slot)
		{
			return slot && *slot >= 0 && static_cast<std::size_t>(*slot) < backend->slot_count;
		}

		int map_anim_state_stub(void* weapon_map, void* ps, const int state, const bool previous_melee,
			const void* weapon, const bool alternate, const int hand, void* handler)
		{
			const auto result = hooks.map_anim_state.invoke<int>(weapon_map, ps, state, previous_melee, weapon,
				alternate, hand, handler);

			const auto index = backend->weapon_index_from_weapon(weapon);
			if (!index || index != weapon_index.current.load())
			{
				return result;
			}

			std::lock_guard lock(anim_states.mutex);
			const auto* def = weapon_def(index);
			if (def == anim_states.def)
			{
				return result;
			}

			for (std::size_t i = 0; i < anim_state_count; i++)
			{
				const auto slot = hooks.map_anim_state.invoke<int>(weapon_map, ps, static_cast<int>(i), false, weapon,
					alternate, hand, handler);
				anim_states.slots[i] = slot >= 0 && static_cast<std::size_t>(slot) < backend->slot_count ? slot : -1;
			}

			anim_states.def = def;
			return result;
		}

		int anim_state_slot(const int state)
		{
			if (state < 0 || static_cast<std::size_t>(state) >= anim_state_count)
			{
				return -1;
			}

			std::lock_guard lock(anim_states.mutex);
			if (!anim_states.def || anim_states.def != current_weapon_def())
			{
				return -1;
			}

			return anim_states.slots[state];
		}

		bool set_slot(const std::size_t slot, void* parts)
		{
			if (!backend->set_slot(slot, parts))
			{
				return false;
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

			const auto header = game::DB_FindXAssetHeader_IW9(
				static_cast<game::XAssetType>(backend->xanim_asset_type), hash, 0);
			return header.scriptfile;
		}

		bool copy_slot(const std::optional<int>& dst, const std::optional<int>& src, const std::uint8_t* def)
		{
			if (!valid_slot(dst) || !valid_slot(src) || !def)
			{
				return false;
			}

			auto* const parts = backend->base_parts(def, static_cast<std::size_t>(*src));
			return parts && set_slot(static_cast<std::size_t>(*dst), parts);
		}

		void* param_live_parts(game::scrContext_t* context)
		{
			const auto slot = gsc_builtins::get_param_int(context, 0);
			return valid_slot(slot) ? backend->live_parts(static_cast<std::size_t>(*slot)) : nullptr;
		}

		void push_hash(game::scrContext_t* context, const std::uint64_t hash)
		{
			gsc_builtins::push_string(context, std::format("{:x}", hash).data());
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			if (game::is_sat())
			{
				backend = &sat_backend;
				find_sat_signatures(batch);
				return;
			}

			if (game::is_t10())
			{
				backend = &t10_backend;
				find_t10_signatures(batch);
				return;
			}

			// mov r8, rva bg_weaponDefs[rcx+rdx*8] with rcx = __ImageBase, then mov r14, [r8+animPackage]
			batch.add(SETUP_POINTER(game::bg_weaponDefs),
				"4C 8B 84 D1 ? ? ? ? 0F B7 17 49 8B E8 4A 8B B4 C9 ? ? ? ? 4C 89 44 24 ? 4D 8B B0 ? ? 00 00",
				SETUP_MOD(add(4).based_rel()));

			batch.add(SETUP_OFFSET(weapon_def_offsets.anim_package),
				"4C 8B 84 D1 ? ? ? ? 0F B7 17 49 8B E8 4A 8B B4 C9 ? ? ? ? 4C 89 44 24 ? 4D 8B B0 ? ? 00 00",
				SETUP_OFFSET_MOD(add(30).as<std::uint32_t&>()));

			batch.add(SETUP_OFFSET(weapon_def_offsets.num_anim_overrides),
				"8B 8D ? ? 00 00 33 C0 89 84 24 ? ? 00 00 8B F0 8B F8 85 C9 74 ? 8B C7 48 8D 1C 40 48 C1 E3 04 "
				"48 03 9D ? ? 00 00 48 83 7B 10 00 75 ? 48 83 7B 18 00",
				SETUP_OFFSET_MOD(add(2).as<std::uint32_t&>()));

			batch.add(SETUP_OFFSET(weapon_def_offsets.anim_overrides),
				"8B 8D ? ? 00 00 33 C0 89 84 24 ? ? 00 00 8B F0 8B F8 85 C9 74 ? 8B C7 48 8D 1C 40 48 C1 E3 04 "
				"48 03 9D ? ? 00 00 48 83 7B 10 00 75 ? 48 83 7B 18 00",
				SETUP_OFFSET_MOD(add(36).as<std::uint32_t&>()));

			batch.add(SETUP_POINTER(game::BG_WeaponMemcmpRightSite),
				"41 B8 50 00 00 00 48 8D 4C 24 ? C5 F8 77 E8 ? ? ? ? 85 C0 74 04 B0 01 EB 2E",
				SETUP_MOD(add(14)));

			batch.add(SETUP_POINTER(game::BG_WeaponMemcmpLeftSite),
				"41 B8 50 00 00 00 48 8D 4C 24 ? C5 F8 77 E8 ? ? ? ? 85 C0 74 04 B0 01 EB 02",
				SETUP_MOD(add(14)));

			batch.add(SETUP_POINTER(game::CG_WeaponMemcmpSite),
				"41 B8 50 00 00 00 48 8B CB C5 F8 77 E8 ? ? ? ? 85 C0 0F 94 C2 40 0F B6 C6",
				SETUP_MOD(add(12)));

			batch.add(SETUP_POINTER(game::DB_GetXAssetNameHash),
				"48 63 C1 48 8D 0D ? ? ? ? 48 8D 04 40 48 03 C0 48 8B 04 C1 48 8B CA 48 FF E0");

			batch.add(SETUP_POINTER(game::weapon_memcmp),
				"41 B8 50 00 00 00 48 8B CB C5 F8 77 E8 ? ? ? ? 85 C0 0F 94 C2 40 0F B6 C6",
				SETUP_MOD(add(12).add(1).rip()));

			batch.add(SETUP_POINTER(game::BG_MapWeaponAnimStateToAnimIndex),
				"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 83 EC 40 "
				"0F B6 AC 24 98 00 00 00 48 8B DA 48 8B B4 24 90 00 00 00 45 0F B6 E1 8B BC 24 A0 00 00 00 "
				"4C 8B F1 4D 63 F8");
		}

		void post_unpack() override
		{
			if (!game::bg_weaponDefs || !game::weapon_memcmp || !game::CG_WeaponMemcmpSite)
			{
				return;
			}

			if (backend == &t10_backend || backend == &sat_backend)
			{
				if (!game::BG_BuildWeaponAnims)
				{
					return;
				}

				hooks.build_weapon_anims.create(game::BG_BuildWeaponAnims, backend == &sat_backend
					? static_cast<void*>(build_override::sat_build_weapon_anims_stub)
					: static_cast<void*>(build_override::t10_build_weapon_anims_stub));
			}

			utils::hook::call(game::CG_WeaponMemcmpSite, cg_memcmp_stub);

			if (game::BG_WeaponMemcmpRightSite)
			{
				utils::hook::call(game::BG_WeaponMemcmpRightSite, bg_memcmp_stub);
			}

			if (game::BG_WeaponMemcmpLeftSite)
			{
				utils::hook::call(game::BG_WeaponMemcmpLeftSite, bg_memcmp_stub);
			}

			if (game::BG_MapWeaponAnimStateToAnimIndex)
			{
				hooks.map_anim_state.create(game::BG_MapWeaponAnimStateToAnimIndex, map_anim_state_stub);
			}

			gsc_builtins::add_function("nengine_weapon_anim_set", [](game::scrContext_t* context)
			{
				const auto slot = gsc_builtins::get_param_int(context, 0);
				const auto name = gsc_builtins::get_param_string(context, 1);
				auto* const parts = valid_slot(slot) && name ? find_xanim(*name) : nullptr;
				gsc_builtins::push_int(context, parts && set_slot(static_cast<std::size_t>(*slot), parts));
			});

			gsc_builtins::add_function("nengine_weapon_anim_remap", [](game::scrContext_t* context)
			{
				const auto dst = gsc_builtins::get_param_int(context, 0);
				const auto src = gsc_builtins::get_param_int(context, 1);
				gsc_builtins::push_int(context, copy_slot(dst, src, current_weapon_def()));
			});

			gsc_builtins::add_function("nengine_weapon_anim_copy", [](game::scrContext_t* context)
			{
				const auto dst = gsc_builtins::get_param_int(context, 0);
				const auto src = gsc_builtins::get_param_int(context, 1);
				gsc_builtins::push_int(context, copy_slot(dst, src, weapon_def(weapon_index.previous.load())));
			});

			gsc_builtins::add_function("nengine_weapon_anim_slot", [](game::scrContext_t* context)
			{
				const auto state = gsc_builtins::get_param_int(context, 0);
				gsc_builtins::push_int(context, state ? anim_state_slot(*state) : -1);
			});

			gsc_builtins::add_function("nengine_weapon_anim_has", [](game::scrContext_t* context)
			{
				gsc_builtins::push_int(context, param_live_parts(context) != nullptr);
			});

			gsc_builtins::add_function("nengine_weapon_anim_hash", [](game::scrContext_t* context)
			{
				const auto* parts = param_live_parts(context);
				if (!parts)
				{
					gsc_builtins::push_string(context, "");
					return;
				}

				push_hash(context, game::DB_GetXAssetNameHash
					? game::DB_GetXAssetNameHash(backend->xanim_asset_type, parts)
					: *static_cast<const std::uint64_t*>(parts));
			});

			gsc_builtins::add_function("nengine_weapon_anim_next", [](game::scrContext_t* context)
			{
				const auto from = gsc_builtins::get_param_int(context, 0).value_or(-1);
				for (auto slot = static_cast<std::size_t>(std::max(from + 1, 0)); slot < backend->slot_count; slot++)
				{
					if (backend->live_parts(slot))
					{
						gsc_builtins::push_int(context, static_cast<int>(slot));
						return;
					}
				}

				gsc_builtins::push_int(context, -1);
			});

			gsc_builtins::add_function("nengine_asset_hash", [](game::scrContext_t* context)
			{
				const auto name = gsc_builtins::get_param_string(context, 0);
				if (!name)
				{
					gsc_builtins::push_string(context, "");
					return;
				}

				push_hash(context, game::iw9::hash_asset(*name));
			});

			gsc_builtins::add_function("nengine_weapon_anim_reset", [](game::scrContext_t* context)
			{
				backend->reset();
				request_rebuild();
				gsc_builtins::push_int(context, 1);
			});
		}

	private:
		static void find_t10_signatures(memory::signature_store& batch)
		{
			// mov r8, [r10+rdx*8+bg_weaponDefs] with r10 = __ImageBase, then mov r13, [r8+animPackage]
			batch.add(SETUP_POINTER(game::bg_weaponDefs),
				"4D 8B 84 D2 ? ? ? ? 4C 89 44 24 ? 48 8D 14 CD ? ? ? ? 4A 8B 0C 12 49 8B E8 4B 8B B4 CA ? ? ? ? "
				"4D 8B A8 ? ? 00 00",
				SETUP_MOD(add(4).based_rel()));

			batch.add(SETUP_OFFSET(weapon_def_offsets.anim_package),
				"4D 8B 84 D2 ? ? ? ? 4C 89 44 24 ? 48 8D 14 CD ? ? ? ? 4A 8B 0C 12 49 8B E8 4B 8B B4 CA ? ? ? ? "
				"4D 8B A8 ? ? 00 00",
				SETUP_OFFSET_MOD(add(39).as<std::uint32_t&>()));

			batch.add(SETUP_POINTER(game::BG_BuildWeaponAnims),
				"88 5C 24 20 E8 ? ? ? ? 4C 8D 85 ? ? ? ? 49 8B CD 48 8D 95 ? ? ? ? E8",
				SETUP_MOD(add(5).rip()));

			batch.add(SETUP_POINTER(game::BG_WeaponMemcmpRightSite),
				"41 B8 46 00 00 00 48 8D 4C 24 ? C5 F8 77 E8 ? ? ? ? 85 C0 74 04 B0 01 EB 34",
				SETUP_MOD(add(14)));

			batch.add(SETUP_POINTER(game::BG_WeaponMemcmpLeftSite),
				"41 B8 46 00 00 00 48 8D 8C 24 ? ? ? ? C5 F8 77 E8 ? ? ? ? 85 C0 74 04 B0 01 EB 02",
				SETUP_MOD(add(17)));

			batch.add(SETUP_POINTER(game::CG_WeaponMemcmpSite),
				"41 B8 46 00 00 00 48 8B CB C5 F8 77 E8 ? ? ? ? 85 C0 40 0F B6 F6 41 0F 45 F7",
				SETUP_MOD(add(12)));

			batch.add(SETUP_POINTER(game::DB_GetXAssetNameHash),
				"48 63 C1 48 8D 0D ? ? ? ? 48 8D 04 40 48 03 C0 48 8B 04 C1 48 8B CA 48 FF E0");

			batch.add(SETUP_POINTER(game::weapon_memcmp),
				"41 B8 46 00 00 00 48 8B CB C5 F8 77 E8 ? ? ? ? 85 C0 40 0F B6 F6 41 0F 45 F7",
				SETUP_MOD(add(13).rip()));

			batch.add(SETUP_POINTER(game::BG_MapWeaponAnimStateToAnimIndex),
				"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 83 EC 40 "
				"0F B6 B4 24 A0 00 00 00 48 8B DA 0F B6 BC 24 98 00 00 00 45 0F B6 E9 48 8B AC 24 90 00 00 00 "
				"4C 8B E1 4D 63 F0");
		}

		static void find_sat_signatures(memory::signature_store& batch)
		{
			batch.add(SETUP_POINTER(game::bg_weaponDefs),
				"48 8B 44 24 28 48 8D 0D ? ? ? ? 48 C1 E8 0A 25 FF 07 00 00 48 8B 04 C1 44 38 B0 ? ? 00 00",
				SETUP_MOD(add(8).rip()));

			batch.add(SETUP_POINTER(game::BG_BuildWeaponAnims),
				"44 88 7C 24 30 88 44 24 28 40 88 7C 24 20 E8 ? ? ? ? 49 8D 95 ? ? 00 00 49 8B CD "
				"E8 ? ? ? ? 49 8D 95 ? ? 00 00 49 8D 8D ? ? 00 00",
				SETUP_MOD(add(15).rip()));

			batch.add(SETUP_POINTER(game::BG_WeaponMemcmpRightSite),
				"41 B8 34 00 00 00 48 8D 4C 24 ? C5 F8 77 E8 ? ? ? ? 85 C0 74 04 B1 01 EB ?",
				SETUP_MOD(add(14)));

			batch.add(SETUP_POINTER(game::BG_WeaponMemcmpLeftSite),
				"48 83 C2 04 48 8D 4C 24 ? 41 B8 34 00 00 00 C5 F8 77 E8 ? ? ? ? 85 C0 74 04 B1 01 EB ?",
				SETUP_MOD(add(18)));

			static constexpr auto cg_memcmp =
				"48 8D 53 04 41 B8 34 00 00 00 49 8D 0C ? C5 F8 77 E8 ? ? ? ? 85 C0 40 0F B6 F6 "
				"B8 01 00 00 00 0F 45 F0";

			batch.add(SETUP_POINTER(game::CG_WeaponMemcmpSite), cg_memcmp,
				SETUP_MOD(add(17)));

			batch.add(SETUP_POINTER(game::weapon_memcmp), cg_memcmp,
				SETUP_MOD(add(18).rip()));

			batch.add(SETUP_POINTER(game::BG_MapWeaponAnimStateToAnimIndex),
				"48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 20 44 89 44 24 18 55 41 54 41 55 41 56 41 57 "
				"48 8B EC 48 83 EC 40 44 0F B6 75 60 48 8B F2 44 0F B6 6D 58 41 0F B6 F9 4C 8B 7D 50 48 8B D9");
		}
	};
}

REGISTER_COMPONENT(weapon_anim::component)
