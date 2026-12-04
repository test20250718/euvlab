#pragma once

/*
 * PR6-03：前视图 XZ 教学设备布局与参数映射（教学级 L0 / 非工程级）。
 *
 * 坐标约定：x 水平、z 竖直，观察方向沿 Y；长度单位固定为 du（device unit），
 * 是纯教学抽象单位，不绑定 nm/m，也不接真实机台参数。本单元不声明物理精度。
 *
 * 边界：只构造布局与确定性 JSON；不追迹光线、不注册命令、不改 C ABI 函数签名，
 * 不改 EuvField 结构，也不修改 Session.cpp。复用 PR6-02 的 EuvDeviceVec2 与
 * euv_device_vec_* / euv_device_reflect，不重复实现几何基础。
 *
 * 不使用 <random>、时钟或全局可变状态；相同输入得到逐位相同的输出。
 */

#include "DeviceGeometry.h"
#include "Json.h"

#include <string>
#include <vector>

enum class EuvDeviceComponentKind {
    PointSource,
    DropletStream,
    LaserBeam,
    MirrorPolyline,
    MaskSegment,
    WaferSegment,
    Stage
};

struct EuvDeviceComponent {
    std::string id;
    EuvDeviceComponentKind kind = EuvDeviceComponentKind::PointSource;
    std::vector<EuvDeviceVec2> points;
    std::string label;
    std::string fidelity_level = "teaching_v0.1";
};

// 严格校验后保留的已知参数；未知配置字段忽略。单位仅为教学抽象：
// defocus_nm / peb_diffusion_nm 是配置里已有的数值，映射时按教学假设换算成 du，
// 或只写入 mapping 元数据，不产生物理尺寸声明。
struct EuvDeviceLayoutParams {
    double sigma = 0.7;
    double dose = 30.0;
    double na = 0.33;
    double defocus_nm = 0.0;
    double peb_diffusion_nm = 5.0;
};

struct EuvDeviceLayout {
    std::vector<EuvDeviceComponent> components;
    EuvDeviceVec2 source{-220.0, 0.0};
    double emission_half_angle_deg = 14.0;
    double dose_brightness_factor = 1.0;
    double projection_spread_du = 4.0;
    // 接口微调：保留映射输入，便于 to_json() 输出 peb 元数据；不改变几何锚点。
    EuvDeviceLayoutParams params;
};

// config 可为 nullptr（等同空对象）。只读取并严格校验以下已知字段：
//   source.sigma            number, finite, [0,1]
//   source.dose             number, finite, [1,100]
//   optics.na               number, finite, [0.1,0.6]
//   optics.defocus          number, finite, [-200,200]
//   resist.peb.diffusion_nm number, finite, [0,30]
// 未知字段一律忽略。已知字段类型错/非有限/越界 => false + 可读 error，不静默回退。
// 失败时绝不写 *out（避免部分结果被误用）；error 可为空指针表示不接收原因。
bool euv_device_build_layout(const nlohmann::json* config,
                             EuvDeviceLayout* out,
                             std::string* error);

// 确定性序列化：components + mapping。数值由 nlohmann/json 以最短往返形式输出，
// 可无损还原 double，等价于 17 位有效数字精度；points 为 [x,z] 数组。
std::string euv_device_layout_to_json(const EuvDeviceLayout& layout);
