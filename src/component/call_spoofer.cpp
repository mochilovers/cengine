#include <std_include.hpp>

#include "call_spoofer.hpp"

#include "game/game.hpp"
#include <identification/game.hpp>
#include "loader/component_loader.hpp"

#include <utils/hook.hpp>

namespace call_spoofer 
{
	class component final : public component_interface
	{
		void post_load() override
		{
			auto* stub = utils::hook::assemble([](utils::hook::assembler& a) 
			{
				auto fixup = a.newLabel();

				a.pop(r11);
				a.add(rsp, 8);
				a.mov(rax, qword_ptr(rsp, 0x18));

				a.mov(r10, qword_ptr(rax));
				a.mov(qword_ptr(rsp), r10);

				a.mov(r10, qword_ptr(rax, 0x08));
				a.mov(qword_ptr(rax, 0x08), r11);

				a.mov(qword_ptr(rax, 0x10), rdi);
				a.lea(rdi, ptr(fixup));
				a.mov(qword_ptr(rax), rdi);
				a.mov(rdi, rax);

				a.jmp(r10);

				a.bind(fixup);
				a.sub(rsp, 0x10);
				a.mov(rcx, rdi);
				a.mov(rdi, qword_ptr(rcx, 0x10));
				a.jmp(qword_ptr(rcx, 0x08));
			});

			spoofer_stub = stub;
		}

		void find_signatures(memory::signature_store& batch) override 
		{
			batch.add(SETUP_POINTER(spoof_trampoline), "FF 27");
		}
	};
}

REGISTER_COMPONENT(call_spoofer::component)
