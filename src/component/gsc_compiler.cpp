#include <std_include.hpp>

#include "gsc_compiler.hpp"

#include <utils/io.hpp>
#include <utils/nt.hpp>

namespace gsc_compiler
{
	std::filesystem::file_time_type build_time()
	{
		static const auto time = []
		{
			const auto self = utils::nt::library::get_by_address(reinterpret_cast<void*>(&build_time));
			std::error_code ec;
			return std::filesystem::last_write_time(self.get_path(), ec);
		}();

		return time;
	}

	result compile(const target& target, const std::filesystem::path& source, const std::string& name)
	{
		std::string text;
		if (!utils::io::read_file(source.string(), &text))
		{
			return { {}, std::format("cannot read {}", source.string()) };
		}

		cinnabar::options options;
		if (target.define)
		{
			options.defines.push_back({ target.define });
		}

		const auto read_include = [&](const std::string_view include)
		{
			std::string data;
			return utils::io::read_file((source.parent_path() / include).string(), &data)
				? cinnabar::include::source(std::move(data))
				: cinnabar::include::missing();
		};

		try
		{
			const auto script = cinnabar::context(target.game).compile(text, name, options, read_include);
			const auto bytecode = script.bytecode();
			return { std::string(reinterpret_cast<const char*>(bytecode.data()), bytecode.size()), {} };
		}
		catch (const cinnabar::error& e)
		{
			return { {}, std::format("{}:{}:{}: {}", source.filename().string(), e.line(), e.col(), e.what()) };
		}
	}
}
