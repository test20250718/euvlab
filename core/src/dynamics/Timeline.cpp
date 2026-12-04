/*
 * PR5-01: 固定步长时间轴与稳定事件队列（教学级 L0 / 非工程级）。
 *
 * 精度话术：本实现是教学级 L0 / 非工程级的教学假设（assumption）模型，
 * 不声明物理精度等级，不声明实测地位，不承诺数值精度等级。
 * 全部逻辑自研，不引入第三方库，不复制/移植任何外部项目代码。
 * 不修改任何既有模块，不做 PR5-02 及后续卡内容；客户数据不上传。
 */

#include "Timeline.h"

#include <algorithm>
#include <cmath>

namespace {

/*
 * 稳定插入：upper_bound 返回第一个 time 大于待插入时间的元素位置，
 * 因此同时间事件保持插入序，不依赖 std::sort 的稳定性。
 */
void insert_stable(std::vector<EuvTimelineEvent>& events,
                   const EuvTimelineEvent& event) {
    const auto position = std::upper_bound(
        events.begin(), events.end(), event.time,
        [](double value, const EuvTimelineEvent& existing) {
            return value < existing.time;
        });
    events.insert(position, event);
}

}  // namespace

EuvTimeline::EuvTimeline()
    : step_(1.0), current_time_(0.0), next_sequence_(0u) {
    /* 1.0 tu 是教学假设默认值；显式步长请通过 set_step 获取错误状态。 */
}

double EuvTimeline::step() const {
    return step_;
}

double EuvTimeline::current_time() const {
    return current_time_;
}

EuvTimelineStatus EuvTimeline::set_step(double step) {
    if (!std::isfinite(step) || step <= 0.0) {
        return EuvTimelineStatus::InvalidStep;
    }
    step_ = step;
    return EuvTimelineStatus::Ok;
}

EuvTimelineStatus EuvTimeline::enqueue(const std::string& id, double time,
                                       const std::string& payload) {
    if (id.empty()) {
        return EuvTimelineStatus::EmptyId;
    }
    if (!std::isfinite(time) || time < 0.0) {
        return EuvTimelineStatus::InvalidTime;
    }

    EuvTimelineEvent event;
    event.time = time;
    event.sequence = next_sequence_++;
    event.id = id;
    event.payload = payload;
    insert_stable(source_events_, event);
    insert_stable(pending_, event);
    return EuvTimelineStatus::Ok;
}

void EuvTimeline::flush_due_events() {
    while (!pending_.empty() && pending_.front().time <= current_time_) {
        processed_.push_back(pending_.front());
        pending_.erase(pending_.begin());
    }
}

EuvTimelineStatus EuvTimeline::step_once() {
    const double next = current_time_ + step_;
    if (!std::isfinite(next) || next <= current_time_) {
        return EuvTimelineStatus::InvalidTime;
    }
    current_time_ = next;
    flush_due_events();
    return EuvTimelineStatus::Ok;
}

EuvTimelineStatus EuvTimeline::advance_to(double end_time) {
    if (!std::isfinite(end_time) || end_time < current_time_) {
        return EuvTimelineStatus::InvalidEndTime;
    }
    const double initial_span = end_time - current_time_;
    if (!std::isfinite(initial_span)) {
        return EuvTimelineStatus::InvalidEndTime;
    }

    /* 先清空当前时刻已到期事件，使 time=0 事件在 advance_to(0) 也会触发。 */
    flush_due_events();
    while (current_time_ < end_time) {
        const double remaining = end_time - current_time_;
        if (!std::isfinite(remaining) || remaining <= 0.0) {
            break;
        }
        if (step_ < remaining) {
            const double next = current_time_ + step_;
            if (!std::isfinite(next) || next <= current_time_) {
                return EuvTimelineStatus::InvalidTime;
            }
            current_time_ = next;
        } else {
            /* 最后一步截短：保证终点精确一致，不改变事件相对顺序。 */
            current_time_ = end_time;
        }
        flush_due_events();
    }
    return EuvTimelineStatus::Ok;
}

EuvTimelineStatus EuvTimeline::reset() {
    current_time_ = 0.0;
    pending_ = source_events_;
    processed_.clear();
    return EuvTimelineStatus::Ok;
}

EuvTimelineStatus EuvTimeline::replay_to(double end_time) {
    if (!std::isfinite(end_time) || end_time < 0.0) {
        return EuvTimelineStatus::InvalidEndTime;
    }
    const EuvTimelineStatus reset_status = reset();
    if (reset_status != EuvTimelineStatus::Ok) {
        return reset_status;
    }
    return advance_to(end_time);
}

const std::vector<EuvTimelineEvent>& EuvTimeline::processed_events() const {
    return processed_;
}

std::size_t EuvTimeline::pending_count() const {
    return pending_.size();
}

std::size_t EuvTimeline::event_count() const {
    return source_events_.size();
}

const char* euv_timeline_status_name(EuvTimelineStatus status) {
    switch (status) {
        case EuvTimelineStatus::Ok:
            return "ok";
        case EuvTimelineStatus::InvalidStep:
            return "invalid_step";
        case EuvTimelineStatus::InvalidTime:
            return "invalid_time";
        case EuvTimelineStatus::EmptyId:
            return "empty_id";
        case EuvTimelineStatus::InvalidEndTime:
            return "invalid_end_time";
    }
    return "unknown";
}
