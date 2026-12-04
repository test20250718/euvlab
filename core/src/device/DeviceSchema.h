#pragma once

/*
 * PR6-01：device_view 请求契约（冻结版）。
 *
 * 教学级 L0 / 非工程级：本单元只做 JSON 字段类型、范围与稳定枚举校验，
 * 不生成光路、不注册命令、不接入真实机台参数，也不声明任何精度等级。
 * 长度单位为教学单位 du，时间单位为教学单位 tu；二者均为抽象教学单位。
 *
 * 边界：C ABI 函数签名与 EuvField 结构不在本卡内改动；本校验器只在 C++
 * 内部返回 EuvDeviceViewStatus，不直接写 C ABI 错误码。
 */

#include "Json.h"

#include <cstdint>
#include <string>

enum class EuvDeviceViewStatus {
    Ok,
    InvalidArgument
};

struct EuvDeviceViewRequest {
    double time_tu = 0.0;
    std::uint32_t seed = 1u;
    int ray_count = 21;
    std::string fault = "none";
    bool has_config = false;
};

// 严格校验 root；仅成功时保证 *out 有效。失败时写入可读 *error，
// 且绝不修改 *out，避免调用方误用部分解析结果。
EuvDeviceViewStatus euv_device_view_validate_request(
    const nlohmann::json& root,
    EuvDeviceViewRequest* out,
    std::string* error);
