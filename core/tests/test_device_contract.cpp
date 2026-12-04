/*
 * PR6-01 契约测试：直接调用 DeviceSchema，不依赖 device_view 命令注册。
 * 独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证请求字段类型、范围、枚举与默认值的冻结契约；
 * 不生成光路，不接入真实机台参数，不声明任何精度等级。
 */

#include "DeviceSchema.h"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
            ++g_failures;                                                      \
        }                                                                      \
    } while (false)

using nlohmann::json;

EuvDeviceViewRequest sentinel_request() {
    EuvDeviceViewRequest out;
    out.time_tu = -123.0;
    out.seed = 777u;
    out.ray_count = -7;
    out.fault = "sentinel";
    out.has_config = true;
    return out;
}

void expect_same_request(const EuvDeviceViewRequest& actual,
                         const EuvDeviceViewRequest& expected) {
    CHECK(actual.time_tu == expected.time_tu);
    CHECK(actual.seed == expected.seed);
    CHECK(actual.ray_count == expected.ray_count);
    CHECK(actual.fault == expected.fault);
    CHECK(actual.has_config == expected.has_config);
}

void expect_ok(const json& request,
               const EuvDeviceViewRequest& expected,
               const char* label) {
    (void)label;
    EuvDeviceViewRequest out = sentinel_request();
    std::string error = "untouched";
    const EuvDeviceViewStatus status =
        euv_device_view_validate_request(request, &out, &error);
    CHECK(status == EuvDeviceViewStatus::Ok);
    CHECK(error.empty());
    expect_same_request(out, expected);
}

void expect_invalid(const json& request,
                    const char* error_fragment,
                    const char* label) {
    (void)label;
    EuvDeviceViewRequest out = sentinel_request();
    std::string error = "untouched";
    const EuvDeviceViewStatus status =
        euv_device_view_validate_request(request, &out, &error);
    CHECK(status == EuvDeviceViewStatus::InvalidArgument);
    CHECK(!error.empty());
    if (error_fragment != nullptr) {
        CHECK(error.find(error_fragment) != std::string::npos);
    }
    // 失败路径绝不写出部分解析结果：out 保持调用前哨兵值，不可被信任。
    expect_same_request(out, sentinel_request());
}

json with_cmd(const char* cmd) {
    json root = json::object();
    root["cmd"] = cmd;
    return root;
}

json valid_base() {
    return with_cmd("device_view");
}

json non_finite_number(const char* literal) {
    try {
        return json::parse(literal);
    } catch (...) {
        return json();
    }
}

void test_minimal_defaults() {
    const EuvDeviceViewRequest defaults;
    expect_ok(valid_base(), defaults, "minimal request");
}

void test_full_request() {
    json root = valid_base();
    root["config"] = json::object();
    root["config"]["source"] = json::object();
    root["config"]["source"]["sigma"] = 0.7;
    root["config"]["source"]["dose"] = 30;
    root["config"]["optics"] = json::object();
    root["config"]["optics"]["na"] = 0.33;
    root["time_tu"] = 12.5;
    root["ray_count"] = 201;
    root["seed"] = 4294967295ULL;
    root["fault"] = "combined";

    EuvDeviceViewRequest expected;
    expected.time_tu = 12.5;
    expected.seed = 4294967295u;
    expected.ray_count = 201;
    expected.fault = "combined";
    expected.has_config = true;
    expect_ok(root, expected, "full request");

    json lower = valid_base();
    lower["time_tu"] = 0.0;
    lower["ray_count"] = 5;
    lower["seed"] = 0u;
    lower["fault"] = "contamination_spike";
    EuvDeviceViewRequest lower_expected;
    lower_expected.time_tu = 0.0;
    lower_expected.seed = 0u;
    lower_expected.ray_count = 5;
    lower_expected.fault = "contamination_spike";
    lower_expected.has_config = false;
    expect_ok(lower, lower_expected, "lower bounds");
}

void test_cmd_validation() {
    expect_invalid(json::object(), "cmd", "missing cmd");
    expect_invalid(json::array(), "根节点", "root not object");
    expect_invalid(json("device_view"), "根节点", "root string");

    json non_string = json::object();
    non_string["cmd"] = 1;
    expect_invalid(non_string, "cmd", "cmd number");

    json null_cmd = json::object();
    null_cmd["cmd"] = nullptr;
    expect_invalid(null_cmd, "cmd", "cmd null");

    expect_invalid(with_cmd("scenario"), "cmd", "wrong cmd name");
    expect_invalid(with_cmd("device_view "), "cmd", "cmd with trailing space");
    expect_invalid(with_cmd("DEVICE_VIEW"), "cmd", "cmd case sensitive");
}

void test_config_validation() {
    json number = valid_base();
    number["config"] = 42;
    expect_invalid(number, "config", "config number");

    json array = valid_base();
    array["config"] = json::array();
    expect_invalid(array, "config", "config array");

    json null = valid_base();
    null["config"] = nullptr;
    expect_invalid(null, "config", "config null");

    json boolean = valid_base();
    boolean["config"] = true;
    expect_invalid(boolean, "config", "config bool");
}

void test_ray_count_validation() {
    const char* cases[] = {"ray_count string", "ray_count float",
                           "ray_count too small", "ray_count too large"};
    json requests[4];

    requests[0] = valid_base();
    requests[0]["ray_count"] = "21";
    requests[1] = valid_base();
    requests[1]["ray_count"] = 21.0;
    requests[2] = valid_base();
    requests[2]["ray_count"] = 4;
    requests[3] = valid_base();
    requests[3]["ray_count"] = 202;

    for (int i = 0; i < 4; ++i) {
        expect_invalid(requests[i], "ray_count", cases[i]);
    }

    json boolean = valid_base();
    boolean["ray_count"] = true;
    expect_invalid(boolean, "ray_count", "ray_count bool");
}

void test_time_tu_validation() {
    const double nan_value = std::numeric_limits<double>::quiet_NaN();
    const double inf_value = std::numeric_limits<double>::infinity();

    json string = valid_base();
    string["time_tu"] = "0.0";
    expect_invalid(string, "time_tu", "time_tu string");

    json negative = valid_base();
    negative["time_tu"] = -1.0;
    expect_invalid(negative, "time_tu", "time_tu negative");

    json nan = valid_base();
    nan["time_tu"] = nan_value;
    expect_invalid(nan, "time_tu", "time_tu NaN");

    json inf = valid_base();
    inf["time_tu"] = inf_value;
    expect_invalid(inf, "time_tu", "time_tu infinity");

    json huge = valid_base();
    huge["time_tu"] = non_finite_number("1e999");
    expect_invalid(huge, "time_tu", "time_tu 1e999");

    json boolean = valid_base();
    boolean["time_tu"] = true;
    expect_invalid(boolean, "time_tu", "time_tu bool");
}

void test_seed_validation() {
    json negative = valid_base();
    negative["seed"] = -1;
    expect_invalid(negative, "seed", "seed negative");

    json string = valid_base();
    string["seed"] = "1";
    expect_invalid(string, "seed", "seed string");

    json overflow = valid_base();
    overflow["seed"] = 4294967296ULL;
    expect_invalid(overflow, "seed", "seed overflow");

    json floating = valid_base();
    floating["seed"] = 1.0;
    expect_invalid(floating, "seed", "seed float");

    json boolean = valid_base();
    boolean["seed"] = true;
    expect_invalid(boolean, "seed", "seed bool");
}

void test_fault_validation() {
    json unknown = valid_base();
    unknown["fault"] = "bogus";
    expect_invalid(unknown, "fault", "fault unknown");

    json empty = valid_base();
    empty["fault"] = "";
    expect_invalid(empty, "fault", "fault empty");

    json number = valid_base();
    number["fault"] = 1;
    expect_invalid(number, "fault", "fault number");

    json null = valid_base();
    null["fault"] = nullptr;
    expect_invalid(null, "fault", "fault null");

    const char* accepted[] = {"none", "source_power_drop", "stage_desync",
                              "contamination_spike", "combined"};
    for (const char* fault : accepted) {
        json request = valid_base();
        request["fault"] = fault;
        EuvDeviceViewRequest expected;
        expected.fault = fault;
        expect_ok(request, expected, "accepted fault");
    }
}

void test_pointer_guards() {
    std::string error = "untouched";
    const EuvDeviceViewStatus null_out =
        euv_device_view_validate_request(valid_base(), nullptr, &error);
    CHECK(null_out == EuvDeviceViewStatus::InvalidArgument);
    CHECK(!error.empty());

    EuvDeviceViewRequest out = sentinel_request();
    const EuvDeviceViewStatus null_error =
        euv_device_view_validate_request(valid_base(), &out, nullptr);
    CHECK(null_error == EuvDeviceViewStatus::InvalidArgument);
    expect_same_request(out, sentinel_request());
}

}  // namespace

int main() {
    test_minimal_defaults();
    test_full_request();
    test_cmd_validation();
    test_config_validation();
    test_ray_count_validation();
    test_time_tu_validation();
    test_seed_validation();
    test_fault_validation();
    test_pointer_guards();

    if (g_failures != 0) {
        std::printf("test_device_contract: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_device_contract: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
