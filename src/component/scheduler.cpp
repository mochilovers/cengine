#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "call_spoofer.hpp"
#include "scheduler.hpp"
#include "game/game.hpp"

#include <utils/hook.hpp>
#include <utils/concurrency.hpp>
#include <utils/string.hpp>
#include <utils/thread.hpp>

namespace scheduler
{
	namespace
	{
		struct task
		{
			std::function<bool()> handler{};
			std::chrono::milliseconds interval{};
			std::chrono::high_resolution_clock::time_point last_call{};
		};

		using task_list = std::vector<task>;

		class task_pipeline
		{
		public:
			void add(task&& task)
			{
				new_callbacks_.access([&task](task_list& tasks)
				{
					tasks.emplace_back(std::move(task));
				});
			}

			void execute()
			{
				callbacks_.access([&](task_list& tasks)
				{
					this->merge_callbacks();

					for (auto i = tasks.begin(); i != tasks.end();)
					{
						const auto now = std::chrono::high_resolution_clock::now();
						const auto diff = now - i->last_call;

						if (diff < i->interval)
						{
							++i;
							continue;
						}

						i->last_call = now;

						const auto res = i->handler();
						if (res == cond_end)
						{
							i = tasks.erase(i);
						}
						else
						{
							++i;
						}
					}
				});
			}

		private:
			utils::concurrency::container<task_list> new_callbacks_;
			utils::concurrency::container<task_list, std::recursive_mutex> callbacks_;

			void merge_callbacks()
			{
				callbacks_.access([&](task_list& tasks)
				{
					new_callbacks_.access([&](task_list& new_tasks)
					{
							tasks.insert(tasks.end(), std::move_iterator<task_list::iterator>(new_tasks.begin()),
								std::move_iterator<task_list::iterator>(new_tasks.end()));
						new_tasks = {};
					});
				});
			}
		};

		task_pipeline pipelines[pipeline::count];
		std::jthread thread;
		utils::hook::detour r_end_frame_hook;
		utils::hook::detour main_frame_hook;

		void execute(const pipeline type)
		{
			pipelines[type].execute();
		}

		void r_end_frame_stub()
		{
			execute(pipeline::renderer);
			call_spoofer::spoof_hook_invoke<void>(r_end_frame_hook);
		}

		void main_frame_stub(void* a1)
		{
			call_spoofer::spoof_hook_invoke<void>(main_frame_hook, a1);
			execute(pipeline::main);
		}
	}

	void schedule(const std::function<bool()>& callback, const pipeline type,
	              const std::chrono::milliseconds delay)
	{
		task task;
		task.handler = callback;
		task.interval = delay;
		task.last_call = std::chrono::high_resolution_clock::now();

		pipelines[type].add(std::move(task));
	}

	void loop(const std::function<void()>& callback, const pipeline type,
	          const std::chrono::milliseconds delay)
	{
		schedule([callback]()
		{
			callback();
			return cond_continue;
		}, type, delay);
	}

	void once(const std::function<void()>& callback, const pipeline type,
	          const std::chrono::milliseconds delay)
	{
		schedule([callback]()
		{
			callback();
			return cond_end;
		}, type, delay);
	}

	void on_game_initialized(const std::function<void()>& callback, const pipeline type,
	                         const std::chrono::milliseconds delay)
	{
		schedule([=]()
		{
			const auto data_flags = game::Live_SyncOnlineDataFlags(0);
			printf("data_flags: %d\n", data_flags);
			const auto dw_init = data_flags == 0;
			if (dw_init && game::Sys_IsDatabaseReady())
			{
				once(callback, type, delay);
				return cond_end;
			}

			return cond_continue;
		}, pipeline::main);
	}

	class component final : public component_interface
	{
	public:
		void find_signatures(memory::signature_store& batch) override
		{

			if (game::is_t10() || game::is_sat())
			{
				batch.add(SETUP_POINTER(game::FenceManager_Frame),
					"40 53 48 83 EC 30 48 8D 0D ? ? ? ? 48 89 74 24 40 E8 ? ? ? ? 33 DB 84 C0 74 ? "
					"48 8D 0D ? ? ? ? E8 ? ? ? ? F6 D8 1B C9 83 C1 02");

				if (game::is_t10())
				{
					batch.add(SETUP_POINTER(game::R_EndFrame),
						"E8 ? ? ? ? E8 ? ? ? ? E8 ? ? ? ? 48 8B 74 24 48 84 C0 74", GRAB_CALL);
				}
				else
				{
					batch.add(SETUP_POINTER(game::R_EndFrame),
						"84 C0 75 2F 48 8B 05 ? ? ? ? 48 83 B8 ? ? ? ? 00 74 1E", SETUP_MOD(sub(9)));
				}

				return;
			}

			batch.add(SETUP_POINTER(game::FenceManager_Frame), "8B CB E8 ? ? ? ? E8 ? ? ? ? E8 ? ? ? ? 48 8b 05 ? ? ? ? 8B", SETUP_MOD(add(8).rip()));
			batch.add(SETUP_POINTER(game::R_EndFrame),
				"E8 ? ? ? ? E8 ? ? ? ? E8 ? ? ? ? 84 C0 74 ? E8 ? ? ? ? 39 3D ? ? ? ? 48 8B D8 7E", GRAB_CALL);
		}

		void post_start() override
		{
			thread = std::jthread([](const std::stop_token& token)
			{
				utils::thread::set_name("Async Scheduler");
				while (!token.stop_requested())
				{
					execute(pipeline::async);
					std::this_thread::sleep_for(10ms);
				}
			});
		}

		void post_unpack() override
		{
			if (game::R_EndFrame)
			{
				r_end_frame_hook.create(game::R_EndFrame, r_end_frame_stub);
			}

			if (game::FenceManager_Frame)
			{
				main_frame_hook.create(game::FenceManager_Frame, main_frame_stub);
			}
		}

		void pre_destroy() override
		{
			if (thread.joinable())
			{
				thread.request_stop();
				thread.join();
			}
		}
	};
}

REGISTER_COMPONENT(scheduler::component)
