#include "ParamRegistry.h"

#include "Json.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
}

// Accepts a JSON string or a JSON number; numbers are kept in their compact
// textual form so that every metadata value stays a string in C++.
std::string field_string(const EuvJson& node, const std::string& field) {
    if (!node.is_object()) {
        return std::string();
    }
    const nlohmann::json& raw = node.raw();
    const auto found = raw.find(field);
    if (found == raw.end()) {
        return std::string();
    }
    if (found->is_string()) {
        return found->get<std::string>();
    }
    if (found->is_number()) {
        return found->dump();
    }
    return std::string();
}

}  // namespace

EuvParamRegistry& EuvParamRegistry::instance() {
    static EuvParamRegistry registry;
    return registry;
}

bool EuvParamRegistry::load(const std::string& json_path, std::string* error) {
    EuvJson root;
    if (!EuvJson::try_parse_file(json_path, root)) {
        set_error(error, "parameter table cannot be parsed: " + json_path);
        return false;
    }
    if (!root.raw().is_array()) {
        set_error(error, "parameter table must be a JSON array: " + json_path);
        return false;
    }

    std::vector<EuvParamMeta> loaded;
    loaded.reserve(root.raw().size());

    for (std::size_t index = 0; index < root.raw().size(); ++index) {
        const EuvJson entry(root.raw().at(index));
        const std::string position = "entry #" + std::to_string(index);

        EuvParamMeta meta;
        meta.key = field_string(entry, "key");
        meta.value = field_string(entry, "value");
        meta.unit = field_string(entry, "unit");
        meta.source = field_string(entry, "source");
        meta.fidelity_level = field_string(entry, "fidelity_level");
        meta.ref = field_string(entry, "ref");

        if (meta.key.empty() || meta.value.empty() || meta.unit.empty() ||
            meta.source.empty() || meta.fidelity_level.empty()) {
            set_error(error, "parameter table " + position +
                                 " misses a required field (key/value/unit/source/fidelity_level)");
            return false;
        }

        meta.warning_missing_ref =
            (meta.source == "assumption" && meta.ref.empty());
        loaded.push_back(std::move(meta));
    }

    params_.swap(loaded);
    set_error(error, std::string());
    return true;
}

bool EuvParamRegistry::get(const std::string& key, EuvParamMeta& out) const {
    for (const EuvParamMeta& meta : params_) {
        if (meta.key == key) {
            out = meta;
            return true;
        }
    }
    return false;
}

std::vector<EuvParamMeta> EuvParamRegistry::all() const {
    return params_;
}

std::string EuvParamRegistry::to_json() const {
    nlohmann::json result = nlohmann::json::array();
    for (const EuvParamMeta& meta : params_) {
        nlohmann::json item;
        item["key"] = meta.key;
        item["value"] = meta.value;
        item["unit"] = meta.unit;
        item["source"] = meta.source;
        item["fidelity_level"] = meta.fidelity_level;
        item["ref"] = meta.ref;
        item["warning_missing_ref"] = meta.warning_missing_ref;
        result.push_back(std::move(item));
    }
    return EuvJson(result).dump();
}
