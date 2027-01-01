#include <std_include.hpp>
#include "loader/component_loader.hpp"
#include "game/game.hpp"

#include "call_spoofer.hpp"
#include "scheduler.hpp"

#include <utils/hook.hpp>

namespace barriers
{
	namespace
	{
		constexpr std::uint32_t contents_clip_shot = 0x2000;
		constexpr std::uint32_t contents_player_clip = 0x10000;
		constexpr std::uint32_t contents_everything = 0xFFFFFFFF;

		enum class filter_type : std::int32_t
		{
			trace = 0,
			simulation = 1,
		};

		struct collision_filter
		{
			char __pad0[0x24];
			filter_type type;
		};
		static_assert(offsetof(collision_filter, type) == 0x24);

		struct filter_data
		{
			std::uint32_t material;
			std::uint32_t contents;
		};

		game::dvar_t_IW9* no_barriers_dvar = nullptr;

		void* filter_body_sig = nullptr;
		void* filter_shape_sig = nullptr;

		utils::hook::detour filter_body_hook;
		utils::hook::detour filter_shape_hook;

		class scoped_query_contents
		{
		public:
			scoped_query_contents(const collision_filter* filter, filter_data* query)
			{
				if (!(query->contents & contents_player_clip) || query->contents == contents_everything
					|| filter->type != filter_type::trace || !game::dvar_is_enabled_safe(no_barriers_dvar))
				{
					return;
				}

				query_ = query;
				original_ = query->contents;
				query->contents = (original_ & ~contents_player_clip) | contents_clip_shot;
			}

			~scoped_query_contents()
			{
				if (query_)
				{
					query_->contents = original_;
				}
			}

			scoped_query_contents(const scoped_query_contents&) = delete;
			scoped_query_contents& operator=(const scoped_query_contents&) = delete;

		private:
			filter_data* query_ = nullptr;
			std::uint32_t original_ = 0;
		};

		bool filter_body_stub(const collision_filter* filter, int query_type, filter_data* query, const void* body)
		{
			const scoped_query_contents contents(filter, query);
			return call_spoofer::spoof_hook_invoke<bool>(filter_body_hook, filter, query_type, query, body);
		}

		bool filter_shape_stub(const collision_filter* filter, int query_type, bool target_is_b, filter_data* a, filter_data* b)
		{
			const scoped_query_contents contents(filter, target_is_b ? a : b);
			return call_spoofer::spoof_hook_invoke<bool>(filter_shape_hook, filter, query_type, target_is_b, a, b);
		}
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{
			if (game::is_sat())
			{
				batch.add(SETUP_POINTER(filter_body_sig),
					"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 20 "
					"41 8B 41 54 49 8B F9 49 8B F0 4C 8B F1 A8 03");

				batch.add(SETUP_POINTER(filter_shape_sig),
					"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 30 "
					"8B 05 ? ? ? ? 49 8B E9 48 8D 1C C5 00 00 00 00 41 BC ? ? ? ? 65 48 8B 04 25 58 00 00 00 45 0F B6 F0 48 8B F1");
				return;
			}

			if (game::is_t10())
			{
				batch.add(SETUP_POINTER(filter_body_sig),
					"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 20 "
					"41 F6 41 54 03 49 8B F9 49 8B E8 48 8B F1");

				batch.add(SETUP_POINTER(filter_shape_sig),
					"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 49 8B F1 "
					"45 0F B6 F0 48 8B D9 E8 ? ? ? ? 48 8B B8 E0 03 00 00 48 85 FF");
				return;
			}

			batch.add(SETUP_POINTER(filter_body_sig),
				"48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 4C 89 4C 24 20 55 41 54 41 55 41 56 41 57 "
				"48 8D 6C 24 C9 48 81 EC ? ? ? ? 41 F6 41 54 03 4D 8B F0 48 8B F1");

			batch.add(SETUP_POINTER(filter_shape_sig),
				"40 53 55 48 83 EC 28 48 89 74 24 40 49 8B D9 48 89 7C 24 48 41 0F B6 F0 4C 89 74 24 50 4C 8B F1 E8");
		}

		void post_unpack() override
		{
			if (!filter_body_sig || !filter_shape_sig)
			{
				return;
			}

			scheduler::once([]
			{
				no_barriers_dvar = game::Dvar_RegisterBool("pan_nobarriers", false, game::DVAR_NOFLAG, "");
			}, scheduler::main);

			filter_body_hook.create(filter_body_sig, filter_body_stub);
			filter_shape_hook.create(filter_shape_sig, filter_shape_stub);
		}
	};
}

REGISTER_COMPONENT(barriers::component)
