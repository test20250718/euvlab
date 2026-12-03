/*
 * PR1-09 unit tests for euv_field() snapshots and the euv_exec lifetime
 * contract. The frozen C ABI is called directly; no subprocess and no test
 * framework are used.
 *
 * Build: cl /std:c++17 /EHsc /W4 /WX /MD /utf-8 ... test_field.cpp <core objs>
 * Run the resulting exe from a system temp directory in sandboxed setups.
 */

// The ABI implementation is linked into the test binary, not imported.
#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Json.h"

#include <cmath>
#include <cstdio>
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

const char kSimulateRequest[] =
    "{\"cmd\":\"simulate\",\"config\":{"
    "\"mode\":\"teaching\","
    "\"source\":{\"shape\":\"circle\",\"sigma\":0.3,\"dose\":30.0,\"wavelength\":13.5},"
    "\"mask\":{\"type\":\"1d_line_space\",\"pitch\":100.0,\"cd\":50.0},"
    "\"optics\":{\"na\":0.33,\"defocus\":0.0},"
    "\"resist\":{\"dill_abc\":[0.001,0.2,0.05]},"
    "\"metrology\":{\"cd\":{\"target_nm\":50.0}}"
    "}}";

const char kVersionRequest[] = "{\"cmd\":\"version\"}";

// Copy the JSON reply before any further ABI call, as required by the ABI.
std::string exec_and_copy(int32_t handle, const char* request, int32_t& status) {
    const char* raw = nullptr;
    status = euv_exec(handle, request, &raw);
    return raw != nullptr ? std::string(raw) : std::string();
}

// Copy the snapshot immediately after euv_field(), before another euv_exec.
bool copy_snapshot(int32_t handle, std::vector<float>& out, int& width,
                   int& height, float& dx_nm, float& dy_nm) {
    EuvField field = {nullptr, 0, 0, 0.0f, 0.0f};
    if (euv_field(handle, "aerial", &field) != EUV_OK || field.data == nullptr) {
        return false;
    }
    width = static_cast<int>(field.width);
    height = static_cast<int>(field.height);
    dx_nm = field.dx_nm;
    dy_nm = field.dy_nm;
    const size_t count = static_cast<size_t>(field.width) *
                         static_cast<size_t>(field.height);
    out.assign(field.data, field.data + count);
    return true;
}

void test_simulate_and_field() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string json = exec_and_copy(handle, kSimulateRequest, status);
    CHECK(status == EUV_OK);

    EuvJson document;
    CHECK(EuvJson::try_parse(json, document));
    CHECK(document.get_bool("ok", false));
    const EuvJson result = document.at("result");
    CHECK(result.is_object());
    CHECK(result.get_string("status") == "ok");
    CHECK(!result.get_string("fidelity_level").empty());

    const int json_width = result.get_int("width", 0);
    const int json_height = result.get_int("height", 0);
    const double json_dx = result.get_double("dx_nm", 0.0);
    CHECK(json_width > 0);
    CHECK(json_height > 0);
    CHECK(json_dx > 0.0);
    const EuvJson telemetry = result.at("aerial");
    CHECK(telemetry.is_object());

    EuvField field = {nullptr, 0, 0, 0.0f, 0.0f};
    CHECK(euv_field(handle, "aerial", &field) == EUV_OK);
    CHECK(field.data != nullptr);
    CHECK(field.width > 0 && field.height > 0);
    CHECK(static_cast<long long>(field.width) * field.height ==
          static_cast<long long>(json_width) * json_height);
    CHECK(field.dx_nm > 0.0f);
    CHECK(field.dy_nm > 0.0f);
    CHECK(std::fabs(static_cast<double>(field.dx_nm) - json_dx) < 1e-3);

    if (field.data != nullptr && field.width > 0 && field.height > 0) {
        const size_t count = static_cast<size_t>(field.width) *
                             static_cast<size_t>(field.height);
        double minimum = 1.0;
        double maximum = 0.0;
        double total = 0.0;
        bool all_valid = true;
        for (size_t i = 0; i < count; ++i) {
            const double value = field.data[i];
            if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
                all_valid = false;
            }
            if (value < minimum) {
                minimum = value;
            }
            if (value > maximum) {
                maximum = value;
            }
            total += value;
        }
        const double mean = total / static_cast<double>(count);
        CHECK(all_valid);
        CHECK(std::fabs(minimum - telemetry.get_double("min", -1.0)) < 1e-4);
        CHECK(std::fabs(maximum - telemetry.get_double("max", -1.0)) < 1e-4);
        CHECK(std::fabs(mean - telemetry.get_double("mean", -1.0)) < 1e-4);
        std::printf("PR1-09 aerial telemetry: %dx%d dx=%.4f nm "
                    "min=%.6f max=%.6f mean=%.6f\n",
                    field.width, field.height, field.dx_nm,
                    minimum, maximum, mean);
    }

    euv_destroy(handle);
}

void test_lifetime_contract() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    (void)exec_and_copy(handle, kSimulateRequest, status);
    CHECK(status == EUV_OK);

    std::vector<float> first;
    int first_width = 0;
    int first_height = 0;
    float first_dx = 0.0f;
    float first_dy = 0.0f;
    CHECK(copy_snapshot(handle, first, first_width, first_height,
                        first_dx, first_dy));
    CHECK(!first.empty());

    // Another euv_exec invalidates the old snapshot, even a non-simulate one.
    (void)exec_and_copy(handle, kVersionRequest, status);
    CHECK(status == EUV_OK);
    EuvField stale = {nullptr, 0, 0, 0.0f, 0.0f};
    CHECK(euv_field(handle, "aerial", &stale) != EUV_OK);

    // A fresh simulate rebuilds the snapshot with identical content.
    (void)exec_and_copy(handle, kSimulateRequest, status);
    CHECK(status == EUV_OK);
    std::vector<float> second;
    int second_width = 0;
    int second_height = 0;
    float second_dx = 0.0f;
    float second_dy = 0.0f;
    CHECK(copy_snapshot(handle, second, second_width, second_height,
                        second_dx, second_dy));
    CHECK(!second.empty());
    CHECK(second_width == first_width);
    CHECK(second_height == first_height);
    CHECK(second_dx == first_dx);
    CHECK(second_dy == first_dy);
    CHECK(second.size() == first.size());
    bool identical = second.size() == first.size();
    for (size_t i = 0; identical && i < second.size(); ++i) {
        identical = second[i] == first[i];
    }
    CHECK(identical);
    bool finite = true;
    for (float value : second) {
        if (!std::isfinite(value) || value < 0.0f || value > 1.0f) {
            finite = false;
        }
    }
    CHECK(finite);

    euv_destroy(handle);
}

void test_invalid_arguments() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    EuvField field = {nullptr, 0, 0, 0.0f, 0.0f};
    CHECK(euv_field(handle, "no_such_field", &field) != EUV_OK);
    CHECK(euv_field(handle, "aerial", nullptr) == EUV_ERR_INVALID_ARG);
    CHECK(euv_field(handle, nullptr, &field) == EUV_ERR_INVALID_ARG);
    CHECK(euv_field(handle, "", &field) == EUV_ERR_INVALID_ARG);
    CHECK(euv_field(-1, "aerial", &field) == EUV_ERR_INVALID_ARG);
    CHECK(euv_field(handle + 1000000, "aerial", &field) == EUV_ERR_INVALID_ARG);

    euv_destroy(handle);
    CHECK(euv_field(handle, "aerial", &field) == EUV_ERR_INVALID_ARG);
}

void test_reproducibility() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    (void)exec_and_copy(handle, kSimulateRequest, status);
    CHECK(status == EUV_OK);
    std::vector<float> first;
    int width = 0;
    int height = 0;
    float dx = 0.0f;
    float dy = 0.0f;
    CHECK(copy_snapshot(handle, first, width, height, dx, dy));

    (void)exec_and_copy(handle, kSimulateRequest, status);
    CHECK(status == EUV_OK);
    std::vector<float> second;
    CHECK(copy_snapshot(handle, second, width, height, dx, dy));
    CHECK(second.size() == first.size());
    bool identical = second.size() == first.size();
    for (size_t i = 0; identical && i < second.size(); ++i) {
        identical = first[i] == second[i];
    }
    CHECK(identical);

    euv_destroy(handle);
}

}  // namespace

int main() {
    test_simulate_and_field();
    test_lifetime_contract();
    test_invalid_arguments();
    test_reproducibility();

    if (g_failures != 0) {
        std::printf("test_field: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_field: all checks passed\n");
    return 0;
}
