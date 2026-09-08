#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "scheduler.hpp"
#include "patches.hpp"

#include "game/game.hpp"

#include <utils/hook.hpp>
#include <utils/io.hpp>
#include <utils/minidump.hpp>
#include <utils/string.hpp>
#include <utils/thread.hpp>

#include <DbgHelp.h>

//#include <version.hpp>

namespace exception
{
	namespace
	{
		const char* crash_name;

		thread_local struct
		{
			DWORD code = 0;
			PVOID address = nullptr;
		} exception_data;

		void show_mouse_cursor()
		{
			while (ShowCursor(TRUE) < 0);
		}

		void display_error_dialog()
		{
			std::string error_str = utils::string::va("Fatal error (0x%08X) at 0x%p.\n"
				"A minidump has been written at: %s\n\n",
				exception_data.code, exception_data.address, crash_name);

			utils::thread::suspend_other_threads();
			show_mouse_cursor();

			MessageBoxA(nullptr, error_str.data(), "ERROR", MB_ICONERROR);
			TerminateProcess(GetCurrentProcess(), exception_data.code);
		}

		void reset_state()
		{
			display_error_dialog();
		}

		size_t get_reset_state_stub()
		{
			static auto* stub = utils::hook::assemble([](utils::hook::assembler& a)
			{
				a.sub(rsp, 0x10);
				a.or_(rsp, 0x8);
				a.jmp(reset_state);
			});

			return reinterpret_cast<size_t>(stub);
		}

		std::string get_timestamp()
		{
			tm ltime{};
			char timestamp[MAX_PATH] = { 0 };
			const auto time = _time64(nullptr);

			_localtime64_s(&ltime, &time);
			strftime(timestamp, sizeof(timestamp) - 1, "%Y-%m-%d-%H-%M-%S", &ltime);

			return timestamp;
		}

		const char* get_exception_string(DWORD exception)
		{
#define EXCEPTION_CASE(CODE)	case EXCEPTION_##CODE : return "EXCEPTION_" #CODE
			switch (exception)
			{
				EXCEPTION_CASE(ACCESS_VIOLATION);
				EXCEPTION_CASE(DATATYPE_MISALIGNMENT);
				EXCEPTION_CASE(BREAKPOINT);
				EXCEPTION_CASE(SINGLE_STEP);
				EXCEPTION_CASE(ARRAY_BOUNDS_EXCEEDED);
				EXCEPTION_CASE(FLT_DENORMAL_OPERAND);
				EXCEPTION_CASE(FLT_DIVIDE_BY_ZERO);
				EXCEPTION_CASE(FLT_INEXACT_RESULT);
				EXCEPTION_CASE(FLT_INVALID_OPERATION);
				EXCEPTION_CASE(FLT_OVERFLOW);
				EXCEPTION_CASE(FLT_STACK_CHECK);
				EXCEPTION_CASE(FLT_UNDERFLOW);
				EXCEPTION_CASE(INT_DIVIDE_BY_ZERO);
				EXCEPTION_CASE(INT_OVERFLOW);
				EXCEPTION_CASE(PRIV_INSTRUCTION);
				EXCEPTION_CASE(IN_PAGE_ERROR);
				EXCEPTION_CASE(ILLEGAL_INSTRUCTION);
				EXCEPTION_CASE(NONCONTINUABLE_EXCEPTION);
				EXCEPTION_CASE(STACK_OVERFLOW);
				EXCEPTION_CASE(INVALID_DISPOSITION);
				EXCEPTION_CASE(GUARD_PAGE);
				EXCEPTION_CASE(INVALID_HANDLE);
			default:
				return "UNKNOWN";
			}
#undef EXCEPTION_CASE
		}

		std::string get_memory_registers(const LPEXCEPTION_POINTERS exception_info)
		{
			if (IsBadReadPtr(exception_info, sizeof(EXCEPTION_POINTERS)))
				return "";

			const auto* ctx = exception_info->ContextRecord;

			std::string registers_scroll{};
			registers_scroll.append("registers:\r\n{\r\n");

			const auto x64register = [&registers_scroll](const char* key, DWORD64 value)
				{
					registers_scroll.append(utils::string::va("\t%s = 0x%llX\r\n", key, value));
				};

			x64register("rax", ctx->Rax);
			x64register("rbx", ctx->Rbx);
			x64register("rcx", ctx->Rcx);
			x64register("rdx", ctx->Rdx);
			x64register("rsp", ctx->Rsp);
			x64register("rbp", ctx->Rbp);
			x64register("rsi", ctx->Rsi);
			x64register("rdi", ctx->Rdi);
			x64register("r8", ctx->R8);
			x64register("r9", ctx->R9);
			x64register("r10", ctx->R10);
			x64register("r11", ctx->R11);
			x64register("r12", ctx->R12);
			x64register("r13", ctx->R13);
			x64register("r14", ctx->R14);
			x64register("r15", ctx->R15);
			x64register("rip", ctx->Rip);

			registers_scroll.append("}");

			return registers_scroll;
		}

		// RtlCaptureStackBackTrace walks the filter's own frames, not the faulting ones,
		// so the unwind has to start from the exception context record.
		std::string get_callstack_summary(const LPEXCEPTION_POINTERS exceptioninfo, int trace_depth = 32)
		{
			std::string callstack_scroll("callstack:\r\n{\r\n");

			auto context = *exceptioninfo->ContextRecord;

			STACKFRAME64 frame{};
			frame.AddrPC.Offset = context.Rip;
			frame.AddrPC.Mode = AddrModeFlat;
			frame.AddrFrame.Offset = context.Rbp;
			frame.AddrFrame.Mode = AddrModeFlat;
			frame.AddrStack.Offset = context.Rsp;
			frame.AddrStack.Mode = AddrModeFlat;

			const auto process = GetCurrentProcess();
			SymInitialize(process, nullptr, TRUE);

			for (int i = 0; i < trace_depth; ++i)
			{
				if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context,
					nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || !frame.AddrPC.Offset)
				{
					break;
				}

				const auto from = utils::nt::library::get_by_address(reinterpret_cast<void*>(frame.AddrPC.Offset));
				if (!from)
				{
					continue;
				}

				const auto rva = frame.AddrPC.Offset - reinterpret_cast<uint64_t>(from.get_ptr());
				callstack_scroll.append(std::format("\t{}: {:012X}\r\n", from.get_name(), rva));
			}

			SymCleanup(process);
			return callstack_scroll.append("}");
		}

		// the VM keeps no unwindable frames, so an injected script that faults leaves nothing in
		// the native callstack - its bytecode addresses only survive as raw stack words.
		std::string get_script_frames(const LPEXCEPTION_POINTERS exceptioninfo)
		{
			std::string scroll("custom script addresses:\r\n{\r\n");

			std::vector<std::string> seen;
			const auto note = [&](const std::uint64_t value)
				{
					auto described = patches::describe_script_address(value);
					if (!described || std::find(seen.begin(), seen.end(), *described) != seen.end())
					{
						return;
					}

					scroll.append(std::format("\t{:016X}: {}\r\n", value, *described));
					seen.push_back(std::move(*described));
				};

			const auto* ctx = exceptioninfo->ContextRecord;
			for (const auto reg : { ctx->Rax, ctx->Rbx, ctx->Rcx, ctx->Rdx, ctx->Rsi, ctx->Rdi,
				ctx->R8, ctx->R9, ctx->R10, ctx->R11, ctx->R12, ctx->R13, ctx->R14, ctx->R15 })
			{
				note(reg);
			}

			NT_TIB* tib = reinterpret_cast<NT_TIB*>(NtCurrentTeb());
			const auto stack_top = reinterpret_cast<std::uint64_t>(tib->StackBase);
			auto* word = reinterpret_cast<const std::uint64_t*>(ctx->Rsp & ~7ull);

			for (; reinterpret_cast<std::uint64_t>(word) < stack_top; ++word)
			{
				note(*word);
			}

			return scroll.append("}");
		}

		std::string generate_crash_info(const LPEXCEPTION_POINTERS exceptioninfo)
		{
			const auto main_module = utils::nt::library{};
			const auto rip_address = exceptioninfo->ExceptionRecord->ExceptionAddress;

			std::string info{};
			const auto line = [&info](const std::string& text)
				{
					info.append(text);
					info.append("\r\n");
				};

			std::string platform = "BNet";
			std::string os = utils::nt::is_wine() ? "wine" : "windows";

			line("Crash Report");
			line("Timestamp: "s + get_timestamp());
			line("OS: "s + os);
			line("Platform: "s + platform);
			line("\r\n");
			line(utils::string::va("Exception Code: 0x%08X(%s)", exceptioninfo->ExceptionRecord->ExceptionCode,
				get_exception_string(exceptioninfo->ExceptionRecord->ExceptionCode)));
			line(utils::string::va("Exception Addr: 0x%llX[%s]", exceptioninfo->ExceptionRecord->ExceptionAddress,
				utils::nt::library::get_by_address(exceptioninfo->ExceptionRecord->ExceptionAddress).get_name().c_str()));

			uint64_t base = game::base_address;
			uint64_t rva = reinterpret_cast<uint64_t>(rip_address) - base;
			line(utils::string::va("Exception RVA: 0x%llX (base: 0x%llX)", rva, base));

			line(utils::string::va("Main Module: %s[0x%llX]", main_module.get_name().c_str(), main_module.get_ptr()));
			line(utils::string::va("Thread ID: %d", GetCurrentThreadId()));

			if (exceptioninfo->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
			{
				line(utils::string::va("\r\nExtended Info: Attempted to %s 0x%012llX",
					exceptioninfo->ExceptionRecord->ExceptionInformation[0] == 1 ? "write to" : "read from",
					exceptioninfo->ExceptionRecord->ExceptionInformation[1]));
			}

			// after the access violation block
			//line("\r\n");
			//line("Hook Context:");
			//line(utils::string::va("  DB_ConvertOffsetToAlias_REAL caller: 0x%llX", db_convert_real_ctx.last_ret_addr));
			//line(utils::string::va("  DB_ConvertOffsetToAlias caller: 0x%llX", db_convert_ctx.last_ret_addr));
			//line(utils::string::va("  Load_Stream caller: 0x%llX (streamStart: %llu, size: %llu)",
		//		load_stream_ctx.last_ret_addr, load_stream_ctx.last_stream_start, load_stream_ctx.last_stream_size));

			line("\r\n");
			line(get_callstack_summary(exceptioninfo));
			line(get_script_frames(exceptioninfo));
			line(get_memory_registers(exceptioninfo));

			return info; //
		}

		void write_minidump(const LPEXCEPTION_POINTERS exceptioninfo)
		{
			const std::string crash_folder = utils::string::va("minidumps/crash-%s", get_timestamp().data());

			utils::io::create_directory(crash_folder);
			utils::io::write_file(crash_folder + "/crash.dmp", exception::create_minidump(exceptioninfo));
			utils::io::write_file(crash_folder + "/info.txt", generate_crash_info(exceptioninfo));
		}

		bool is_harmless_error(const LPEXCEPTION_POINTERS info)
		{
			const auto code = info->ExceptionRecord->ExceptionCode;
			return code == STATUS_INTEGER_OVERFLOW || code == STATUS_FLOAT_OVERFLOW || code == STATUS_SINGLE_STEP;
		}

		LONG WINAPI exception_filter(const LPEXCEPTION_POINTERS info)
		{
			if (is_harmless_error(info))
			{
				return EXCEPTION_CONTINUE_EXECUTION;
			}

			/*
			if (info->ExceptionRecord->ExceptionCode == 0x1338) // idk what this is but quak told me to do it
			{
				game::Com_Error(game::errorParm_t::ERR_DROP, "info->ExceptionRecord->ExceptionCode == 0x1338\n");
				return EXCEPTION_CONTINUE_EXECUTION; // should never reach here? maybe?
			}
			*/

			write_minidump(info);

			exception_data.code = info->ExceptionRecord->ExceptionCode;
			exception_data.address = info->ExceptionRecord->ExceptionAddress;
			info->ContextRecord->Rip = get_reset_state_stub();

			return EXCEPTION_CONTINUE_EXECUTION;
		}

		void WINAPI set_unhandled_exception_filter_stub(LPTOP_LEVEL_EXCEPTION_FILTER)
		{
			// Don't register anything here...
		}
	}

	class component final : public component_interface
	{
	public:
		component()
		{
			SetUnhandledExceptionFilter(exception_filter);
		}

		void post_load() override
		{
			const utils::nt::library ntdll("ntdll.dll");
			auto* set_filter = ntdll.get_proc<void(*)(LPTOP_LEVEL_EXCEPTION_FILTER)>("RtlSetUnhandledExceptionFilter");

			set_filter(exception_filter);
			utils::hook::jump(set_filter, set_unhandled_exception_filter_stub);
		}
	};
}

REGISTER_COMPONENT(exception::component)
