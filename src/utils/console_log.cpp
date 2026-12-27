#include <std_include.hpp>
#include "console_log.hpp"

#include "component/game_console.hpp"

#include <share.h>

namespace utils::console_log
{
	namespace
	{
		constexpr auto path = "neura/console.log";
		constexpr auto previous_path = "neura/console.previous.log";

		std::mutex& get_mutex()
		{
			static std::mutex mutex;
			return mutex;
		}

		FILE* open_file()
		{
			static FILE* file{};
			if (!file)
			{
				std::error_code ec;
				std::filesystem::rename(path, previous_path, ec);
				file = _fsopen(path, "w", _SH_DENYWR);
			}

			return file;
		}

		std::string add_timestamps(const std::string& text)
		{
			static auto line_start = true;

			SYSTEMTIME time{};
			GetLocalTime(&time);
			const auto stamp = std::format("[{:02}:{:02}:{:02}.{:03}] ", time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);

			std::string result;
			for (const auto c : text)
			{
				if (line_start)
				{
					result += stamp;
				}

				result += c;
				line_start = c == '\n';
			}

			return result;
		}

		void write_file(const std::string& text)
		{
			static std::string pending;

			std::lock_guard lock(get_mutex());
			pending += add_timestamps(text);
			if (auto* file = open_file())
			{
				fwrite(pending.data(), 1, pending.size(), file);
				fflush(file);
				pending.clear();
			}
		}
	}

	int print(const char* format, ...)
	{
		va_list args;
		va_start(args, format);
		va_list size_args;
		va_copy(size_args, args);
		const auto size = std::vsnprintf(nullptr, 0, format, size_args);
		va_end(size_args);

		if (size > 0)
		{
			std::string text(size, '\0');
			std::vsnprintf(text.data(), text.size() + 1, format, args);
			fwrite(text.data(), 1, text.size(), stdout);
			write_file(text);
			game_console::print(text);
		}

		va_end(args);
		return size;
	}
}
