/*
 * PR0-07 CLI contract tests: call the frozen C ABI directly, no subprocess.
 * Build: cl /std:c++17 /EHsc /W3 /I core\include /I core\src\api /I 3rdparty
 *        /Fetest_cli.exe core\src\api\Session.cpp core\src\api\Result.cpp
 *        core\tests\test_cli.cpp
 */

// The ABI implementation is linked into the test binary, not imported.
#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Json.h"

#include <cstdio>
#include <string>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                       \
        }                                                                       \
    } while (false)

// Every result pointer returned by euv_exec is copied into a local std::string
// immediately, before any further ABI call and before any assertion/output.
std::string exec_and_copy(int32_t handle, const char* request, int32_t& status) {
    const char* raw = nullptr;
    status = euv_exec(handle, request, &raw);
    return raw != nullptr ? std::string(raw) : std::string();
}

std::string last_error_copy(int32_t handle) {
    const char* raw = euv_last_error(handle);
    return raw != nullptr ? std::string(raw) : std::string();
}

void test_version() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string json = exec_and_copy(handle, "{\"cmd\":\"version\"}", status);
    CHECK(status == EUV_OK);

    EuvJson document;
    CHECK(EuvJson::try_parse(json, document));
    CHECK(document.get_bool("ok", false));
    CHECK(document.at("result").is_object());
    CHECK(document.at("result").get_string("version") == std::string(euv_version()));

    euv_destroy(handle);
}

void test_simulate_imaging() {
    // PR1-09: simulate is no longer a placeholder -- it runs the teaching-scale
    // Hopkins imaging chain and returns an aerial-image summary. The full
    // sample array is exported through euv_field("aerial", ...), not JSON.
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string json = exec_and_copy(
        handle, "{\"cmd\":\"simulate\",\"config\":{\"mode\":\"teaching\"}}", status);
    CHECK(status == EUV_OK);

    EuvJson document;
    CHECK(EuvJson::try_parse(json, document));
    CHECK(document.get_bool("ok", false));
    const EuvJson result = document.at("result");
    CHECK(result.is_object());
    CHECK(result.get_string("status") == "ok");
    CHECK(!result.get_string("fidelity_level").empty());
    CHECK(result.get_int("width", 0) > 0);
    CHECK(result.get_int("height", 0) > 0);
    const EuvJson aerial = result.at("aerial");
    CHECK(aerial.is_object());
    CHECK(aerial.get_double("min", -1.0) >= 0.0);
    CHECK(aerial.get_double("max", -1.0) >= 0.0);
    const EuvJson notes = result.at("notes");
    CHECK(notes.raw().is_array());
    CHECK(!notes.raw().empty());
    CHECK(last_error_copy(handle).empty());

    euv_destroy(handle);
}

void test_simulate_missing_config() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string json = exec_and_copy(handle, "{\"cmd\":\"simulate\"}", status);
    CHECK(status == EUV_ERR_INVALID_ARG);
    const std::string error_text = last_error_copy(handle);

    EuvJson document;
    CHECK(EuvJson::try_parse(json, document));
    CHECK(!document.get_bool("ok", true));
    CHECK(document.has("error"));
    CHECK(document.get_string("error") == error_text);
    CHECK(!error_text.empty());

    euv_destroy(handle);
}

void test_pr0_03_regressions() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    std::string json = exec_and_copy(handle, "{\"cmd\":\"no_such_command\"}", status);
    CHECK(status == EUV_ERR_NOT_IMPLEMENTED);
    EuvJson document;
    CHECK(EuvJson::try_parse(json, document));
    CHECK(!document.get_bool("ok", true));

    euv_destroy(handle);

    json = exec_and_copy(handle, "{\"cmd\":\"version\"}", status);
    CHECK(status == EUV_ERR_INVALID_ARG);
}

}  // namespace

int main() {
    test_version();
    test_simulate_imaging();
    test_simulate_missing_config();
    test_pr0_03_regressions();

    if (g_failures != 0) {
        std::printf("test_cli: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_cli: all checks passed\n");
    return 0;
}
