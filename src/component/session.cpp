#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "game/game.hpp"

#include "gsc_builtins.hpp"

#include <utils/io.hpp>

#include <nlohmann/json.hpp>

namespace session
{
	namespace
	{
		constexpr const char* sessions_dir = "neura/sessions";
		constexpr const char* index_file = "neura/sessions/index.json";
		constexpr std::size_t max_name_length = 32;

		enum value_type
		{
			type_none = 0,
			type_int = 1,
			type_float = 2,
			type_string = 3,
			type_vector = 4,
		};

		struct stored_value
		{
			value_type type;
			int int_value;
			float float_value;
			std::string string_value;
			float vector_value[3];
		};

		std::map<std::string, stored_value> store;
		std::map<std::string, std::string> dvars;
		std::string pushed_string;

		std::string sanitize(const std::string& name)
		{
			std::string result;
			for (const auto c : name)
			{
				const auto lower = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
				if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9') || lower == '_' || lower == '-')
				{
					result.push_back(lower);
				}

				if (result.size() >= max_name_length)
				{
					break;
				}
			}

			return result;
		}

		std::string session_path(const std::string& name)
		{
			return std::string(sessions_dir) + "/" + name + ".json";
		}

		std::optional<std::string> param_name(game::scrContext_t* context, const std::uint32_t index)
		{
			const auto raw = gsc_builtins::get_param_string(context, index);
			if (!raw)
			{
				return std::nullopt;
			}

			const auto name = sanitize(*raw);
			if (name.empty())
			{
				return std::nullopt;
			}

			return name;
		}

		nlohmann::json to_json(const stored_value& value)
		{
			switch (value.type)
			{
			case type_int:
				return value.int_value;
			case type_float:
				return value.float_value;
			case type_string:
				return value.string_value;
			case type_vector:
				return nlohmann::json::array({ value.vector_value[0], value.vector_value[1], value.vector_value[2] });
			default:
				return nullptr;
			}
		}

		std::optional<stored_value> from_json(const nlohmann::json& node)
		{
			stored_value value{};

			if (node.is_string())
			{
				value.type = type_string;
				value.string_value = node.get<std::string>();
				return value;
			}

			if (node.is_boolean())
			{
				value.type = type_int;
				value.int_value = node.get<bool>() ? 1 : 0;
				return value;
			}

			if (node.is_number_float())
			{
				value.type = type_float;
				value.float_value = node.get<float>();
				return value;
			}

			if (node.is_number_integer() || node.is_number_unsigned())
			{
				value.type = type_int;
				value.int_value = node.get<int>();
				return value;
			}

			if (node.is_array() && node.size() == 3)
			{
				for (std::size_t i = 0; i < 3; ++i)
				{
					if (!node[i].is_number())
					{
						return std::nullopt;
					}

					value.vector_value[i] = node[i].get<float>();
				}

				value.type = type_vector;
				return value;
			}

			return std::nullopt;
		}

		std::string read_default()
		{
			std::string data;
			if (!utils::io::read_file(index_file, &data))
			{
				return {};
			}

			const auto doc = nlohmann::json::parse(data, nullptr, false);
			if (doc.is_discarded() || !doc.contains("default") || !doc["default"].is_string())
			{
				return {};
			}

			return sanitize(doc["default"].get<std::string>());
		}

		bool write_default(const std::string& name)
		{
			nlohmann::json doc;
			doc["default"] = name;

			utils::io::create_directory(sessions_dir);
			return utils::io::write_file(index_file, doc.dump(4));
		}

		std::vector<std::string> list_sessions()
		{
			std::vector<std::string> names;
			for (const auto& entry : utils::io::list_files(sessions_dir))
			{
				if (entry.extension() != ".json")
				{
					continue;
				}

				const auto name = sanitize(entry.stem().string());
				if (!name.empty() && name != "index")
				{
					names.push_back(name);
				}
			}

			std::sort(names.begin(), names.end());
			return names;
		}

		void nengine_session_clear(game::scrContext_t* /*context*/)
		{
			store.clear();
			dvars.clear();
		}

		void nengine_session_set(game::scrContext_t* context)
		{
			const auto key = gsc_builtins::get_param_string(context, 0);
			const auto* param = gsc_builtins::get_param(context, 1);

			if (!key || key->empty() || !param)
			{
				return;
			}

			stored_value value{};
			switch (param->type)
			{
			case game::VAR_INTEGER:
				value.type = type_int;
				value.int_value = param->u.intValue;
				break;
			case game::VAR_FLOAT:
				value.type = type_float;
				value.float_value = param->u.floatValue;
				break;
			case game::VAR_STRING:
				value.type = type_string;
				value.string_value = gsc_builtins::get_param_string(context, 1).value_or(std::string());
				break;
			case game::VAR_VECTOR:
				if (!param->u.vectorValue)
				{
					return;
				}

				value.type = type_vector;
				std::memcpy(value.vector_value, param->u.vectorValue, sizeof(value.vector_value));
				break;
			default:
				return;
			}

			store[*key] = std::move(value);
		}

		void nengine_session_type(game::scrContext_t* context)
		{
			const auto key = gsc_builtins::get_param_string(context, 0);
			const auto entry = key ? store.find(*key) : store.end();

			gsc_builtins::push_int(context, entry == store.end() ? type_none : entry->second.type);
		}

		void nengine_session_get(game::scrContext_t* context)
		{
			const auto key = gsc_builtins::get_param_string(context, 0);
			const auto entry = key ? store.find(*key) : store.end();
			if (entry == store.end())
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			switch (entry->second.type)
			{
			case type_float:
				gsc_builtins::push_float(context, entry->second.float_value);
				break;
			case type_string:
				gsc_builtins::push_string(context, entry->second.string_value.data());
				break;
			default:
				gsc_builtins::push_int(context, entry->second.int_value);
				break;
			}
		}

		void nengine_session_component(game::scrContext_t* context)
		{
			const auto key = gsc_builtins::get_param_string(context, 0);
			const auto index = gsc_builtins::get_param_int(context, 1).value_or(-1);
			const auto entry = key ? store.find(*key) : store.end();

			if (entry == store.end() || entry->second.type != type_vector || index < 0 || index > 2)
			{
				gsc_builtins::push_float(context, 0.0f);
				return;
			}

			gsc_builtins::push_float(context, entry->second.vector_value[index]);
		}

		void nengine_session_count(game::scrContext_t* context)
		{
			gsc_builtins::push_int(context, static_cast<int>(store.size()));
		}

		void nengine_session_key(game::scrContext_t* context)
		{
			const auto index = gsc_builtins::get_param_int(context, 0).value_or(-1);
			if (index < 0 || static_cast<std::size_t>(index) >= store.size())
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			auto entry = store.begin();
			std::advance(entry, index);

			pushed_string = entry->first;
			gsc_builtins::push_string(context, pushed_string.data());
		}

		void nengine_session_save(game::scrContext_t* context)
		{
			const auto name = param_name(context, 0);
			if (!name)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			nlohmann::json doc;
			doc["version"] = 1;
			doc["values"] = nlohmann::json::object();
			doc["dvars"] = nlohmann::json::object();

			for (const auto& [key, value] : store)
			{
				const auto node = to_json(value);
				if (!node.is_null())
				{
					doc["values"][key] = node;
				}
			}

			for (const auto& [dvar, value] : dvars)
			{
				doc["dvars"][dvar] = value;
			}

			utils::io::create_directory(sessions_dir);
			const auto written = utils::io::write_file(session_path(*name), doc.dump(4));

			gsc_builtins::push_int(context, written ? 1 : 0);
		}

		void nengine_session_load(game::scrContext_t* context)
		{
			const auto name = param_name(context, 0);
			std::string data;
			if (!name || !utils::io::read_file(session_path(*name), &data))
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			const auto doc = nlohmann::json::parse(data, nullptr, false);
			if (doc.is_discarded() || !doc.contains("values") || !doc["values"].is_object())
			{
				printf("session: '%s' is malformed\n", name->data());
				gsc_builtins::push_int(context, 0);
				return;
			}

			store.clear();
			for (const auto& [key, node] : doc["values"].items())
			{
				auto value = from_json(node);
				if (value)
				{
					store[key] = std::move(*value);
				}
			}

			dvars.clear();
			if (doc.contains("dvars") && doc["dvars"].is_object())
			{
				for (const auto& [dvar, node] : doc["dvars"].items())
				{
					if (node.is_string())
					{
						dvars[dvar] = node.get<std::string>();
					}
				}
			}

			gsc_builtins::push_int(context, 1);
		}

		void nengine_session_delete(game::scrContext_t* context)
		{
			const auto name = param_name(context, 0);
			if (!name)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			const auto removed = utils::io::remove_file(session_path(*name));
			if (removed && read_default() == *name)
			{
				write_default({});
			}

			gsc_builtins::push_int(context, removed ? 1 : 0);
		}

		void nengine_session_list_count(game::scrContext_t* context)
		{
			gsc_builtins::push_int(context, static_cast<int>(list_sessions().size()));
		}

		void nengine_session_list_name(game::scrContext_t* context)
		{
			const auto index = gsc_builtins::get_param_int(context, 0).value_or(-1);
			const auto names = list_sessions();

			if (index < 0 || static_cast<std::size_t>(index) >= names.size())
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			pushed_string = names[index];
			gsc_builtins::push_string(context, pushed_string.data());
		}

		void nengine_session_set_dvar(game::scrContext_t* context)
		{
			const auto name = gsc_builtins::get_param_string(context, 0);
			const auto value = gsc_builtins::get_param_string(context, 1);

			if (!name || name->empty() || !value)
			{
				return;
			}

			dvars[*name] = *value;
		}

		void nengine_session_dvar(game::scrContext_t* context)
		{
			const auto name = gsc_builtins::get_param_string(context, 0);
			const auto entry = name ? dvars.find(*name) : dvars.end();

			if (entry == dvars.end())
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			pushed_string = entry->second;
			gsc_builtins::push_string(context, pushed_string.data());
		}

		void nengine_session_set_default(game::scrContext_t* context)
		{
			const auto raw = gsc_builtins::get_param_string(context, 0);
			if (!raw)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			const auto name = sanitize(*raw);
			if (!name.empty() && !utils::io::file_exists(session_path(name)))
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			gsc_builtins::push_int(context, write_default(name) ? 1 : 0);
		}

		void nengine_session_default(game::scrContext_t* context)
		{
			pushed_string = read_default();
			gsc_builtins::push_string(context, pushed_string.data());
		}
	}

	class component final : public component_interface
	{
	public:
		void post_unpack() override
		{
			if (!game::Scr_GetString || !game::Scr_AddInt || !game::Scr_AddFloat || !game::Scr_AddString)
			{
				return;
			}

			gsc_builtins::add_function("nengine_session_clear", nengine_session_clear);
			gsc_builtins::add_function("nengine_session_set", nengine_session_set);
			gsc_builtins::add_function("nengine_session_type", nengine_session_type);
			gsc_builtins::add_function("nengine_session_get", nengine_session_get);
			gsc_builtins::add_function("nengine_session_component", nengine_session_component);
			gsc_builtins::add_function("nengine_session_count", nengine_session_count);
			gsc_builtins::add_function("nengine_session_key", nengine_session_key);
			gsc_builtins::add_function("nengine_session_save", nengine_session_save);
			gsc_builtins::add_function("nengine_session_load", nengine_session_load);
			gsc_builtins::add_function("nengine_session_delete", nengine_session_delete);
			gsc_builtins::add_function("nengine_session_list_count", nengine_session_list_count);
			gsc_builtins::add_function("nengine_session_list_name", nengine_session_list_name);
			gsc_builtins::add_function("nengine_session_set_dvar", nengine_session_set_dvar);
			gsc_builtins::add_function("nengine_session_dvar", nengine_session_dvar);
			gsc_builtins::add_function("nengine_session_set_default", nengine_session_set_default);
			gsc_builtins::add_function("nengine_session_default", nengine_session_default);
		}
	};
}

REGISTER_COMPONENT(session::component)
