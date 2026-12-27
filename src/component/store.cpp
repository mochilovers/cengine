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
		using vector_value = std::array<float, 3>;
		using stored_value = std::variant<int, float, std::string, vector_value>;

		struct value_store
		{
			std::map<std::string, stored_value> values;
			std::map<std::string, std::string> dvars;
		};

		std::map<std::string, value_store> stores;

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

				if (result.size() >= 32) // max name length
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
			return name ? &stores[*name] : nullptr;
		}

		const stored_value* param_value(game::scrContext_t* context)
		{
			const auto* target = param_store(context);
			const auto key = gsc_builtins::get_param_string(context, 1);
			if (!target || !key)
			{
				return nullptr;
			}

			const auto entry = target->values.find(*key);
			return entry == target->values.end() ? nullptr : &entry->second;
		}

		void push_string(game::scrContext_t* context, std::string value)
		{
			static std::string pushed;
			pushed = std::move(value);
			gsc_builtins::push_string(context, pushed.data());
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

		std::optional<stored_value> from_json(const nlohmann::json& node)
		{
			if (node.is_string())
			{
				return node.get<std::string>();
			}

			if (node.is_boolean())
			{
				return node.get<bool>() ? 1 : 0;
			}

			if (node.is_number_float())
			{
				return node.get<float>();
			}

			if (node.is_number())
			{
				return node.get<int>();
			}

			if (node.is_array() && node.size() == 3 &&
				std::all_of(node.begin(), node.end(), [](const nlohmann::json& entry) { return entry.is_number(); }))
			{
				return vector_value{ node[0].get<float>(), node[1].get<float>(), node[2].get<float>() };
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

			gsc_builtins::add_function("nengine_store_clear", [](game::scrContext_t* context)
			{
				if (auto* target = param_store(context))
				{
					target->values.clear();
					target->dvars.clear();
				}
			});

			gsc_builtins::add_function("nengine_store_set", [](game::scrContext_t* context)
			{
				auto* target = param_store(context);
				const auto key = gsc_builtins::get_param_string(context, 1);
				const auto* param = gsc_builtins::get_param(context, 2);

				if (!target || !key || key->empty() || !param)
				{
					return;
				}

				switch (gsc_builtins::get_type(*param))
				{
				case gsc_builtins::value_type::integer:
					target->values[*key] = param->u.intValue;
					break;
				case gsc_builtins::value_type::floating:
					target->values[*key] = param->u.floatValue;
					break;
				case gsc_builtins::value_type::string:
					target->values[*key] = gsc_builtins::get_param_string(context, 2).value_or(std::string());
					break;
				case gsc_builtins::value_type::vector:
					if (param->u.vectorValue)
					{
						vector_value vector{};
						std::memcpy(vector.data(), param->u.vectorValue, sizeof(vector));
						target->values[*key] = vector;
					}
					break;
				default:
					break;
				}
			});

			gsc_builtins::add_function("nengine_store_type", [](game::scrContext_t* context)
			{
				const auto* value = param_value(context);
				gsc_builtins::push_int(context, value ? static_cast<int>(value->index()) + 1 : 0);
			});

			gsc_builtins::add_function("nengine_store_get", [](game::scrContext_t* context)
			{
				const auto* value = param_value(context);

				if (const auto* number = std::get_if<float>(value))
				{
					gsc_builtins::push_float(context, *number);
				}
				else if (const auto* string = std::get_if<std::string>(value))
				{
					push_string(context, *string);
				}
				else
				{
					const auto* integer = std::get_if<int>(value);
					gsc_builtins::push_int(context, integer ? *integer : 0);
				}
			});

			gsc_builtins::add_function("nengine_store_component", [](game::scrContext_t* context)
			{
				const auto* vector = std::get_if<vector_value>(param_value(context));
				const auto index = gsc_builtins::get_param_int(context, 2).value_or(-1);

				gsc_builtins::push_float(context, vector && index >= 0 && index < 3 ? (*vector)[index] : 0.0f);
			});

			gsc_builtins::add_function("nengine_store_count", [](game::scrContext_t* context)
			{
				const auto* target = param_store(context);
				gsc_builtins::push_int(context, target ? static_cast<int>(target->values.size()) : 0);
			});

			gsc_builtins::add_function("nengine_store_key", [](game::scrContext_t* context)
			{
				const auto* target = param_store(context);
				const auto index = gsc_builtins::get_param_int(context, 1).value_or(-1);

				if (!target || index < 0 || static_cast<std::size_t>(index) >= target->values.size())
				{
					push_string(context, {});
					return;
				}

				push_string(context, std::next(target->values.begin(), index)->first);
			});

			gsc_builtins::add_function("nengine_store_set_dvar", [](game::scrContext_t* context)
			{
				auto* target = param_store(context);
				const auto name = gsc_builtins::get_param_string(context, 1);
				const auto value = gsc_builtins::get_param_string(context, 2);

				if (target && name && !name->empty() && value)
				{
					target->dvars[*name] = *value;
				}
			});

			gsc_builtins::add_function("nengine_store_dvar", [](game::scrContext_t* context)
			{
				const auto* target = param_store(context);
				const auto name = gsc_builtins::get_param_string(context, 1);

				if (!target || !name)
				{
					push_string(context, {});
					return;
				}

				const auto entry = target->dvars.find(*name);
				push_string(context, entry == target->dvars.end() ? std::string() : entry->second);
			});

			gsc_builtins::add_function("nengine_store_save", [](game::scrContext_t* context)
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
				doc["dvars"] = target.dvars;

				for (const auto& [key, value] : target.values)
				{
					doc["values"][key] = std::visit([](const auto& held) { return nlohmann::json(held); }, value);
				}

				utils::io::create_directory(store_dir(*store));
				gsc_builtins::push_int(context, utils::io::write_file(store_path(*store, *name), doc.dump(4)));
			});

			gsc_builtins::add_function("nengine_store_load", [](game::scrContext_t* context)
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
					if (auto value = from_json(node))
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
			});

			gsc_builtins::add_function("nengine_store_delete", [](game::scrContext_t* context)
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

				gsc_builtins::push_int(context, removed);
			});

			gsc_builtins::add_function("nengine_store_list_count", [](game::scrContext_t* context)
			{
				const auto store = param_name(context, 0);
				gsc_builtins::push_int(context, store ? static_cast<int>(list_entries(*store).size()) : 0);
			});

			gsc_builtins::add_function("nengine_store_list_name", [](game::scrContext_t* context)
			{
				const auto store = param_name(context, 0);
				const auto index = gsc_builtins::get_param_int(context, 1).value_or(-1);
				const auto names = store ? list_entries(*store) : std::vector<std::string>();

				const auto in_range = index >= 0 && static_cast<std::size_t>(index) < names.size();
				push_string(context, in_range ? names[index] : std::string());
			});

			gsc_builtins::add_function("nengine_store_set_default", [](game::scrContext_t* context)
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

				gsc_builtins::push_int(context, write_default(*store, name));
			});

			gsc_builtins::add_function("nengine_store_default", [](game::scrContext_t* context)
			{
				const auto store = param_name(context, 0);
				push_string(context, store ? read_default(*store) : std::string());
			});
		}
	};
}

REGISTER_COMPONENT(store::component)
