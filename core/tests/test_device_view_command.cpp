/*
 * PR6-06 单元测试：device_view 命令接线（真实 C ABI euv_exec JSON 协议）。
 * 独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只校验命令协议、确定性、故障枚举与严格错误契约；
 * 不声明物理精度等级，du/tu 均为教学抽象单位。
 */

#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Json.h"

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

const char kDefaultRequest[] = R"({"cmd":"device_view"})";

const char kSimulateRequest[] =
    "{\"cmd\":\"simulate\",\"config\":{"
    "\"mode\":\"teaching\","
    "\"source\":{\"shape\":\"circle\",\"sigma\":0.3,\"dose\":30.0,\"wavelength\":13.5},"
    "\"mask\":{\"type\":\"1d_line_space\",\"pitch\":100.0,\"cd\":50.0},"
    "\"optics\":{\"na\":0.33,\"defocus\":0.0},"
    "\"resist\":{\"dill_abc\":[0.001,0.2,0.05]},"
    "\"metrology\":{\"cd\":{\"target_nm\":50.0}}"
    "}}";

struct Reply {
    int32_t code = EUV_ERR_INTERNAL;
    std::string json;
    std::string error;
};

// 复制返回字符串，避免 euv_destroy / 下一次 euv_exec 后指针失效。
Reply exec(const std::string& request) {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    Reply reply;
    if (handle < 0) {
        return reply;
    }
    const char* raw = nullptr;
    reply.code = euv_exec(handle, request.c_str(), &raw);
    reply.json = raw != nullptr ? std::string(raw) : std::string();
    const char* last = euv_last_error(handle);
    reply.error = last != nullptr ? std::string(last) : std::string();
    euv_destroy(handle);
    return reply;
}

json parse_envelope(const Reply& reply, const char* label, json& notes) {
    CHECK(reply.code == EUV_OK);
    json document;
    try {
        document = json::parse(reply.json);
    } catch (...) {
        std::printf("FAIL %s: envelope JSON 不可解析\n", label);
        ++g_failures;
        return json::object();
    }
    CHECK(document.value("ok", false));
    CHECK(document.contains("result") && document["result"].is_object());
    CHECK(document.contains("notes") && document["notes"].is_array());
    notes = document.value("notes", json::array());
    return document["result"];
}

bool notes_contain(const json& notes, const std::string& needle) {
    for (const auto& note : notes) {
        if (note.is_string() &&
            note.get<std::string>().find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

void check_animation_shape(const json& animation, const char* label) {
    CHECK(animation.is_object());
    CHECK(animation.value("fidelity_level", std::string()) == "teaching_v0.1");
    CHECK(animation.contains("droplet_z_du") &&
          animation["droplet_z_du"].is_number());
    CHECK(animation.contains("laser_phase") &&
          animation["laser_phase"].is_number());
    CHECK(animation.contains("laser_pulse_on") &&
          animation["laser_pulse_on"].is_boolean());
    CHECK(animation.contains("stage_offset_x_du") &&
          animation["stage_offset_x_du"].is_number());
    CHECK(animation.contains("intensity_factor") &&
          animation["intensity_factor"].is_number());
    CHECK(animation.contains("fault") && animation["fault"].is_string());
    if (animation.contains("fault")) {
        CHECK(animation["fault"].get<std::string>() == label);
    }
}

void test_default_request() {
    json notes;
    const json result = parse_envelope(exec(kDefaultRequest), "default", notes);
    CHECK(result.value("status", std::string()) == "ok");
    CHECK(result.value("fidelity_level", std::string()) == "teaching_v0.1");
    CHECK(result.value("teaching_scale", false));
    CHECK(result.value("non_engineering_grade", true));
    CHECK(result.value("plane", std::string()) == "XZ");
    CHECK(result.value("units", std::string()) == "du");
    CHECK(result.value("time_tu", -1.0) == 0.0);
    CHECK(result.value("seed", 0u) == 1u);
    CHECK(result.value("fault", std::string()) == "none");

    CHECK(result.contains("components") && result["components"].is_array());
    CHECK(result["components"].size() == 10u);
    CHECK(result.contains("mapping") && result["mapping"].is_object());
    CHECK(result.contains("rays") && result["rays"].is_array());
    CHECK(result["rays"].size() == 21u);
    CHECK(result.contains("hits") && result["hits"].is_array());

    CHECK(result.contains("metrics") && result["metrics"].is_object());
    const json& metrics = result["metrics"];
    CHECK(metrics.value("ray_count", -1) == 21);
    CHECK(metrics.contains("hit_count") && metrics["hit_count"].is_number_integer());
    CHECK(metrics.contains("throughput") && metrics["throughput"].is_number());
    CHECK(metrics.contains("uniformity") && metrics["uniformity"].is_number());

    CHECK(result.contains("animation"));
    check_animation_shape(result["animation"], "none");
    CHECK(result["animation"].value("intensity_factor", -1.0) == 1.0);

    // notes 由外层信封注入，body 不重复。
    CHECK(!result.contains("notes"));
    CHECK(notes.size() >= 2u);
    CHECK(notes_contain(notes, "teaching-scale / non-engineering-grade"));
    CHECK(notes_contain(notes, "du/tu"));
}

void test_explicit_config() {
    const std::string request =
        R"({"cmd":"device_view","config":{"source":{"shape":"circle","sigma":0.7,"dose":30},)"
        R"("optics":{"na":0.33,"defocus":0},"resist":{"peb":{"diffusion_nm":5}}},)"
        R"("time_tu":0.5,"ray_count":21,"seed":1,"fault":"none"})";
    json notes;
    const json result = parse_envelope(exec(request), "explicit_config", notes);
    CHECK(result.value("status", std::string()) == "ok");
    CHECK(result.value("time_tu", -1.0) == 0.5);
    CHECK(result["components"].size() == 10u);
    CHECK(result["rays"].size() == 21u);
    CHECK(result["mapping"].value("peb_diffusion_nm", -1.0) == 5.0);
    check_animation_shape(result["animation"], "none");
}

void test_byte_reproducibility() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }
    const std::string request =
        R"({"cmd":"device_view","time_tu":1.25,"ray_count":31,"seed":7,"fault":"combined"})";
    const char* raw1 = nullptr;
    const int32_t code1 = euv_exec(handle, request.c_str(), &raw1);
    const std::string first = raw1 != nullptr ? std::string(raw1) : std::string();
    const char* raw2 = nullptr;
    const int32_t code2 = euv_exec(handle, request.c_str(), &raw2);
    const std::string second = raw2 != nullptr ? std::string(raw2) : std::string();
    CHECK(code1 == EUV_OK);
    CHECK(code2 == EUV_OK);
    CHECK(!first.empty());
    CHECK(first == second);
    CHECK(first.find("\"animation\"") != std::string::npos);
    euv_destroy(handle);
}

void test_seed_changes_result() {
    json notes;
    const json a =
        parse_envelope(exec(R"({"cmd":"device_view","seed":1})"), "seed1", notes);
    const json b =
        parse_envelope(exec(R"({"cmd":"device_view","seed":2})"), "seed2", notes);
    CHECK(a["animation"].dump() != b["animation"].dump() ||
          a["rays"].dump() != b["rays"].dump());
}

void test_faults() {
    const char* faults[] = {"none", "source_power_drop", "stage_desync",
                            "contamination_spike", "combined"};
    for (const char* fault : faults) {
        const std::string request =
            std::string("{\"cmd\":\"device_view\",\"time_tu\":1.5,\"seed\":11,\"fault\":\"") +
            fault + "\"}";
        json notes;
        const json result = parse_envelope(exec(request), fault, notes);
        CHECK(result.value("fault", std::string()) == fault);
        CHECK(result["rays"].size() == 21u);
        CHECK(result["metrics"].value("ray_count", -1) == 21);
        check_animation_shape(result["animation"], fault);
        const double intensity =
            result["animation"].value("intensity_factor", -1.0);
        CHECK(intensity >= 0.0 && intensity <= 1.0);
        if (std::string(fault) == "none") {
            CHECK(intensity == 1.0);
        }
    }
}

void expect_invalid(const std::string& request, const char* label,
                    const char* reason = nullptr) {
    const Reply reply = exec(request);
    CHECK(reply.code == EUV_ERR_INVALID_ARG);
    CHECK(!reply.error.empty());
    json document;
    try {
        document = json::parse(reply.json);
    } catch (...) {
        std::printf("FAIL %s: failure JSON 不可解析\n", label);
        ++g_failures;
        return;
    }
    CHECK(!document.value("ok", true));
    CHECK(!document.contains("result"));
    if (reason != nullptr && reply.error.find(reason) == std::string::npos) {
        std::printf("FAIL %s: reason '%s' not in error '%s'\n", label, reason,
                    reply.error.c_str());
        ++g_failures;
    }
}

void test_strict_errors() {
    struct Case {
        const char* request;
        const char* label;
        const char* reason;
    };
    const Case cases[] = {
        {"not json at all", "non_json", nullptr},
        {"[]", "non_object_array", nullptr},
        {"123", "non_object_number", nullptr},
        {"null", "non_object_null", nullptr},
        {"{}", "missing_cmd", nullptr},
        {R"({"cmd":"device_view",)", "truncated_json", nullptr},
        {R"({"cmd":"device_view","ray_count":4})", "ray_too_small", "ray_count"},
        {R"({"cmd":"device_view","ray_count":202})", "ray_too_large", "ray_count"},
        {R"({"cmd":"device_view","ray_count":21.5})", "ray_fraction", "ray_count"},
        {R"({"cmd":"device_view","ray_count":"21"})", "ray_string", "ray_count"},
        {R"({"cmd":"device_view","ray_count":true})", "ray_bool", "ray_count"},
        {R"({"cmd":"device_view","time_tu":NaN})", "time_nan", nullptr},
        {R"({"cmd":"device_view","time_tu":1e999})", "time_infinite", nullptr},
        {R"({"cmd":"device_view","time_tu":-1})", "time_negative", "time_tu"},
        {R"({"cmd":"device_view","time_tu":"0"})", "time_string", "time_tu"},
        {R"({"cmd":"device_view","seed":4294967296})", "seed_too_large", "seed"},
        {R"({"cmd":"device_view","seed":-1})", "seed_negative", "seed"},
        {R"({"cmd":"device_view","seed":"1"})", "seed_string", "seed"},
        {R"({"cmd":"device_view","fault":"bogus"})", "fault_unknown", "fault"},
        {R"({"cmd":"device_view","fault":1})", "fault_number", "fault"},
        {R"({"cmd":"device_view","config":[]})", "config_array", "config"},
        {R"({"cmd":"device_view","config":"x"})", "config_string", "config"},
        {R"({"cmd":"device_view","config":null})", "config_null", "config"},
        {R"({"cmd":"device_view","config":{"source":{"sigma":1.5}}})",
         "sigma_out_of_range", "source.sigma"},
        {R"({"cmd":"device_view","config":{"source":{"sigma":"0.7"}}})",
         "sigma_wrong_type", "source.sigma"},
        {R"({"cmd":"device_view","config":{"source":{"dose":0}}})",
         "dose_out_of_range", "source.dose"},
        {R"({"cmd":"device_view","config":{"optics":{"na":0.9}}})",
         "na_out_of_range", "optics.na"},
        {R"({"cmd":"device_view","config":{"resist":{"peb":{"diffusion_nm":31}}}})",
         "peb_out_of_range", "resist.peb.diffusion_nm"},
    };
    for (const Case& item : cases) {
        expect_invalid(item.request, item.label, item.reason);
    }
}

void test_existing_commands() {
    json notes;
    const Reply unknown = exec(R"({"cmd":"definitely_unknown_command"})");
    CHECK(unknown.code == EUV_ERR_NOT_IMPLEMENTED);
    CHECK(unknown.error.find("unknown command") != std::string::npos);

    const Reply scenario = exec(R"({"cmd":"scenario","fault":"none"})");
    const json scenario_result = parse_envelope(scenario, "scenario", notes);
    CHECK(scenario_result.value("status", std::string()) == "ok");
    CHECK(scenario_result["samples"].size() == 32u);
    CHECK(notes_contain(notes, "scenario"));

    const Reply simulate = exec(kSimulateRequest);
    const json simulate_result = parse_envelope(simulate, "simulate", notes);
    CHECK(simulate_result.value("status", std::string()) == "ok");
    CHECK(simulate_result.contains("aerial"));
}

// device_view 不得改变 "snapshots valid until next euv_exec" 契约。
void test_field_lifecycle() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }
    const char* raw = nullptr;
    CHECK(euv_exec(handle, kSimulateRequest, &raw) == EUV_OK);
    EuvField field = {nullptr, 0, 0, 0.0f, 0.0f};
    CHECK(euv_field(handle, "aerial", &field) == EUV_OK);
    CHECK(field.data != nullptr);

    CHECK(euv_exec(handle, kDefaultRequest, &raw) == EUV_OK);
    EuvField after = {nullptr, 0, 0, 0.0f, 0.0f};
    CHECK(euv_field(handle, "aerial", &after) == EUV_ERR_NOT_IMPLEMENTED);
    euv_destroy(handle);
}

void test_isolation_and_unknown_fields() {
    const std::string canonical =
        R"({"cmd":"device_view","time_tu":1.25,"ray_count":31,"seed":7,"fault":"combined"})";

    // 跨会话隔离：不同句柄上的同请求必须逐字节一致（无隐藏全局状态）。
    const Reply first = exec(canonical);
    const Reply second = exec(canonical);
    CHECK(first.code == EUV_OK);
    CHECK(second.code == EUV_OK);
    CHECK(first.json == second.json);

    // 跨命令隔离：同一句柄上夹入 simulate / scenario 后，device_view 结果不变。
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle >= 0) {
        const char* raw = nullptr;
        CHECK(euv_exec(handle, canonical.c_str(), &raw) == EUV_OK);
        const std::string before = raw != nullptr ? std::string(raw) : std::string();
        CHECK(euv_exec(handle, kSimulateRequest, &raw) == EUV_OK);
        CHECK(euv_exec(handle, R"({"cmd":"scenario","fault":"none"})", &raw) ==
              EUV_OK);
        CHECK(euv_exec(handle, canonical.c_str(), &raw) == EUV_OK);
        const std::string after = raw != nullptr ? std::string(raw) : std::string();
        CHECK(before == after);
        CHECK(after == first.json);
        euv_destroy(handle);
    }

    // 未知字段忽略：顶层与 config 内的未知字段不得改变结果。
    const std::string with_extras =
        R"({"cmd":"device_view","time_tu":1.25,"ray_count":31,"seed":7,"fault":"combined",)"
        R"("extra_top":123,"config":{"source":{"sigma":0.7,"unused":true},)"
        R"("optics":{"na":0.33,"unknown":[1,2]},"other":"ignored"}})";
    const Reply extras = exec(with_extras);
    CHECK(extras.code == EUV_OK);
    const Reply canonical_config = exec(
        R"({"cmd":"device_view","time_tu":1.25,"ray_count":31,"seed":7,"fault":"combined",)"
        R"("config":{"source":{"sigma":0.7},"optics":{"na":0.33}}})");
    CHECK(canonical_config.code == EUV_OK);
    CHECK(extras.json == canonical_config.json);

    // 新命令的 notes 不得泄漏到既有命令。
    json notes;
    const Reply simulate = exec(kSimulateRequest);
    const json simulate_result = parse_envelope(simulate, "simulate_notes", notes);
    CHECK(simulate_result.value("status", std::string()) == "ok");
    CHECK(!notes_contain(notes, "du/tu"));
    CHECK(!notes_contain(notes, "2D front view"));
}

}  // namespace

int main() {
    test_default_request();
    test_explicit_config();
    test_byte_reproducibility();
    test_seed_changes_result();
    test_faults();
    test_strict_errors();
    test_existing_commands();
    test_field_lifecycle();
    test_isolation_and_unknown_fields();

    if (g_failures != 0) {
        std::printf("test_device_view_command: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("test_device_view_command: all checks passed (teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
