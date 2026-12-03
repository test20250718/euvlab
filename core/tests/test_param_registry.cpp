#include "ParamRegistry.h"

#include "Json.h"

#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool ok, const std::string& description) {
    if (!ok) {
        std::cerr << "FAIL: " << description << '\n';
        ++g_failures;
    }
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
                      item.has("ref") && item.has("warning_missing_ref"),
                  "serialized object contains all seven fields");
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
            }
        }
    }

    std::string error;
    check(!registry.load("__missing_param_registry_file_v0_1__.json", &error),
          "load of a nonexistent file returns false");
    check(!error.empty(), "load failure writes a non-empty error");
    check(registry.all().size() == items.size(),
          "failed load keeps the previous registry contents");

    if (g_failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << g_failures << " TEST(S) FAILED\n";
    return 1;
}
