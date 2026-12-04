#pragma once

/*
 * PR6-02：2D 几何基础（教学级 L0 / 非工程级）。
 *
 * 坐标约定：前视图 XZ 平面，x 水平、z 竖直；长度单位为教学抽象单位 du，
 * 不绑定 nm/m，也不接入真实机台参数。本文件不声明任何物理精度。
 *
 * 依赖边界：仅使用 C++ 标准库；不引入第三方几何库，不使用 <random>、时钟
 * 或全局可变状态。所有函数对相同输入逐位可复现。
 *
 * 接口微调说明：为覆盖“反射退化法线写 error”的验收要求，
 * euv_device_reflect 在建议的三参数形式之外增加可选 std::string* error
 * （默认 nullptr）；原有两参数调用方式保持不变。
 */

#include <cstddef>
#include <string>
#include <vector>

// 教学级数值容差。固定常量，无全局可变状态。
constexpr double kEuvDeviceGeometryEpsilon = 1.0e-9;

struct EuvDeviceVec2 {
    double x;
    double z;
};

struct EuvDeviceSegment {
    EuvDeviceVec2 a;
    EuvDeviceVec2 b;
};

EuvDeviceVec2 euv_device_vec_add(EuvDeviceVec2 a, EuvDeviceVec2 b);
EuvDeviceVec2 euv_device_vec_sub(EuvDeviceVec2 a, EuvDeviceVec2 b);
EuvDeviceVec2 euv_device_vec_scale(EuvDeviceVec2 v, double scale);
double euv_device_vec_length(EuvDeviceVec2 v);
EuvDeviceVec2 euv_device_vec_normalize(EuvDeviceVec2 v);

// 射线与线段求交。direction 按原样参与射线参数化：交点为 origin + t * direction，
// t 是相对于“传入 direction”的参数（direction 不必是单位向量）。
// 仅接受 t > kEuvDeviceGeometryEpsilon 的严格前向交点；端点算命中。
// 失败返回 false；若 error 非空则写可读原因，且不修改 point/t。
bool euv_device_ray_segment_intersect(
    EuvDeviceVec2 origin,
    EuvDeviceVec2 direction,
    const EuvDeviceSegment& segment,
    EuvDeviceVec2* point,
    double* t,
    std::string* error);

// 镜面反射：r = d - 2 * (d·n) * n，n 先归一化。
// 退化/非有限法线（或非法入射方向）返回原 direction，并在 error 中说明。
EuvDeviceVec2 euv_device_reflect(EuvDeviceVec2 direction,
                                 EuvDeviceVec2 normal,
                                 std::string* error = nullptr);

// 折线命中：points 按顺序组成 points.size()-1 条线段，返回所有线段中
// t 最小且严格前向的交点。点数 <2 或任一段退化/非有限均失败。
// 相同 t 时保留较早的线段索引。失败不修改 point/t/segment_index。
bool euv_device_polyline_hit(
    EuvDeviceVec2 origin,
    EuvDeviceVec2 direction,
    const std::vector<EuvDeviceVec2>& points,
    EuvDeviceVec2* point,
    std::size_t* segment_index,
    double* t,
    std::string* error);

// 点到线段最短距离。垂足在线段内取垂距，落在端点外取到最近端点的距离；
// 退化线段退化为点到端点距离。输入含 NaN/inf 时返回 NaN。
double euv_device_point_segment_distance(EuvDeviceVec2 point,
                                         const EuvDeviceSegment& segment);
