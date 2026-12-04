#ifndef EUVLAB_CORE_SRC_DYNAMICS_FAULTS_H_
#define EUVLAB_CORE_SRC_DYNAMICS_FAULTS_H_

/*
 * PR5-05: 故障注入与种子复现（教学级 L0 / 非工程级）。
 *
 * 精度话术：本实现是教学假设（source="assumption"）模型，不是机台真值；
 * 不声明物理精度等级，不声明实测地位，不承诺数值精度等级。
 * 三类故障（源功率跌落、失步、污染突变）均为教学抽象的时间窗口开关，
 * 时间单位 tu（timeline unit）不绑定真实物理秒。
 *
 * 自研实现，不引入第三方依赖；不使用 <random> / random_device / 时钟 /
 * 全局可变状态；无文件与网络 I/O，客户数据不上传。
 * 本卡不修改 PR5-01 时间轴、PR5-02 双台同步、PR5-03 剂量闭环与
 * PR5-04 漂移模型。
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/* 明确错误状态；失败时输出对象完全不变。 */
enum class EuvFaultStatus {
    Ok,
    InvalidArgument,
    InvalidOutput
};

/* 故障场景开关：None 无事件，Combined 三类全启用。 */
enum class EuvFaultKind {
    None,
    SourcePowerDrop,
    StageDesync,
    ContaminationSpike,
    Combined
};

/*
 * 全部参数均为教学假设（source="assumption"），默认值不来自任何机台测量。
 * seed 只参与自写 64 位整数混合，不调用随机数库。
 */
struct EuvFaultConfig {
    std::size_t sample_count = 32u;                    /* >= 2 */
    double sample_period_tu = 1.0;                     /* >= 0 且有限 */
    double source_drop_start = 10.0;                   /* >= 0 且有限 */
    double source_drop_duration = 5.0;                 /* > 0 且有限 */
    double source_drop_factor = 0.60;                  /* [0, 1] */
    double desync_start = 15.0;                        /* >= 0 且有限 */
    double desync_duration = 5.0;                      /* > 0 且有限 */
    double desync_offset = 0.50;                       /* >= 0 且有限（教学抽象位移） */
    double contamination_spike_start = 20.0;           /* >= 0 且有限 */
    double contamination_spike_duration = 4.0;         /* > 0 且有限 */
    double contamination_spike_factor = 0.60;          /* (0, 1] */
    std::uint32_t seed = 1u;
};

/* 故障事件：id 为固定 tag；magnitude 为配置幅值（不含抖动）。 */
struct EuvFaultEvent {
    std::string id;
    double time = 0.0;
    double magnitude = 0.0;
    double duration = 0.0;
};

/* 单个采样点；未启用的项严格保持默认值 1 / 0 / 1。 */
struct EuvFaultSample {
    double time = 0.0;
    double source_power_factor = 1.0;
    double sync_error = 0.0;
    double transmission_factor = 1.0;
    bool source_drop_active = false;
    bool desync_active = false;
    bool contamination_spike_active = false;
};

struct EuvFaultResult {
    std::vector<EuvFaultSample> samples;
    std::vector<EuvFaultEvent> events;
};

/* 稳定字符串名：ok / invalid_argument / invalid_output。 */
const char* euv_fault_status_name(EuvFaultStatus status);

/*
 * 稳定字符串名：none / source_power_drop / stage_desync /
 * contamination_spike / combined（非法 kind 为 unknown）。
 */
const char* euv_fault_kind_name(EuvFaultKind kind);

/*
 * 生成故障采样与事件。第 i 个样本 time(i) = i * sample_period_tu；
 * 事件实际 time = 配置 start + 由 (seed, tag) 决定的确定性起始抖动。
 * 非法配置、非法 kind 或空指针返回对应错误状态且 *out 完全不变；
 * 失败时若 error 非空则写入人类可读信息，成功时清空 *error。
 */
EuvFaultStatus euv_fault_run(
    const EuvFaultConfig& config,
    EuvFaultKind kind,
    EuvFaultResult* out,
    std::string* error);

/*
 * 返回单行故障脚本 JSON；含教学级标识、完整 config 对象与 events 数组。
 * 不校验配置合法性，只做描述性导出；不含任何肯定式精度话术。
 */
std::string euv_fault_script_json(
    const EuvFaultConfig& config,
    EuvFaultKind kind,
    const EuvFaultResult& result);

#endif  // EUVLAB_CORE_SRC_DYNAMICS_FAULTS_H_
