#pragma once

/*
 * PR6-04：前视图 XZ 教学光线追迹（教学级 L0 / 非工程级）。
 *
 * 坐标约定：x 水平、z 竖直，观察方向沿 Y；长度单位固定为 du（device unit），
 * 是纯教学抽象单位，不绑定 nm/m，也不接真实机台参数。intensity 是教学相对
 * 值，不是真实 EUV 功率或多层膜反射率。本单元不声明物理精度。
 *
 * 边界：复用 PR6-01/02/03 的契约、几何与布局；不注册命令、不改 C ABI、
 * 不改 EuvField、不修改 Session.cpp。不使用 <random>、时钟或全局可变状态；
 * 相同输入逐字段可复现。
 *
 * 接口说明：ray_count 采用 double 而非 int，以便在入口处显式拒绝 NaN、
 * 非整数与越界值；合法取值是 [5,201] 内的整数，JSON 输出仍为整数。
 * config 保留扩展位：可为 nullptr 或 JSON object；本卡只校验类型，
 * 不读取任何字段（扇形角/亮度/投影宽度均来自 layout）。
 */

#include "DeviceGeometry.h"
#include "DeviceLayout.h"
#include "Json.h"

#include <string>
#include <vector>

struct EuvDeviceRay {
    int id = 0;                        // 0-based，按扇形采样顺序
    std::vector<EuvDeviceVec2> points; // 起点 + 各段折点，单位 du
    double intensity = 0.0;            // 教学相对值 [0,1]
    int bounces = 0;                   // 实际执行的反射次数（0..5）
    std::string terminated_reason;     // wafer_hit | missed | mask_absorbed
};

struct EuvDeviceHit {
    int ray_id = 0;
    EuvDeviceVec2 point;               // 晶圆命中点，单位 du
    double intensity = 0.0;            // 教学相对值 [0,1]
};

struct EuvDeviceTraceResult {
    std::vector<EuvDeviceRay> rays;
    std::vector<EuvDeviceHit> hits;
    double throughput = 0.0;           // hits / rays，教学相对量
    double uniformity = 0.0;           // 命中分箱均匀度，教学相对量
};

// 失败时写可读 error 且不修改 *out；成功清空 error。
bool euv_device_trace_rays(const EuvDeviceLayout& layout,
                           double ray_count,
                           const nlohmann::json* config,
                           EuvDeviceTraceResult* out,
                           std::string* error);

// 确定性序列化：rays / hits / metrics 顺序与字段固定，逐字节可复现。
std::string euv_device_trace_to_json(const EuvDeviceTraceResult& result);
