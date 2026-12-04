/*
 * PR2-10 CLI full-chain contract tests: call the frozen C ABI directly, no
 * subprocess. Link the same core objects used by euvcli with this file.
 *
 * Build with MSVC (x64 Native Tools prompt), from the repository root:
 *   cl /nologo /std:c++17 /EHsc /W4 /WX /utf-8 ^
 *      /I core\include /I core\src\api /I core\src\api\Commands ^
 *      /I core\src\math /I core\src\physics /I core\src\io /I 3rdparty ^
 *      /Fetest_cli_fullchain.exe <core objects> core\tests\test_cli_fullchain.cpp
 */

// The ABI implementation is linked into the test binary, not imported.
#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Json.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                       \
        }                                                                       \
    } while (false)

/*
 * Fallback equals data/examples/config_minimal.json. The file is preferred so
 * the test exercises the shipped example; the fallback keeps the temp-dir
 * binary runnable when the repository is not the process CWD.
 */
const char kEmbeddedMinimalConfig[] = R"json({
  "mode": "teaching",
  "source": {"shape": "circle", "sigma": 0.3, "dose": 30.0, "wavelength": 13.5},
  "mask": {"type": "1d_line_space", "pitch": 100.0, "cd": 50.0},
  "optics": {"na": 0.33, "defocus": 0.0},
  "resist": {
    "dill_abc": [0.001, 0.2, 0.05],
    "shot_noise": {"enabled": true, "seed": 1}
  },
  "metrology": {"cd": {"target_nm": 50.0}}
})json";

bool read_minimal_config(std::string& out) {
    const char* candidates[] = {
        "data/examples/config_minimal.json",
        "E:/my-works/euvlab/data/examples/config_minimal.json"};
    for (const char* path : candidates) {
        std::ifstream stream(path, std::ios::binary);
        if (!stream) {
            continue;
        }
        std::ostringstream buffer;
        buffer << stream.rdbuf();
        if (!stream.bad()) {
            out = buffer.str();
            return true;
        }
    }
    out = kEmbeddedMinimalConfig;
    return true;
}

std::string make_request(const std::string& command,
                         const std::string& config,
                         const std::string& extra_fields = std::string()) {
    return std::string("{\"cmd\":\"") + command + "\",\"config\":" + config +
           extra_fields + "}";
}

// Every result pointer is copied immediately, before any further ABI call.
std::string exec_and_copy(int32_t handle, const std::string& request,
                          int32_t& status) {
    const char* raw = nullptr;
    status = euv_exec(handle, request.c_str(), &raw);
    return raw != nullptr ? std::string(raw) : std::string();
}

std::string last_error_copy(int32_t handle) {
    const char* raw = euv_last_error(handle);
    return raw != nullptr ? std::string(raw) : std::string();
}

struct FieldCopy {
    int width = 0;
    int height = 0;
    float dx_nm = 0.0f;
    float dy_nm = 0.0f;
    std::vector<float> data;
    bool valid = false;
};

FieldCopy copy_field(int32_t handle, const char* name) {
    FieldCopy copy;
    EuvField field = {nullptr, 0, 0, 0.0f, 0.0f};
    if (euv_field(handle, name, &field) != EUV_OK || field.data == nullptr ||
        field.width <= 0 || field.height <= 0) {
        return copy;
    }
    copy.width = field.width;
    copy.height = field.height;
    copy.dx_nm = field.dx_nm;
    copy.dy_nm = field.dy_nm;
    const std::size_t count =
        static_cast<std::size_t>(field.width) * static_cast<std::size_t>(field.height);
    copy.data.assign(field.data, field.data + count);
    copy.valid = true;
    return copy;
}

bool same_field(const FieldCopy& left, const FieldCopy& right) {
    return left.valid && right.valid && left.width == right.width &&
           left.height == right.height && left.dx_nm == right.dx_nm &&
           left.dy_nm == right.dy_nm && left.data == right.data;
}

bool contains_affirmative_claim(const std::string& text) {
    static const char* const words[] = {"真值", "工程级", "可流片"};
    for (const char* word : words) {
        if (text.find(word) != std::string::npos) {
            return true;
        }
    }
    return false;
}

void check_tone(const std::string& json) {
    CHECK(json.find("teaching-scale") != std::string::npos);
    CHECK(json.find("non-engineering-grade") != std::string::npos);
    CHECK(!contains_affirmative_claim(json));
}

double metric_value(const EuvJson& result, const char* key) {
    return result.get_double(key, std::numeric_limits<double>::quiet_NaN());
}

std::string simulate_once(int32_t handle, const std::string& config,
                          int32_t& status, FieldCopy& field) {
    const std::string request = make_request("simulate", config);
    const std::string json = exec_and_copy(handle, request, status);
    field = copy_field(handle, "aerial");
    return json;
}

EuvJson parse_result(const std::string& json, EuvJson& document) {
    CHECK(EuvJson::try_parse(json, document));
    CHECK(document.get_bool("ok", false));
    const EuvJson result = document.at("result");
    CHECK(result.is_object());
    return result;
}

void test_simulate_fullchain() {
    std::string config;
    CHECK(read_minimal_config(config));
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string json = exec_and_copy(
        handle, make_request("simulate", config), status);
    CHECK(status == EUV_OK);

    EuvJson document;
    const EuvJson result = parse_result(json, document);
    CHECK(result.get_string("status") == "ok");
    CHECK(!result.get_string("fidelity_level").empty());
    CHECK(result.get_int("width", 0) > 0);
    CHECK(result.get_int("height", 0) > 0);
    CHECK(std::isfinite(result.get_double("dx_nm", -1.0)));

    const EuvJson aerial = result.at("aerial");
    CHECK(aerial.is_object());
    CHECK(std::isfinite(aerial.get_double("min", -1.0)));
    CHECK(std::isfinite(aerial.get_double("max", -1.0)));
    CHECK(std::isfinite(aerial.get_double("mean", -1.0)));

    const EuvJson metrics = result.at("metrics");
    CHECK(metrics.is_object());
    const double cd = metric_value(metrics, "cd_nm");
    const double nils = metric_value(metrics, "nils");
    const double epe = metric_value(metrics, "epe_nm");
    const double ler = metric_value(metrics, "ler_3sigma_nm");
    CHECK(std::isfinite(cd));
    CHECK(std::isfinite(nils));
    CHECK(std::isfinite(epe));
    CHECK(std::isfinite(ler));
    CHECK(cd > 0.0);
    CHECK(nils > 0.0);
    CHECK(ler > 0.0);

    const EuvJson notes = result.at("notes");
    CHECK(notes.raw().is_array());
    CHECK(!notes.raw().empty());
    check_tone(json);

    const FieldCopy field = copy_field(handle, "aerial");
    CHECK(field.valid);
    CHECK(field.width == result.get_int("width", 0));
    CHECK(field.height == result.get_int("height", 0));
    CHECK(last_error_copy(handle).empty());

    std::printf("simulate metrics: cd_nm=%.10g nils=%.10g epe_nm=%.10g "
                "ler_3sigma_nm=%.10g\n",
                cd, nils, epe, ler);
    euv_destroy(handle);
}

void test_reproducible() {
    std::string config;
    CHECK(read_minimal_config(config));
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t first_status = EUV_ERR_INTERNAL;
    int32_t second_status = EUV_ERR_INTERNAL;
    FieldCopy first_field;
    FieldCopy second_field;
    const std::string first_json =
        simulate_once(handle, config, first_status, first_field);
    const std::string second_json =
        simulate_once(handle, config, second_status, second_field);
    CHECK(first_status == EUV_OK);
    CHECK(second_status == EUV_OK);

    EuvJson first_document;
    EuvJson second_document;
    const EuvJson first_result = parse_result(first_json, first_document);
    const EuvJson second_result = parse_result(second_json, second_document);
    const EuvJson first_metrics = first_result.at("metrics");
    const EuvJson second_metrics = second_result.at("metrics");
    CHECK(first_metrics.is_object());
    CHECK(second_metrics.is_object());
    CHECK(metric_value(first_metrics, "cd_nm") ==
          metric_value(second_metrics, "cd_nm"));
    CHECK(metric_value(first_metrics, "nils") ==
          metric_value(second_metrics, "nils"));
    CHECK(metric_value(first_metrics, "epe_nm") ==
          metric_value(second_metrics, "epe_nm"));
    CHECK(metric_value(first_metrics, "ler_3sigma_nm") ==
          metric_value(second_metrics, "ler_3sigma_nm"));
    CHECK(same_field(first_field, second_field));

    euv_destroy(handle);
}

void test_sweep() {
    std::string config;
    CHECK(read_minimal_config(config));
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    const std::string request = make_request(
        "sweep", config, ",\"axis\":\"dose\",\"from\":24,\"to\":36,\"steps\":7");
    int32_t status = EUV_ERR_INTERNAL;
    const std::string json = exec_and_copy(handle, request, status);
    CHECK(status == EUV_OK);

    EuvJson document;
    const EuvJson result = parse_result(json, document);
    CHECK(result.get_string("axis") == "dose");
    CHECK(result.get_int("steps", 0) == 7);
    const EuvJson cd_array = result.at("cd_nm");
    CHECK(cd_array.raw().is_array());
    if (cd_array.raw().is_array()) {
        CHECK(cd_array.raw().size() == 7u);
        for (const auto& item : cd_array.raw()) {
            CHECK(item.is_number());
            const double value = item.is_number() ? item.get<double>() : -1.0;
            CHECK(std::isfinite(value));
            CHECK(value > 0.0);
        }
    }
    check_tone(json);
    euv_destroy(handle);
}

void test_process_window() {
    std::string config;
    CHECK(read_minimal_config(config));
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string json = exec_and_copy(
        handle, make_request("process_window", config), status);
    CHECK(status == EUV_OK);

    EuvJson document;
    const EuvJson result = parse_result(json, document);
    const double dof = metric_value(result, "dof_nm");
    const double el = metric_value(result, "el_percent");
    const double best_dose = metric_value(result, "best_dose");
    const double best_focus = metric_value(result, "best_focus");
    CHECK(std::isfinite(dof));
    CHECK(std::isfinite(el));
    CHECK(std::isfinite(best_dose));
    CHECK(std::isfinite(best_focus));
    CHECK(dof >= 0.0);
    CHECK(el >= 0.0);

    const std::string csv = result.get_string("csv");
    CHECK(!csv.empty());
    CHECK(csv.find("defocus_nm") != std::string::npos);
    CHECK(csv.find("fidelity_level") != std::string::npos);
    check_tone(json);

    std::printf("process_window: dof_nm=%.10g el_percent=%.10g "
                "best_dose=%.10g best_focus=%.10g\n",
                dof, el, best_dose, best_focus);
    euv_destroy(handle);
}

void test_error_paths() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string missing_config =
        exec_and_copy(handle, "{\"cmd\":\"sweep\",\"axis\":\"dose\"}", status);
    CHECK(status == EUV_ERR_INVALID_ARG);
    const std::string error_text = last_error_copy(handle);
    EuvJson document;
    CHECK(EuvJson::try_parse(missing_config, document));
    CHECK(!document.get_bool("ok", true));
    CHECK(document.has("error"));
    CHECK(document.get_string("error") == error_text);
    CHECK(!error_text.empty());

    const std::string unknown =
        exec_and_copy(handle, "{\"cmd\":\"no_such_command\"}", status);
    CHECK(status == EUV_ERR_NOT_IMPLEMENTED);
    EuvJson unknown_document;
    CHECK(EuvJson::try_parse(unknown, unknown_document));
    CHECK(!unknown_document.get_bool("ok", true));

    euv_destroy(handle);
}

}  // namespace

int main() {
    test_simulate_fullchain();
    test_reproducible();
    test_sweep();
    test_process_window();
    test_error_paths();

    if (g_failures != 0) {
        std::printf("test_cli_fullchain: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_cli_fullchain: all checks passed\n");
    return 0;
}
