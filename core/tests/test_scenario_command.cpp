/*
 * PR5-06 单元测试：scenario 命令（C ABI euv_exec 的 JSON 协议）。
 * 独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证教学假设（source=assumption）模型的命令
 * schema、确定性、回放时间轴接线与错误契约；不声明物理精度等级，
 * 不声明实测地位，客户数据不上传。
 */

#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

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

struct Reply {
    int32_t code = EUV_ERR_INTERNAL;
    std::string json;
    std::string error;
};

Reply exec(const std::string& request) {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    Reply reply;
    const char* raw = nullptr;
    reply.code = euv_exec(handle, request.c_str(), &raw);
    reply.json = raw != nullptr ? std::string(raw) : std::string();
    const char* last = euv_last_error(handle);
    reply.error = last != nullptr ? std::string(last) : std::string();
    euv_destroy(handle);
    return reply;
}

json parse_ok(const Reply& reply, const char* label) {
    CHECK(reply.code == EUV_OK);
    json document;
    try {
        document = json::parse(reply.json);
    } catch (...) {
        std::printf("FAIL %s: result JSON 不可解析\n", label);
        ++g_failures;
        return json::object();
    }
    CHECK(document.value("ok", false));
    CHECK(document.contains("result"));
    CHECK(document["result"].is_object());
    return document["result"];
}

void expect_invalid(const std::string& request, const char* label) {
    const Reply reply = exec(request);
    CHECK(reply.code == EUV_ERR_INVALID_ARG);
    json document;
    try {
        document = json::parse(reply.json);
    } catch (...) {
        std::printf("FAIL %s: failure JSON 不可解析\n", label);
        ++g_failures;
        return;
    }
    CHECK(!document.value("ok", true));
    // 失败路径不产生 result 对象：输出对象保持不变。
    CHECK(!document.contains("result"));
    CHECK(!reply.error.empty());
}

std::vector<std::string> event_ids(const json& result, const char* key) {
    std::vector<std::string> ids;
    for (const auto& event : result[key]) {
        ids.push_back(event["id"].get<std::string>());
    }
    return ids;
}

void test_none_defaults() {
    const json result = parse_ok(exec("{\"cmd\":\"scenario\",\"fault\":\"none\"}"),
                                 "none");
    CHECK(result.value("status", std::string()) == "ok");
    CHECK(result.value("fidelity_level", std::string()) == "teaching_v0.1");
    CHECK(result.value("teaching_scale", false));
    CHECK(result.value("non_engineering_grade", true));
    CHECK(result.value("scenario", std::string()) == "none");
    CHECK(result.value("sample_count", 0u) == 32u);
    CHECK(result.value("seed", 0u) == 1u);
    CHECK(result.value("sample_period_tu", 0.0) == 1.0);
    CHECK(result.value("end_time", 0.0) == 31.0);
    CHECK(result["events"].size() == 0u);
    CHECK(result["samples"].size() == 32u);
    CHECK(result["timeline"]["step_tu"].get<double>() == 1.0);
    CHECK(result["timeline"]["end_time"].get<double>() == 31.0);
    CHECK(result["timeline"]["processed_events"].size() == 0u);
    CHECK(result["timeline"]["pending_count"].get<unsigned>() == 0u);
    CHECK(result.contains("script"));
    CHECK(result["script"].get<std::string>().find("\"scenario\":\"none\"") !=
          std::string::npos);
    CHECK(result["notes"].size() >= 1u);
    for (const auto& sample : result["samples"]) {
        CHECK(sample["source_power_factor"].get<double>() == 1.0);
        CHECK(sample["sync_error"].get<double>() == 0.0);
        CHECK(sample["transmission_factor"].get<double>() == 1.0);
        CHECK(!sample["source_drop_active"].get<bool>());
        CHECK(!sample["desync_active"].get<bool>());
        CHECK(!sample["contamination_spike_active"].get<bool>());
    }
}

void test_combined_sorting_and_windows() {
    const json result =
        parse_ok(exec("{\"cmd\":\"scenario\",\"fault\":\"combined\"}"),
                 "combined");
    CHECK(result.value("scenario", std::string()) == "combined");
    CHECK(result["events"].size() == 3u);
    CHECK(result["samples"].size() == 32u);
    const std::vector<std::string> ids = event_ids(result, "events");
    const std::vector<std::string> expected = {"source_drop", "stage_desync",
                                               "contamination_spike"};
    CHECK(ids == expected);
    for (std::size_t i = 1u; i < result["events"].size(); ++i) {
        const double left_time = result["events"][i - 1u]["time"].get<double>();
        const double right_time = result["events"][i]["time"].get<double>();
        const std::string left_id = result["events"][i - 1u]["id"].get<std::string>();
        const std::string right_id = result["events"][i]["id"].get<std::string>();
        CHECK(left_time < right_time ||
              (left_time == right_time && left_id < right_id));
    }

    bool saw_source = false;
    bool saw_desync = false;
    bool saw_contamination = false;
    for (const auto& sample : result["samples"]) {
        if (sample["source_drop_active"].get<bool>()) {
            saw_source = true;
            CHECK(std::fabs(sample["source_power_factor"].get<double>() - 0.60) <
                  1e-15);
        }
        if (sample["desync_active"].get<bool>()) {
            saw_desync = true;
            CHECK(std::fabs(sample["sync_error"].get<double>()) == 0.50);
        }
        if (sample["contamination_spike_active"].get<bool>()) {
            saw_contamination = true;
            CHECK(std::fabs(sample["transmission_factor"].get<double>() - 0.60) <
                  1e-15);
        }
    }
    CHECK(saw_source);
    CHECK(saw_desync);
    CHECK(saw_contamination);

    std::vector<std::string> processed = event_ids(result["timeline"],
                                                   "processed_events");
    std::vector<std::string> sorted_ids = ids;
    std::sort(processed.begin(), processed.end());
    std::sort(sorted_ids.begin(), sorted_ids.end());
    CHECK(processed == sorted_ids);
    CHECK(result["timeline"]["pending_count"].get<unsigned>() == 0u);
}

void test_reproducibility() {
    const std::string request =
        "{\"cmd\":\"scenario\",\"fault\":\"combined\"}";
    const Reply one = exec(request);
    const Reply two = exec(request);
    CHECK(one.code == EUV_OK);
    CHECK(two.code == EUV_OK);
    CHECK(one.json == two.json);

    const Reply other = exec(
        "{\"cmd\":\"scenario\",\"fault\":\"combined\","
        "\"config\":{\"seed\":2}}");
    CHECK(other.code == EUV_OK);
    CHECK(other.json != one.json);
    const json one_result = parse_ok(one, "seed=1");
    const json other_result = parse_ok(other, "seed=2");
    CHECK(one_result["events"] != other_result["events"]);
}

void test_invalid_inputs() {
    expect_invalid("{\"cmd\":\"scenario\",\"fault\":\"bogus\"}", "bad fault");
    expect_invalid("{\"cmd\":\"scenario\"}", "missing fault");
    expect_invalid("{\"cmd\":\"scenario\",\"fault\":1}", "fault not string");
    expect_invalid("{\"cmd\":\"scenario\",\"fault\":\"none\",\"config\":[]}",
                   "config not object");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"sample_count\":\"32\"}}",
        "sample_count type");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"seed\":-1}}",
        "seed negative");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"seed\":4294967296}}",
        "seed out of range");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"sample_count\":1}}",
        "sample_count=1");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"sample_count\":4097}}",
        "sample_count over UI replay cap");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"sample_period_tu\":0}}",
        "period=0");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"sample_period_tu\":-1}}",
        "period negative");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"sample_period_tu\":1e999}}",
        "period non-finite");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"desync_offset\":1e999}}",
        "double non-finite");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"none\","
        "\"config\":{\"source_drop_factor\":2.0}}",
        "factor out of range");
    expect_invalid(
        "{\"cmd\":\"scenario\",\"fault\":\"combined\","
        "\"config\":{\"source_drop_start\":-1.0}}",
        "negative fault start");
    // seed=1 的 source_drop 起始抖动为负；start=0 时事件时间落到负区间，
    // 必须命中回放时间轴的“事件时间非负”约定。
    const Reply negative =
        exec("{\"cmd\":\"scenario\",\"fault\":\"combined\","
             "\"config\":{\"source_drop_start\":0.0,\"seed\":1}}");
    CHECK(negative.code == EUV_ERR_INVALID_ARG);
    CHECK(negative.error.find("非负") != std::string::npos);
}

}  // namespace

int main() {
    test_none_defaults();
    test_combined_sorting_and_windows();
    test_reproducibility();
    test_invalid_inputs();

    if (g_failures != 0) {
        std::printf("test_scenario_command: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_scenario_command: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
