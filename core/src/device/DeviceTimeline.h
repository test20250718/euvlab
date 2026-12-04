#pragma once

/*
 * PR6-05：液滴/脉冲时序与故障联动（教学级 L0 / 非工程级）。
 *
 * 平面仍为前视图 XZ；du 是纯教学长度单位（不绑定 nm/m），tu 是纯教学
 * 抽象时间单位（不绑定物理秒）。本单元只把 PR6-04 的布局与追迹结果按
 * 教学时序做可复现的状态推进，不注册命令、不改 C ABI、不改 EuvField、
 * 不修改 Session.cpp，也不替代 PR5 的故障统计模型。
 *
 * 不使用 <random>、时钟或全局可变状态：抖动只由 (seed, sample_index)
 * 经自写 FNV-1a + splitmix64 风格位混合得到，相同输入逐字段可复现。
 */

#include "DeviceLayout.h"
#include "DeviceRayTrace.h"

#include <cstdint>
#include <string>

// 动画状态：教学相对量，不表示真实机台时序或真实功率。
struct EuvDeviceAnimation {
    double droplet_z_du = 0.0;       // 锡滴当前 Z（教学标记点），单位 du
    double laser_phase = 0.0;        // [0,1) 激光脉冲相位
    bool laser_pulse_on = false;     // 相位是否处于脉冲窗口
    double stage_offset_x_du = 0.0;  // 平台 X 偏移（时间基线 + 故障附加），单位 du
    double intensity_factor = 1.0;   // 教学相对强度因子 [0,1]
    std::string fault = "none";      // 五个故障枚举之一
};

// 可配置系数（教学假设）。默认值为 euv_device_apply_timeline 使用的常量。
// 所有系数必须是有限非负数是合法输入：周期或系数为 0 时对应效应关闭，
// 即使故障开关打开也不得伪造故障（不除零、不回退到非零默认值）。
struct EuvDeviceTimelineConfig {
    double droplet_period_tu = 2.0;          // 锡滴 Z 循环周期，tu
    double droplet_span_du = 70.0;           // 锡滴 Z 半幅，du
    double droplet_jitter_du = 4.0;          // 按样本混合得到的 Z 抖动半幅，du
    double laser_period_tu = 0.5;            // 激光相位周期，tu
    double laser_phase_jitter = 0.02;        // 相位抖动半幅，无量纲
    double laser_pulse_window = 0.12;        // 脉冲窗口占空比 [0,1]
    double stage_period_tu = 4.0;            // 平台基线运动周期，tu
    double stage_baseline_amplitude_du = 2.0;  // 平台时间基线幅度，du
    double stage_desync_amplitude_du = 2.25;   // 失步附加偏移上限，du
    double source_drop_strength = 0.45;      // 光源功率下降强度 [0,1]
    double contamination_strength = 0.35;    // 污染尖峰强度 [0,1]
};

// 默认配置入口。time_tu 必须有限且 >= 0；fault 必须是
// none|source_power_drop|stage_desync|contamination_spike|combined 之一。
// 成功：原地更新 layout（仅 stage 折线 X）、trace（仅 rays/hits 强度）、
// animation（全部字段），清空 error；失败：写可读中文 error，且不写任何
// 输出参数（layout / trace / animation 保持调用前状态）。
bool euv_device_apply_timeline(double time_tu,
                               std::uint32_t seed,
                               const std::string& fault,
                               EuvDeviceLayout* layout,
                               EuvDeviceTraceResult* trace,
                               EuvDeviceAnimation* animation,
                               std::string* error);

// 与默认入口等价，但允许注入 EuvDeviceTimelineConfig（nullptr 等同默认配置）。
// 用于显式验证"零周期/零系数"边界；不改变组件拓扑。
bool euv_device_apply_timeline_ex(double time_tu,
                                  std::uint32_t seed,
                                  const std::string& fault,
                                  const EuvDeviceTimelineConfig* config,
                                  EuvDeviceLayout* layout,
                                  EuvDeviceTraceResult* trace,
                                  EuvDeviceAnimation* animation,
                                  std::string* error);

// 确定性序列化：字段集合与顺序固定，逐字节可复现；布尔值输出 JSON true/false。
std::string euv_device_animation_to_json(const EuvDeviceAnimation& animation);
