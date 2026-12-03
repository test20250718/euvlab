#pragma once

/*
 * PR0-05: parameter metadata registry.
 *
 * Every parameter carries the frozen five-field metadata contract
 * (value / unit / source / fidelity_level / ref) plus a warning flag for
 * assumption entries that have no reference. This is C++-internal only;
 * the frozen C ABI is untouched by this card.
 */

#include <string>
#include <vector>

struct EuvParamMeta {
    std::string key;
    std::string value;
    std::string unit;
    std::string source;
    std::string fidelity_level;
    std::string ref;
    bool warning_missing_ref = false;
};

class EuvParamRegistry {
public:
    static EuvParamRegistry& instance();

    // Loads a JSON array of parameter objects. On failure returns false,
    // leaves the current registry contents unchanged, and writes a message
    // into error when error is not null.
    bool load(const std::string& json_path, std::string* error);

    bool get(const std::string& key, EuvParamMeta& out) const;
    std::vector<EuvParamMeta> all() const;

    // Compact JSON array; each object contains all seven fields.
    std::string to_json() const;

    EuvParamRegistry(const EuvParamRegistry&) = delete;
    EuvParamRegistry& operator=(const EuvParamRegistry&) = delete;

private:
    EuvParamRegistry() = default;

    std::vector<EuvParamMeta> params_;
};
