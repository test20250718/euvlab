#include "DeviceSchema.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

namespace {

constexpr int kMinRayCount = 5;
constexpr int kMaxRayCount = 201;

EuvDeviceViewStatus fail(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
    return EuvDeviceViewStatus::InvalidArgument;
}

bool is_known_fault(const std::string& value) {
    return value == "none" ||
           value == "source_power_drop" ||
           value == "stage_desync" ||
           value == "contamination_spike" ||
           value == "combined";
}

bool read_time_tu(const nlohmann::json& node, double* value, std::string* error) {
    if (!node.is_number()) {
        fail(error, "字段 time_tu 必须是 JSON number");
        return false;
    }
    const double parsed = node.get<double>();
    if (!std::isfinite(parsed)) {
        fail(error, "字段 time_tu 必须是有限数");
        return false;
    }
    if (parsed < 0.0) {
        fail(error, "字段 time_tu 必须 >= 0");
        return false;
    }
    *value = parsed;
    return true;
}

bool read_ray_count(const nlohmann::json& node, int* value, std::string* error) {
    if (!node.is_number_integer()) {
        fail(error, "字段 ray_count 必须是 JSON integer");
        return false;
    }

    std::int64_t parsed = 0;
    if (node.is_number_unsigned()) {
        const std::uint64_t unsigned_value = node.get<std::uint64_t>();
        if (unsigned_value > static_cast<std::uint64_t>(kMaxRayCount)) {
            fail(error, "字段 ray_count 必须在 [5, 201] 内");
            return false;
        }
        parsed = static_cast<std::int64_t>(unsigned_value);
    } else {
        parsed = node.get<std::int64_t>();
    }

    if (parsed < static_cast<std::int64_t>(kMinRayCount) ||
        parsed > static_cast<std::int64_t>(kMaxRayCount)) {
        fail(error, "字段 ray_count 必须在 [5, 201] 内");
        return false;
    }
    *value = static_cast<int>(parsed);
    return true;
}

bool read_seed(const nlohmann::json& node,
               std::uint32_t* value,
               std::string* error) {
    if (!node.is_number_integer()) {
        fail(error, "字段 seed 必须是 JSON integer");
        return false;
    }

    const std::uint64_t max_seed =
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max());
    if (node.is_number_unsigned()) {
        const std::uint64_t parsed = node.get<std::uint64_t>();
        if (parsed > max_seed) {
            fail(error, "字段 seed 必须在 [0, 4294967295] 内");
            return false;
        }
        *value = static_cast<std::uint32_t>(parsed);
        return true;
    }

    const std::int64_t parsed = node.get<std::int64_t>();
    if (parsed < 0) {
        fail(error, "字段 seed 必须 >= 0");
        return false;
    }
    if (static_cast<std::uint64_t>(parsed) > max_seed) {
        fail(error, "字段 seed 必须在 [0, 4294967295] 内");
        return false;
    }
    *value = static_cast<std::uint32_t>(parsed);
    return true;
}

}  // namespace

EuvDeviceViewStatus euv_device_view_validate_request(
    const nlohmann::json& root,
    EuvDeviceViewRequest* out,
    std::string* error) {
    if (error == nullptr) {
        return EuvDeviceViewStatus::InvalidArgument;
    }
    error->clear();
    if (out == nullptr) {
        return fail(error, "输出指针 out 不能为空");
    }

    try {
        if (!root.is_object()) {
            return fail(error, "device_view 请求根节点必须是 JSON 对象");
        }

        const auto cmd = root.find("cmd");
        if (cmd == root.end()) {
            return fail(error, "缺少字段 cmd");
        }
        if (!cmd->is_string()) {
            return fail(error, "字段 cmd 必须是字符串");
        }
        if (cmd->get<std::string>() != "device_view") {
            return fail(error, "字段 cmd 必须等于 device_view");
        }

        EuvDeviceViewRequest parsed;

        if (root.contains("config")) {
            if (!root.at("config").is_object()) {
                return fail(error, "字段 config 必须是 JSON 对象");
            }
            parsed.has_config = true;
        }

        if (root.contains("time_tu") &&
            !read_time_tu(root.at("time_tu"), &parsed.time_tu, error)) {
            return EuvDeviceViewStatus::InvalidArgument;
        }

        if (root.contains("ray_count") &&
            !read_ray_count(root.at("ray_count"), &parsed.ray_count, error)) {
            return EuvDeviceViewStatus::InvalidArgument;
        }

        if (root.contains("seed") &&
            !read_seed(root.at("seed"), &parsed.seed, error)) {
            return EuvDeviceViewStatus::InvalidArgument;
        }

        if (root.contains("fault")) {
            const nlohmann::json& fault_node = root.at("fault");
            if (!fault_node.is_string()) {
                return fail(error, "字段 fault 必须是字符串");
            }
            const std::string fault = fault_node.get<std::string>();
            if (!is_known_fault(fault)) {
                return fail(error,
                            "字段 fault 必须是 "
                            "none|source_power_drop|stage_desync|"
                            "contamination_spike|combined 之一");
            }
            parsed.fault = fault;
        }

        *out = parsed;
        return EuvDeviceViewStatus::Ok;
    } catch (const std::exception& exception) {
        return fail(error,
                    std::string("device_view 请求校验捕获异常: ") +
                        exception.what());
    } catch (...) {
        return fail(error, "device_view 请求校验捕获未知异常");
    }
}
