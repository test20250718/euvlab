/*
 * PR4-07 无数据模式契约测试：独立 main + CHECK，全部经冻结 C ABI。
 *
 * 覆盖：无标定数据只给趋势、合法 CSV 只报告可用性、非法 CSV 明确报错；
 * 三种情形都不得出现 cd_nm 绝对预测字段。
 * 教学级 L0 / 非工程级。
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

const char kSyntheticCsv[] =
    "dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count,source\n"
    "26,-50,55.0,0.8,10,synthetic_test\n"
    "30,-50,52.0,0.7,12,synthetic_test\n"
    "34,-50,54.0,0.6,9,synthetic_test\n";

const char kBadHeaderCsv[] =
    "dose,defocus,cd,cd_sigma,sample_count,source\n"
    "26,-50,55.0,0.8,10,synthetic_test\n";

const char kNaN_Csv[] =
    "dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count,source\n"
    "NaN,-50,55.0,0.8,10,synthetic_test\n";

std::string make_request(const std::string& measurements) {
    nlohmann::json request;
    request["cmd"] = "calibration_status";
    if (!measurements.empty()) {
        request["measurements"] = measurements;
    }
    return request.dump();
}

// Copy the JSON reply before any further ABI call, as required by the ABI.
std::string exec_and_copy(int32_t handle, const std::string& request,
                          int32_t& status) {
    const char* raw = nullptr;
    status = euv_exec(handle, request.c_str(), &raw);
    return raw != nullptr ? std::string(raw) : std::string();
}

bool contains(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}

bool allowed_has(const nlohmann::json& allowed, const char* name) {
    return allowed.is_array() && allowed.dump().find(name) != std::string::npos;
}

void check_no_absolute_cd(const nlohmann::json& result,
                          const std::string& json) {
    // 允许字段缺失或为 JSON null，但绝不允许 cd_nm 字段或任何绝对预测数值。
    if (result.contains("absolute_cd_prediction")) {
        CHECK(result.at("absolute_cd_prediction").is_null());
    }
    CHECK(!contains(json, "\"cd_nm\":"));
    CHECK(!contains(json, "cd_nm"));
}

void test_trend_only() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string json = exec_and_copy(handle, make_request(""), status);
    CHECK(status == EUV_OK);

    EuvJson document;
    const bool parsed = EuvJson::try_parse(json, document);
    CHECK(parsed);
    if (parsed) {
        CHECK(document.get_bool("ok", false));
        const nlohmann::json& result = document.raw()["result"];
        CHECK(result.value("status", std::string()) == "trend_only");
        CHECK(result.value("fidelity_level", std::string()) == "teaching_v0.1");
        const std::string notice = result.value("notice", std::string());
        CHECK(!notice.empty());
        CHECK(contains(notice, "无标定数据"));
        CHECK(contains(notice, "仅显示趋势"));
        CHECK(contains(notice, "不输出绝对 CD 预测"));
        CHECK(result.contains("allowed"));
        const nlohmann::json allowed =
            result.contains("allowed") ? result.at("allowed") : nlohmann::json();
        CHECK(allowed_has(allowed, "trend"));
        CHECK(allowed_has(allowed, "sensitivity"));
        CHECK(allowed_has(allowed, "shape"));
        check_no_absolute_cd(result, json);
        CHECK(result.contains("notes"));
        CHECK(contains(result.at("notes").dump(), "teaching"));
        CHECK(document.raw().contains("notes"));
        CHECK(contains(document.raw().at("notes").dump(), "teaching"));
    }
    euv_destroy(handle);
}

void test_measurements_available() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string json =
        exec_and_copy(handle, make_request(kSyntheticCsv), status);
    CHECK(status == EUV_OK);

    EuvJson document;
    const bool parsed = EuvJson::try_parse(json, document);
    CHECK(parsed);
    if (parsed) {
        const nlohmann::json& result = document.raw()["result"];
        CHECK(result.value("status", std::string()) ==
              "calibration_data_available");
        CHECK(result.value("measurement_count", 0) == 3);
        const std::string notice = result.value("notice", std::string());
        CHECK(contains(notice, "对比"));
        CHECK(contains(notice, "拟合"));
        CHECK(contains(notice, "非工程级"));
        check_no_absolute_cd(result, json);
    }
    euv_destroy(handle);
}

void expect_invalid_csv(const char* label, const std::string& csv) {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_OK;
    const std::string json =
        exec_and_copy(handle, make_request(csv), status);
    CHECK(status != 0);
    const char* error = euv_last_error(handle);
    const std::string message = error != nullptr ? error : std::string();
    CHECK(contains(message, "invalid measurements CSV"));
    if (status == 0 || !contains(message, "invalid measurements CSV")) {
        std::printf("FAIL %s: status=%d error=%s\n", label, status,
                    message.c_str());
        ++g_failures;
    }
    EuvJson document;
    if (EuvJson::try_parse(json, document)) {
        CHECK(!document.get_bool("ok", true));
        CHECK(!contains(json, "cd_nm"));
    }
    euv_destroy(handle);
}

// 架构师对抗样例：非字符串 measurements 不得被 get_string 的类型回退
// 静默降级成 trend_only；否则调用方会误以为"已检查过数据可用性"。
void expect_invalid_measurements_type(const char* label,
                                      const std::string& raw_value) {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    const std::string request =
        "{\"cmd\":\"calibration_status\",\"measurements\":" + raw_value + "}";
    int32_t status = EUV_OK;
    const std::string json = exec_and_copy(handle, request, status);
    CHECK(status == EUV_ERR_INVALID_ARG);
    const char* error = euv_last_error(handle);
    const std::string message = error != nullptr ? error : std::string();
    CHECK(contains(message, "measurements must be a JSON string"));
    if (status != EUV_ERR_INVALID_ARG ||
        !contains(message, "measurements must be a JSON string")) {
        std::printf("FAIL %s: status=%d error=%s\n", label, status,
                    message.c_str());
        ++g_failures;
    }
    EuvJson document;
    if (EuvJson::try_parse(json, document)) {
        CHECK(!document.get_bool("ok", true));
        CHECK(!contains(json, "trend_only"));
        CHECK(!contains(json, "cd_nm"));
    }
    euv_destroy(handle);
}

}  // namespace

int main() {
    test_trend_only();
    test_measurements_available();
    expect_invalid_csv("bad header", kBadHeaderCsv);
    expect_invalid_csv("NaN value", kNaN_Csv);
    expect_invalid_measurements_type("numeric measurements", "123");
    expect_invalid_measurements_type("null measurements", "null");
    expect_invalid_measurements_type("array measurements", "[]");

    if (g_failures != 0) {
        std::printf("test_no_data_mode: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_no_data_mode: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
