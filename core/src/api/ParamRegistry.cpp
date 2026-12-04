#include "ParamRegistry.h"

#include "Json.h"

#include <nlohmann/json.hpp>

#include <cmath>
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

// 去掉数字字符串首尾空白，便于 " 1.0 " 与 JSON number 1.0 等价处理。
std::string trim_ascii(const std::string& text) {
    const std::string spaces = " \t\n\r\f\v";
    const std::size_t begin = text.find_first_not_of(spaces);
    if (begin == std::string::npos) {
        return std::string();
    }
    const std::size_t end = text.find_last_not_of(spaces);
    return text.substr(begin, end - begin + 1);
}

// bounds 的端点只接受 JSON number 或数字字符串，且必须是有限值。
bool parse_bound_number(const nlohmann::json& node, double& out) {
    if (node.is_number()) {
        const double value = node.get<double>();
        if (!std::isfinite(value)) {
            return false;
        }
        out = value;
        return true;
    }
    if (!node.is_string()) {
        return false;
    }
    const std::string text = trim_ascii(node.get<std::string>());
    if (text.empty()) {
        return false;
    }
    try {
        std::size_t used = 0;
        const double value = std::stod(text, &used);
        if (used != text.size() || !std::isfinite(value)) {
            return false;
        }
        out = value;
        return true;
    } catch (...) {
        return false;
    }
}

// 解析 [min, max] 或 {"min": ..., "max": ...}；失败时整表加载失败。
bool parse_bounds(const nlohmann::json& node, const std::string& position,
                  double& lower, double& upper, bool& has_bounds,
                  std::string* error) {
    const nlohmann::json* min_node = nullptr;
    const nlohmann::json* max_node = nullptr;

    if (node.is_array()) {
        if (node.size() != 2) {
            set_error(error, "parameter table " + position +
                                 " bounds array must have exactly two elements");
            return false;
        }
        min_node = &node.at(0);
        max_node = &node.at(1);
    } else if (node.is_object()) {
        const auto min_found = node.find("min");
        const auto max_found = node.find("max");
        if (min_found == node.end() || max_found == node.end()) {
            set_error(error, "parameter table " + position +
                                 " bounds object must contain min and max");
            return false;
        }
        min_node = &(*min_found);
        max_node = &(*max_found);
    } else {
        set_error(error, "parameter table " + position +
                             " bounds must be [min,max] or {\"min\":...,\"max\":...}");
        return false;
    }

    if (!parse_bound_number(*min_node, lower) ||
        !parse_bound_number(*max_node, upper)) {
        set_error(error, "parameter table " + position +
                             " bounds endpoints must be finite numbers or numeric strings");
        return false;
    }
    if (!(lower < upper)) {
        set_error(error, "parameter table " + position +
                             " bounds must satisfy min < max");
        return false;
    }

    has_bounds = true;
    return true;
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

        // fit_flag 可缺省；一旦出现必须是 JSON bool，避免把 "true" 当作真值。
        const auto fit_found = entry.raw().find("fit_flag");
        if (fit_found != entry.raw().end()) {
            if (!fit_found->is_boolean()) {
                set_error(error, "parameter table " + position +
                                     " fit_flag must be a JSON bool");
                return false;
            }
            meta.fit_flag = fit_found->get<bool>();
        }

        // bounds 可缺省；解析成功后才允许写入临时项，失败保持原注册表不变。
        const auto bounds_found = entry.raw().find("bounds");
        if (bounds_found != entry.raw().end() &&
            !parse_bounds(*bounds_found, position, meta.bound_min,
                          meta.bound_max, meta.has_bounds, error)) {
            return false;
        }
        if (meta.fit_flag && !meta.has_bounds) {
            set_error(error, "parameter table " + position +
                                 " has fit_flag=true but no bounds");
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

std::vector<std::string> EuvParamRegistry::fittable_keys() const {
    std::vector<std::string> keys;
    for (const EuvParamMeta& meta : params_) {
        if (meta.fit_flag) {
            keys.push_back(meta.key);
        }
    }
    return keys;
}

bool EuvParamRegistry::validate_fit_value(const std::string& key, double value,
                                          std::string* error) const {
    EuvParamMeta meta;
    if (!get(key, meta)) {
        set_error(error, "parameter " + key + " does not exist");
        return false;
    }
    if (!meta.fit_flag) {
        set_error(error, "parameter " + key + " is not marked fittable");
        return false;
    }
    if (!std::isfinite(value)) {
        set_error(error, "fit value for parameter " + key + " is not finite");
        return false;
    }
    if (!meta.has_bounds) {
        set_error(error, "parameter " + key + " has no bounds");
        return false;
    }
    if (value < meta.bound_min || value > meta.bound_max) {
        set_error(error, "fit value for parameter " + key + " (" +
                             std::to_string(value) + ") is outside bounds [" +
                             std::to_string(meta.bound_min) + ", " +
                             std::to_string(meta.bound_max) + "]");
        return false;
    }
    set_error(error, std::string());
    return true;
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
        item["fit_flag"] = meta.fit_flag;
        if (meta.has_bounds) {
            item["bounds"] = nlohmann::json::object({
                {"min", meta.bound_min},
                {"max", meta.bound_max}
            });
        } else {
            item["bounds"] = nullptr;
        }
        result.push_back(std::move(item));
    }
    return EuvJson(result).dump();
}
