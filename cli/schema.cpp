#include "schema.hpp"

#include <algorithm>

#include "schema_data.hpp"

namespace rank241::cli {
namespace {

bool matches_type(const Json& value, std::string_view type) {
    if (type == "null") return value.is_null();
    if (type == "boolean") return value.is_boolean();
    if (type == "integer") return value.is_number_integer();
    if (type == "number") return value.is_number();
    if (type == "string") return value.is_string();
    if (type == "array") return value.is_array();
    if (type == "object") return value.is_object();
    throw std::logic_error("Unsupported type in embedded schema");
}

void validate(const Json& value, const Json& schema, const Json& root, const std::string& path) {
    const auto fail = [&] { throw Failure("invalid_schema", "Schema validation failed at " + path, 4); };
    if (const auto ref = schema.find("$ref"); ref != schema.end()) {
        const auto& text = ref->get_ref<const std::string&>();
        validate(value, root.at(Json::json_pointer(text.substr(1))), root, path);
    }
    if (const auto type = schema.find("type"); type != schema.end()) {
        const bool match = type->is_array() ? std::ranges::any_of(*type, [&](const Json& candidate) {
            return matches_type(value, candidate.get_ref<const std::string&>());
        }) : matches_type(value, type->get_ref<const std::string&>());
        if (!match) fail();
    }
    if (schema.contains("const") && value != schema.at("const")) fail();
    if (const auto values = schema.find("enum"); values != schema.end() &&
        std::ranges::find(*values, value) == values->end()) fail();
    if (value.is_number() &&
        ((schema.contains("minimum") && value < schema.at("minimum")) ||
         (schema.contains("maximum") && value > schema.at("maximum")))) fail();
    if (value.is_string()) {
        const auto& text = value.get_ref<const std::string&>();
        const auto characters = std::ranges::count_if(text, [](char ch) {
            return (static_cast<unsigned char>(ch) & 0xc0) != 0x80;
        });
        if ((schema.contains("minLength") && characters < schema.at("minLength").get<std::ptrdiff_t>()) ||
            (schema.contains("maxLength") && characters > schema.at("maxLength").get<std::ptrdiff_t>())) fail();
    }
    if (value.is_array()) {
        if ((schema.contains("minItems") && value.size() < schema.at("minItems").get<std::size_t>()) ||
            (schema.contains("maxItems") && value.size() > schema.at("maxItems").get<std::size_t>())) fail();
        if (const auto items = schema.find("items"); items != schema.end()) {
            for (std::size_t i = 0; i < value.size(); ++i) {
                validate(value[i], *items, root, path + "/" + std::to_string(i));
            }
        }
    }
    if (value.is_object()) {
        if (const auto required = schema.find("required"); required != schema.end()) {
            for (const auto& field : *required) {
                if (!value.contains(field.get_ref<const std::string&>())) fail();
            }
        }
        if (const auto properties = schema.find("properties"); properties != schema.end()) {
            for (const auto& [field, spec] : properties->items()) {
                const auto entry = value.find(field);
                if (entry != value.end()) validate(*entry, spec, root, path + "/" + field);
            }
        }
    }
}

} // namespace

void validate_case(const Json& value) {
    static const auto schema = Json::parse(case_schema);
    validate(value, schema, schema, "case");
}

void validate_event(const Json& value) {
    static const auto schema = Json::parse(event_schema);
    validate(value, schema, schema, "event");
}

} // namespace rank241::cli
