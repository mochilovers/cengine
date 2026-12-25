#include <std_include.hpp>
#include "loader/component_loader.hpp"

#include "game/game.hpp"

#include "gsc_builtins.hpp"

#include <utils/io.hpp>

#include <nlohmann/json.hpp>

namespace store
{
	namespace
	{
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

		struct value_store
		{
			std::map<std::string, stored_value> values;
			std::map<std::string, std::string> dvars;
		};

		std::map<std::string, value_store> stores;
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

		value_store* param_store(game::scrContext_t* context)
		{
			const auto name = param_name(context, 0);
			if (!name)
			{
				return nullptr;
			}

			return &stores[*name];
		}

		std::string find_store_root()
		{
			const auto kronos = (utils::nt::library{}.get_folder() / "kronos").generic_string();
			return utils::io::directory_exists(kronos) ? kronos : "neura";
		}

		std::string store_dir(const std::string& store)
		{
			static const auto root = find_store_root();
			return root + "/" + store;
		}

		std::string store_path(const std::string& store, const std::string& name)
		{
			return store_dir(store) + "/" + name + ".json";
		}

		std::string index_path(const std::string& store)
		{
			return store_dir(store) + "/index.json";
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

		std::string read_default(const std::string& store)
		{
			std::string data;
			if (!utils::io::read_file(index_path(store), &data))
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

		bool write_default(const std::string& store, const std::string& name)
		{
			nlohmann::json doc;
			doc["default"] = name;

			utils::io::create_directory(store_dir(store));
			return utils::io::write_file(index_path(store), doc.dump(4));
		}

		std::vector<std::string> list_entries(const std::string& store)
		{
			std::vector<std::string> names;
			for (const auto& entry : utils::io::list_files(store_dir(store)))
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

		void nengine_store_clear(game::scrContext_t* context)
		{
			auto* target = param_store(context);
			if (!target)
			{
				return;
			}

			target->values.clear();
			target->dvars.clear();
		}

		void nengine_store_set(game::scrContext_t* context)
		{
			auto* target = param_store(context);
			const auto key = gsc_builtins::get_param_string(context, 1);
			const auto* param = gsc_builtins::get_param(context, 2);

			if (!target || !key || key->empty() || !param)
			{
				return;
			}

			stored_value value{};
			switch (gsc_builtins::get_type(*param))
			{
			case gsc_builtins::value_type::integer:
				value.type = type_int;
				value.int_value = param->u.intValue;
				break;
			case gsc_builtins::value_type::floating:
				value.type = type_float;
				value.float_value = param->u.floatValue;
				break;
			case gsc_builtins::value_type::string:
				value.type = type_string;
				value.string_value = gsc_builtins::get_param_string(context, 2).value_or(std::string());
				break;
			case gsc_builtins::value_type::vector:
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

			target->values[*key] = std::move(value);
		}

		void nengine_store_type(game::scrContext_t* context)
		{
			auto* target = param_store(context);
			const auto key = gsc_builtins::get_param_string(context, 1);

			if (!target || !key)
			{
				gsc_builtins::push_int(context, type_none);
				return;
			}

			const auto entry = target->values.find(*key);
			gsc_builtins::push_int(context, entry == target->values.end() ? type_none : entry->second.type);
		}

		void nengine_store_get(game::scrContext_t* context)
		{
			auto* target = param_store(context);
			const auto key = gsc_builtins::get_param_string(context, 1);

			if (!target || !key)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			const auto entry = target->values.find(*key);
			if (entry == target->values.end())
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
				pushed_string = entry->second.string_value;
				gsc_builtins::push_string(context, pushed_string.data());
				break;
			default:
				gsc_builtins::push_int(context, entry->second.int_value);
				break;
			}
		}

		void nengine_store_component(game::scrContext_t* context)
		{
			auto* target = param_store(context);
			const auto key = gsc_builtins::get_param_string(context, 1);
			const auto index = gsc_builtins::get_param_int(context, 2).value_or(-1);

			if (!target || !key || index < 0 || index > 2)
			{
				gsc_builtins::push_float(context, 0.0f);
				return;
			}

			const auto entry = target->values.find(*key);
			if (entry == target->values.end() || entry->second.type != type_vector)
			{
				gsc_builtins::push_float(context, 0.0f);
				return;
			}

			gsc_builtins::push_float(context, entry->second.vector_value[index]);
		}

		void nengine_store_count(game::scrContext_t* context)
		{
			auto* target = param_store(context);
			gsc_builtins::push_int(context, target ? static_cast<int>(target->values.size()) : 0);
		}

		void nengine_store_key(game::scrContext_t* context)
		{
			auto* target = param_store(context);
			const auto index = gsc_builtins::get_param_int(context, 1).value_or(-1);

			if (!target || index < 0 || static_cast<std::size_t>(index) >= target->values.size())
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			auto entry = target->values.begin();
			std::advance(entry, index);

			pushed_string = entry->first;
			gsc_builtins::push_string(context, pushed_string.data());
		}

		void nengine_store_set_dvar(game::scrContext_t* context)
		{
			auto* target = param_store(context);
			const auto name = gsc_builtins::get_param_string(context, 1);
			const auto value = gsc_builtins::get_param_string(context, 2);

			if (!target || !name || name->empty() || !value)
			{
				return;
			}

			target->dvars[*name] = *value;
		}

		void nengine_store_dvar(game::scrContext_t* context)
		{
			auto* target = param_store(context);
			const auto name = gsc_builtins::get_param_string(context, 1);

			if (!target || !name)
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			const auto entry = target->dvars.find(*name);
			if (entry == target->dvars.end())
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			pushed_string = entry->second;
			gsc_builtins::push_string(context, pushed_string.data());
		}

		void nengine_store_save(game::scrContext_t* context)
		{
			const auto store = param_name(context, 0);
			const auto name = param_name(context, 1);

			if (!store || !name)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			const auto& target = stores[*store];

			nlohmann::json doc;
			doc["version"] = 1;
			doc["values"] = nlohmann::json::object();
			doc["dvars"] = nlohmann::json::object();

			for (const auto& [key, value] : target.values)
			{
				const auto node = to_json(value);
				if (!node.is_null())
				{
					doc["values"][key] = node;
				}
			}

			for (const auto& [dvar, value] : target.dvars)
			{
				doc["dvars"][dvar] = value;
			}

			utils::io::create_directory(store_dir(*store));
			const auto written = utils::io::write_file(store_path(*store, *name), doc.dump(4));

			gsc_builtins::push_int(context, written ? 1 : 0);
		}

		void nengine_store_load(game::scrContext_t* context)
		{
			const auto store = param_name(context, 0);
			const auto name = param_name(context, 1);

			std::string data;
			if (!store || !name || !utils::io::read_file(store_path(*store, *name), &data))
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			const auto doc = nlohmann::json::parse(data, nullptr, false);
			if (doc.is_discarded() || !doc.contains("values") || !doc["values"].is_object())
			{
				printf("store: '%s/%s' is malformed\n", store->data(), name->data());
				gsc_builtins::push_int(context, 0);
				return;
			}

			auto& target = stores[*store];

			target.values.clear();
			for (const auto& [key, node] : doc["values"].items())
			{
				auto value = from_json(node);
				if (value)
				{
					target.values[key] = std::move(*value);
				}
			}

			target.dvars.clear();
			if (doc.contains("dvars") && doc["dvars"].is_object())
			{
				for (const auto& [dvar, node] : doc["dvars"].items())
				{
					if (node.is_string())
					{
						target.dvars[dvar] = node.get<std::string>();
					}
				}
			}

			gsc_builtins::push_int(context, 1);
		}

		void nengine_store_delete(game::scrContext_t* context)
		{
			const auto store = param_name(context, 0);
			const auto name = param_name(context, 1);

			if (!store || !name)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			const auto removed = utils::io::remove_file(store_path(*store, *name));
			if (removed && read_default(*store) == *name)
			{
				write_default(*store, {});
			}

			gsc_builtins::push_int(context, removed ? 1 : 0);
		}

		void nengine_store_list_count(game::scrContext_t* context)
		{
			const auto store = param_name(context, 0);
			gsc_builtins::push_int(context, store ? static_cast<int>(list_entries(*store).size()) : 0);
		}

		void nengine_store_list_name(game::scrContext_t* context)
		{
			const auto store = param_name(context, 0);
			const auto index = gsc_builtins::get_param_int(context, 1).value_or(-1);

			if (!store || index < 0)
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			const auto names = list_entries(*store);
			if (static_cast<std::size_t>(index) >= names.size())
			{
				gsc_builtins::push_string(context, "");
				return;
			}

			pushed_string = names[index];
			gsc_builtins::push_string(context, pushed_string.data());
		}

		void nengine_store_set_default(game::scrContext_t* context)
		{
			const auto store = param_name(context, 0);
			const auto raw = gsc_builtins::get_param_string(context, 1);

			if (!store || !raw)
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			const auto name = sanitize(*raw);
			if (!name.empty() && !utils::io::file_exists(store_path(*store, name)))
			{
				gsc_builtins::push_int(context, 0);
				return;
			}

			gsc_builtins::push_int(context, write_default(*store, name) ? 1 : 0);
		}

		void nengine_store_default(game::scrContext_t* context)
		{
			const auto store = param_name(context, 0);

			pushed_string = store ? read_default(*store) : std::string();
			gsc_builtins::push_string(context, pushed_string.data());
		}
	}

	class component final : public component_interface
	{
	public:
		void post_unpack() override
		{
			if (!gsc_builtins::can_read_strings() || !game::Scr_AddInt || !game::Scr_AddFloat || !game::Scr_AddString)
			{
				return;
			}

			gsc_builtins::add_function("nengine_store_clear", nengine_store_clear);
			gsc_builtins::add_function("nengine_store_set", nengine_store_set);
			gsc_builtins::add_function("nengine_store_type", nengine_store_type);
			gsc_builtins::add_function("nengine_store_get", nengine_store_get);
			gsc_builtins::add_function("nengine_store_component", nengine_store_component);
			gsc_builtins::add_function("nengine_store_count", nengine_store_count);
			gsc_builtins::add_function("nengine_store_key", nengine_store_key);
			gsc_builtins::add_function("nengine_store_set_dvar", nengine_store_set_dvar);
			gsc_builtins::add_function("nengine_store_dvar", nengine_store_dvar);
			gsc_builtins::add_function("nengine_store_save", nengine_store_save);
			gsc_builtins::add_function("nengine_store_load", nengine_store_load);
			gsc_builtins::add_function("nengine_store_delete", nengine_store_delete);
			gsc_builtins::add_function("nengine_store_list_count", nengine_store_list_count);
			gsc_builtins::add_function("nengine_store_list_name", nengine_store_list_name);
			gsc_builtins::add_function("nengine_store_set_default", nengine_store_set_default);
			gsc_builtins::add_function("nengine_store_default", nengine_store_default);
		}
	};
}

REGISTER_COMPONENT(store::component)
