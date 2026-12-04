#include "ParamRegistry.h"

#include "Json.h"

#include <cstddef>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <system_error>
#include <vector>

namespace {

int g_failures = 0;

void check(bool ok, const std::string& description) {
    if (!ok) {
        std::cerr << "FAIL: " << description << '\n';
        ++g_failures;
    }
}

struct FitExpectation {
    const char* key;
    double min;
    double max;
};

bool parse_double(const std::string& text, double& out) {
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

bool same_registry(const std::vector<EuvParamMeta>& left,
                   const std::vector<EuvParamMeta>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (left[i].key != right[i].key || left[i].value != right[i].value ||
            left[i].unit != right[i].unit || left[i].source != right[i].source ||
            left[i].fidelity_level != right[i].fidelity_level ||
            left[i].ref != right[i].ref ||
            left[i].warning_missing_ref != right[i].warning_missing_ref ||
            left[i].fit_flag != right[i].fit_flag ||
            left[i].bound_min != right[i].bound_min ||
            left[i].bound_max != right[i].bound_max ||
            left[i].has_bounds != right[i].has_bounds) {
            return false;
        }
    }
    return true;
}

bool write_temp_json(const std::filesystem::path& path,
                     const std::string& text) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        return false;
    }
    stream << text;
    stream.flush();
    return stream.good();
}

void expect_bad_load(EuvParamRegistry& registry, const char* file_name,
                     const std::string& text,
                     const std::vector<EuvParamMeta>& baseline,
                     const std::string& description) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / file_name;
    check(write_temp_json(path, text), description + ": temp file written");
    std::string error;
    check(!registry.load(path.string(), &error),
          description + ": load returns false");
    check(!error.empty(), description + ": load writes a non-empty error");
    check(same_registry(registry.all(), baseline),
          description + ": failed load keeps registry unchanged");
    std::error_code remove_error;
    std::filesystem::remove(path, remove_error);
}

}  // namespace

int main(int argc, char** argv) {
    EuvParamRegistry& registry = EuvParamRegistry::instance();

    std::vector<std::string> paths;
    if (argc > 1) {
        paths.push_back(argv[1]);
    }
    paths.push_back("data/examples/params_v0.1.json");
    paths.push_back("../data/examples/params_v0.1.json");
    paths.push_back("../../data/examples/params_v0.1.json");
    paths.push_back("E:/my-works/euvlab/data/examples/params_v0.1.json");

    bool loaded = false;
    std::string success_error;
    for (const std::string& path : paths) {
        std::string error;
        if (registry.load(path, &error)) {
            loaded = true;
            success_error = error;
            break;
        }
    }
    check(loaded, "load of params_v0.1.json succeeds");
    check(success_error.empty(), "successful load leaves error empty");
    if (!loaded) {
        std::cerr << "ALL TESTS FAILED (parameter table not loaded)\n";
        return 1;
    }

    EuvParamMeta meta;
    check(registry.get("source.wavelength", meta), "get hits an existing key");
    check(meta.key == "source.wavelength" && meta.value == "13.5" &&
              meta.unit == "nm" && meta.source == "literature" &&
              meta.fidelity_level == "teaching_v0.1" && !meta.ref.empty(),
          "get returns the full five-field metadata plus ref");

    EuvParamMeta missing;
    missing.key = "sentinel";
    check(!registry.get("no.such.key", missing), "get misses an unknown key");
    check(missing.key == "sentinel", "get miss leaves the output untouched");

    const std::vector<EuvParamMeta> items = registry.all();
    check(items.size() >= 8, "example table has at least 8 parameters");

    bool found_missing_ref = false;
    bool found_assumption_with_ref = false;
    bool found_literature = false;
    for (const EuvParamMeta& item : items) {
        check(!item.key.empty() && !item.value.empty() && !item.unit.empty() &&
                  !item.source.empty() && !item.fidelity_level.empty(),
              "five required fields are non-empty for key=" + item.key);

        if (item.key == "resist.peb.diffusion_nm") {
            found_missing_ref = true;
            check(item.source == "assumption" && item.ref.empty() &&
                      item.warning_missing_ref,
                  "assumption without ref carries warning_missing_ref=true");
        }
        if (item.key == "source.dose") {
            found_assumption_with_ref = true;
            check(item.source == "assumption" && !item.ref.empty() &&
                      !item.warning_missing_ref,
                  "assumption with ref has no warning");
        }
        if (item.key == "source.wavelength") {
            found_literature = true;
            check(!item.warning_missing_ref, "literature entry has no warning");
        }
    }
    check(found_missing_ref && found_assumption_with_ref && found_literature,
          "all three source/ref cases are present in the table");

    const std::string dumped = registry.to_json();
    EuvJson reparsed;
    check(EuvJson::try_parse(dumped, reparsed), "to_json output is parseable by EuvJson");
    check(reparsed.raw().is_array() && reparsed.raw().size() == items.size(),
          "to_json output is an array with one object per parameter");
    if (reparsed.raw().is_array()) {
        for (std::size_t i = 0; i < reparsed.raw().size(); ++i) {
            const EuvJson item(reparsed.raw().at(i));
            check(item.has("key") && item.has("value") && item.has("unit") &&
                      item.has("source") && item.has("fidelity_level") &&
                      item.has("ref") && item.has("warning_missing_ref") &&
                      item.has("fit_flag") && item.has("bounds"),
                  "serialized object contains all nine fields");
            if (i < items.size()) {
                check(item.get_string("key") == items[i].key &&
                          item.get_string("value") == items[i].value &&
                          item.get_string("unit") == items[i].unit &&
                          item.get_string("source") == items[i].source &&
                          item.get_string("fidelity_level") ==
                              items[i].fidelity_level &&
                          item.get_string("ref") == items[i].ref &&
                          item.get_bool("warning_missing_ref") ==
                              items[i].warning_missing_ref,
                      "serialized fields match registry contents");
                if (item.has("fit_flag") && item.has("bounds")) {
                    const nlohmann::json& flag = item.raw().at("fit_flag");
                    check(flag.is_boolean() &&
                              item.get_bool("fit_flag") == items[i].fit_flag,
                          "serialized fit_flag is a bool matching the registry");
                    const nlohmann::json& bounds = item.raw().at("bounds");
                    if (items[i].fit_flag) {
                        check(items[i].has_bounds && bounds.is_object() &&
                                  bounds.at("min").is_number() &&
                                  bounds.at("max").is_number(),
                              "fittable serialized bounds is a numeric object");
                        if (items[i].has_bounds && bounds.is_object() &&
                            bounds.at("min").is_number() &&
                            bounds.at("max").is_number()) {
                            check(bounds.at("min").get<double>() ==
                                      items[i].bound_min &&
                                      bounds.at("max").get<double>() ==
                                          items[i].bound_max,
                                  "serialized bounds min/max match the registry");
                        }
                    } else {
                        check(!items[i].has_bounds && bounds.is_null(),
                              "non-fittable serialized bounds is null");
                    }
                }
            }
        }
    }

    const std::vector<std::string> expected_fittable = {
        "source.dose",
        "resist.dill.c",
        "resist.peb.diffusion_nm",
        "resist.develop.threshold"
    };
    const std::vector<std::string> fittable = registry.fittable_keys();
    check(fittable.size() == expected_fittable.size(),
          "exactly four parameters are marked fittable");
    for (std::size_t i = 0; i < expected_fittable.size(); ++i) {
        check(i < fittable.size() && fittable[i] == expected_fittable[i],
              "fittable key at index " + std::to_string(i) +
                  " matches the table order");
    }

    const FitExpectation expectations[] = {
        {"source.dose", 1.0, 100.0},
        {"resist.dill.c", 0.01, 2.0},
        {"resist.peb.diffusion_nm", 0.0, 30.0},
        {"resist.develop.threshold", 0.1, 0.95}
    };
    for (const FitExpectation& expectation : expectations) {
        EuvParamMeta fit_meta;
        check(registry.get(expectation.key, fit_meta),
              std::string("fittable key exists: ") + expectation.key);
        check(fit_meta.fit_flag && fit_meta.has_bounds &&
                  fit_meta.bound_min == expectation.min &&
                  fit_meta.bound_max == expectation.max,
              std::string("fittable metadata has expected bounds: ") +
                  expectation.key);

        double in_bounds_value = 0.0;
        if (parse_double(fit_meta.value, in_bounds_value)) {
            std::string error = "sentinel";
            check(registry.validate_fit_value(expectation.key,
                                              in_bounds_value, &error),
                  std::string("default value passes validation: ") +
                      expectation.key);
            check(error.empty(),
                  std::string("successful validation clears error: ") +
                      expectation.key);
        } else {
            check(false, std::string("default value is numeric: ") +
                             expectation.key);
        }

        const double below = expectation.min - 0.01;
        const double above = expectation.max + 0.01;
        const double offenders[] = {below, above};
        for (double offender : offenders) {
            std::string error;
            check(!registry.validate_fit_value(expectation.key, offender,
                                               &error),
                  std::string("out-of-bounds value is rejected: ") +
                      expectation.key);
            check(!error.empty(),
                  std::string("out-of-bounds rejection writes error: ") +
                      expectation.key);
            check(error.find(expectation.key) != std::string::npos &&
                      error.find(std::to_string(expectation.min)) !=
                          std::string::npos &&
                      error.find(std::to_string(expectation.max)) !=
                          std::string::npos,
                  std::string("out-of-bounds error names key and bounds: ") +
                      expectation.key);
        }
    }

    const char* non_fittable[] = {
        "source.wavelength", "optics.defocus", "mask.pitch"
    };
    for (const char* key : non_fittable) {
        std::string error;
        check(!registry.validate_fit_value(key, 1.0, &error),
              std::string("non-fittable key is rejected: ") + key);
        check(error.find("not marked fittable") != std::string::npos,
              std::string("non-fittable error is explicit: ") + key);
    }

    std::string unknown_error;
    check(!registry.validate_fit_value("no.such.key", 1.0, &unknown_error),
          "unknown key is rejected");
    check(unknown_error.find("no.such.key") != std::string::npos,
          "unknown key error names the key");

    const double non_finite[] = {
        std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity()
    };
    for (double value : non_finite) {
        std::string error;
        check(!registry.validate_fit_value("source.dose", value, &error),
              "non-finite fit value is rejected");
        check(!error.empty() && error.find("finite") != std::string::npos,
              "non-finite error is explicit");
    }

    std::string error;
    check(!registry.load("__missing_param_registry_file_v0_1__.json", &error),
          "load of a nonexistent file returns false");
    check(!error.empty(), "load failure writes a non-empty error");
    check(registry.all().size() == items.size(),
          "failed load keeps the previous registry contents");

    expect_bad_load(
        registry, "euvlab_pr4_03_bad_fit_flag.json",
        R"json([
  {"key":"bad.fit_flag","value":"1.0","unit":"x","source":"assumption",
   "fidelity_level":"teaching_v0.1","ref":"local",
   "fit_flag":"true","bounds":[0.0,2.0]}
])json",
        items, "non-bool fit_flag");

    expect_bad_load(
        registry, "euvlab_pr4_03_bad_bounds_length.json",
        R"json([
  {"key":"bad.bounds_length","value":"1.0","unit":"x","source":"assumption",
   "fidelity_level":"teaching_v0.1","ref":"local",
   "fit_flag":true,"bounds":[0.0]}
])json",
        items, "bounds array with wrong length");

    expect_bad_load(
        registry, "euvlab_pr4_03_bad_bounds_range.json",
        R"json([
  {"key":"bad.bounds_range","value":"1.0","unit":"x","source":"assumption",
   "fidelity_level":"teaching_v0.1","ref":"local",
   "fit_flag":true,"bounds":[2.0,1.0]}
])json",
        items, "bounds with min >= max");

    expect_bad_load(
        registry, "euvlab_pr4_03_fittable_without_bounds.json",
        R"json([
  {"key":"bad.no_bounds","value":"1.0","unit":"x","source":"assumption",
   "fidelity_level":"teaching_v0.1","ref":"local",
   "fit_flag":true}
])json",
        items, "fittable parameter without bounds");

    const std::filesystem::path good_path =
        std::filesystem::temp_directory_path() /
        "euvlab_pr4_03_good_object_bounds.json";
    check(write_temp_json(
              good_path,
              R"json([
  {"key":"temp.object.bounds","value":"1.0","unit":"x","source":"assumption",
   "fidelity_level":"teaching_v0.1","ref":"local",
   "fit_flag":true,"bounds":{"min":"0.5","max":2.5}}
])json"),
          "object bounds temp file written");
    std::string good_error;
    check(registry.load(good_path.string(), &good_error),
          "object bounds with numeric strings load successfully");
    check(good_error.empty(), "successful object bounds load clears error");
    EuvParamMeta good_meta;
    check(registry.get("temp.object.bounds", good_meta) &&
              good_meta.fit_flag && good_meta.has_bounds &&
              good_meta.bound_min == 0.5 && good_meta.bound_max == 2.5,
          "object bounds with numeric strings are parsed as doubles");
    std::string good_fit_error;
    check(registry.validate_fit_value("temp.object.bounds", 0.5,
                                      &good_fit_error),
          "lower bound is inclusive");
    check(registry.validate_fit_value("temp.object.bounds", 2.5, nullptr),
          "upper bound is inclusive and error may be null");
    std::error_code remove_error;
    std::filesystem::remove(good_path, remove_error);

    if (g_failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << g_failures << " TEST(S) FAILED\n";
    return 1;
}
