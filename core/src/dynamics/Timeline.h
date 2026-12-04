#ifndef EUVLAB_CORE_SRC_DYNAMICS_TIMELINE_H_
#define EUVLAB_CORE_SRC_DYNAMICS_TIMELINE_H_

/*
 * PR5-01 时间轴与事件调度（教学级 L0 / 非工程级）。
 *
 * 精度话术：本实现是教学级 L0 / 非工程级的教学假设（assumption）模型；
 * 不声明物理精度等级，不声明实测地位，不承诺数值精度等级。
 * 时间单位 tu（timeline unit）：教学抽象时间单位，不绑定真实物理秒；
 * 调用方自行解释 tu 与业务时间的映射。
 *
 * 本卡只做固定步长推进、按时间稳定排序的事件队列、确定性重放；
 * 不含双台同步、剂量闭环、漂移、故障注入与 UI（PR5-02 及以后）。
 * 不引入第三方库，不复制或移植任何外部项目代码；状态全部显式，无全局状态、
 * 无随机数、无时钟读取；客户数据不上传。
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/*
 * 单条事件。sequence 由 Timeline::enqueue 在入队时单调分配，调用方不得手写；
 * 同一时刻按 sequence（即插入序）稳定排序，避免不稳定排序导致重放差异。
 * payload 可为空串，表示无载荷；Timeline 不解析 payload 内容。
 */
struct EuvTimelineEvent {
    double time = 0.0;            /* 有限且 >= 0，单位 tu（教学假设） */
    std::uint64_t sequence = 0u;  /* 入队时分配的稳定序号 */
    std::string id;               /* 非空稳定 ID */
    std::string payload;          /* 可选载荷；空串=无载荷 */
};

/* 明确错误状态；非法输入不修改对象状态、不产生伪事件、不抛异常。 */
enum class EuvTimelineStatus {
    Ok,
    InvalidStep,
    InvalidTime,
    EmptyId,
    InvalidEndTime
};

const char* euv_timeline_status_name(EuvTimelineStatus status);

/*
 * EuvTimeline —— 教学级 L0 / 非工程级固定步长时间轴。
 *
 * 触发规则（逐字约定，详见 docs/dynamics/timeline_v0.1.md）：
 *   1. advance_to(end) 先校验；非法直接返回，不改状态；
 *   2. 先处理当前时刻已到期（time <= current_time）的事件；
 *   3. 随后以固定 step 逐步推进，最后一步截短以精确落在 end；
 *   4. 每个新边界 t 上，按 (time, sequence) 顺序取出所有 time <= t 的 pending
 *      事件，写入 processed；事件记录的 time 仍是“计划时间”，不是边界时间；
 *   5. 逻辑 trace 只由 (time, sequence, id, payload) 构成，与 step 无关。
 *
 * 非法输入约定：step 非有限或 <= 0 -> InvalidStep；事件 time 非有限或 < 0
 * -> InvalidTime；id 空串 -> EmptyId；end_time 非有限或 < 当前时间
 * -> InvalidEndTime。失败时对象状态不变。
 */
class EuvTimeline {
public:
    /* 默认 step=1.0 tu（教学假设）。需要别的值请用 set_step 取得状态返回。 */
    EuvTimeline();

    double step() const;
    double current_time() const;

    /* 修改固定步长；非法值返回 InvalidStep，step 保持不变。 */
    EuvTimelineStatus set_step(double step);

    /* 入队；sequence 在成功后单调分配，事件按时间稳定插入队列。 */
    EuvTimelineStatus enqueue(const std::string& id, double time,
                              const std::string& payload = std::string());

    /* 精确推进一个固定步长；不可用于改变 step。 */
    EuvTimelineStatus step_once();

    /* 推进到 end_time（含起点到期事件）；最后一步可截短。 */
    EuvTimelineStatus advance_to(double end_time);

    /*
     * 保留 step 与入队事件集，清空运行态：t=0，pending 恢复为源事件集，
     * processed 清空；next_sequence_ 不回退。
     */
    EuvTimelineStatus reset();

    /* reset() + advance_to(end_time)：同一事件集确定性重放。 */
    EuvTimelineStatus replay_to(double end_time);

    /* 当前运行的逻辑 trace（按触发顺序）与队列状态。 */
    const std::vector<EuvTimelineEvent>& processed_events() const;
    std::size_t pending_count() const;
    std::size_t event_count() const;

private:
    void flush_due_events();

    double step_;
    double current_time_;
    std::uint64_t next_sequence_;
    std::vector<EuvTimelineEvent> source_events_;  /* 稳定排序后的入队全集 */
    std::vector<EuvTimelineEvent> pending_;        /* 当前运行未触发 */
    std::vector<EuvTimelineEvent> processed_;      /* 当前运行逻辑 trace */
};

#endif  // EUVLAB_CORE_SRC_DYNAMICS_TIMELINE_H_
