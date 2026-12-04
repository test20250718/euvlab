/*
 * PR5-01 单元测试：固定步长时间轴、稳定事件队列、确定性重放。
 * 独立 main + CHECK 风格；不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证排序、重放、步长独立性与明确失败状态；
 * 不声明物理精度等级，不声明实测地位，客户数据不上传。
 */

#include "Timeline.h"

#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                       \
        }                                                                       \
    } while (false)

bool same_event(const EuvTimelineEvent& left, const EuvTimelineEvent& right) {
    return left.time == right.time && left.sequence == right.sequence &&
           left.id == right.id && left.payload == right.payload;
}

void enqueue_sample_events(EuvTimeline& timeline) {
    /* 故意乱序入队；期望 trace 只按 (time, sequence) 决定。 */
    CHECK(timeline.enqueue("t100", 1.00, "p100") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("t005", 0.05, "p005") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("t070", 0.70, "p070") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("t025", 0.25, "p025") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("t095", 0.95, "p095") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("t030", 0.30, "p030") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("t050", 0.50, "p050") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("t020", 0.20, "p020") == EuvTimelineStatus::Ok);
}

void expect_sample_trace(const std::vector<EuvTimelineEvent>& events) {
    CHECK(events.size() == 8u);
    if (events.size() != 8u) {
        return;
    }
    const char* expected_ids[8] = {
        "t005", "t020", "t025", "t030", "t050", "t070", "t095", "t100"};
    const char* expected_payloads[8] = {
        "p005", "p020", "p025", "p030", "p050", "p070", "p095", "p100"};
    const double expected_times[8] = {
        0.05, 0.20, 0.25, 0.30, 0.50, 0.70, 0.95, 1.00};
    for (std::size_t i = 0u; i < 8u; ++i) {
        CHECK(events[i].id == expected_ids[i]);
        CHECK(events[i].payload == expected_payloads[i]);
        CHECK(events[i].time == expected_times[i]);
    }
    for (std::size_t i = 1u; i < events.size(); ++i) {
        CHECK(events[i].time >= events[i - 1u].time);
    }
}

void enqueue_boundary_events(EuvTimeline& timeline) {
    /* 0.3 步长会在 0.899999... 处差一点没到 0.90，是浮点边界对抗样例。 */
    CHECK(timeline.enqueue("d060", 0.60, "D") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("a090", 0.90, "A") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("b120", 1.20, "B") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("c150", 1.50, "C") == EuvTimelineStatus::Ok);
}

void expect_boundary_trace(const std::vector<EuvTimelineEvent>& events) {
    CHECK(events.size() == 4u);
    if (events.size() != 4u) {
        return;
    }
    const char* expected_ids[4] = {"d060", "a090", "b120", "c150"};
    const double expected_times[4] = {0.60, 0.90, 1.20, 1.50};
    for (std::size_t i = 0u; i < 4u; ++i) {
        CHECK(events[i].id == expected_ids[i]);
        CHECK(events[i].time == expected_times[i]);
    }
}

void test_awkward_step_boundary_independence() {
    EuvTimeline timeline;
    CHECK(timeline.set_step(0.3) == EuvTimelineStatus::Ok);
    enqueue_boundary_events(timeline);
    CHECK(timeline.advance_to(2.0) == EuvTimelineStatus::Ok);
    const std::vector<EuvTimelineEvent> fine_trace =
        timeline.processed_events();
    expect_boundary_trace(fine_trace);

    /* 0.7 步长的边界集合与 0.3 完全不同，但逻辑 trace 必须逐字段一致。 */
    CHECK(timeline.set_step(0.7) == EuvTimelineStatus::Ok);
    CHECK(timeline.replay_to(2.0) == EuvTimelineStatus::Ok);
    const std::vector<EuvTimelineEvent>& coarse_trace =
        timeline.processed_events();
    CHECK(coarse_trace.size() == fine_trace.size());
    if (coarse_trace.size() == fine_trace.size()) {
        for (std::size_t i = 0u; i < fine_trace.size(); ++i) {
            CHECK(same_event(fine_trace[i], coarse_trace[i]));
        }
    }
}

void test_basic_order_and_stable_same_time() {
    EuvTimeline timeline;
    CHECK(timeline.set_step(0.25) == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("late", 0.75, "p3") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("early", 0.25, "p1") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("same_b", 0.50, "b") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("same_a", 0.50, "a") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("zero", 0.00, "z") == EuvTimelineStatus::Ok);
    CHECK(timeline.event_count() == 5u);
    CHECK(timeline.pending_count() == 5u);

    CHECK(timeline.advance_to(1.0) == EuvTimelineStatus::Ok);
    CHECK(timeline.current_time() == 1.0);
    CHECK(timeline.pending_count() == 0u);

    const std::vector<EuvTimelineEvent>& events = timeline.processed_events();
    CHECK(events.size() == 5u);
    if (events.size() == 5u) {
        CHECK(events[0u].id == "zero");
        CHECK(events[1u].id == "early");
        CHECK(events[2u].id == "same_b");
        CHECK(events[3u].id == "same_a");
        CHECK(events[4u].id == "late");
        CHECK(events[0u].payload == "z");
        CHECK(events[1u].payload == "p1");
        CHECK(events[2u].payload == "b");
        CHECK(events[3u].payload == "a");
        CHECK(events[4u].payload == "p3");
        /* 同一时刻保持插入序：same_b 先入队，sequence 必须更小。 */
        CHECK(events[2u].sequence < events[3u].sequence);
        for (std::size_t i = 1u; i < events.size(); ++i) {
            CHECK(events[i].time >= events[i - 1u].time);
        }
    }
}

void test_step_independence() {
    EuvTimeline timeline;
    CHECK(timeline.set_step(0.1) == EuvTimelineStatus::Ok);
    enqueue_sample_events(timeline);
    CHECK(timeline.advance_to(1.0) == EuvTimelineStatus::Ok);
    CHECK(timeline.current_time() == 1.0);

    const std::vector<EuvTimelineEvent> fine_step_trace =
        timeline.processed_events();
    expect_sample_trace(fine_step_trace);

    /* 同一事件集换步长重放：逻辑 trace 必须逐字段一致。 */
    CHECK(timeline.set_step(0.25) == EuvTimelineStatus::Ok);
    CHECK(timeline.replay_to(1.0) == EuvTimelineStatus::Ok);
    CHECK(timeline.current_time() == 1.0);
    const std::vector<EuvTimelineEvent>& coarse_step_trace =
        timeline.processed_events();
    CHECK(coarse_step_trace.size() == fine_step_trace.size());
    if (coarse_step_trace.size() == fine_step_trace.size()) {
        for (std::size_t i = 0u; i < fine_step_trace.size(); ++i) {
            CHECK(same_event(fine_step_trace[i], coarse_step_trace[i]));
        }
    }
}

void test_replay_same_step() {
    EuvTimeline timeline;
    CHECK(timeline.set_step(0.2) == EuvTimelineStatus::Ok);
    enqueue_sample_events(timeline);
    CHECK(timeline.advance_to(1.0) == EuvTimelineStatus::Ok);
    const std::vector<EuvTimelineEvent> first_trace =
        timeline.processed_events();
    expect_sample_trace(first_trace);

    CHECK(timeline.reset() == EuvTimelineStatus::Ok);
    CHECK(timeline.current_time() == 0.0);
    CHECK(timeline.processed_events().empty());
    CHECK(timeline.pending_count() == first_trace.size());
    CHECK(timeline.event_count() == first_trace.size());

    CHECK(timeline.advance_to(1.0) == EuvTimelineStatus::Ok);
    const std::vector<EuvTimelineEvent>& replayed = timeline.processed_events();
    CHECK(replayed.size() == first_trace.size());
    if (replayed.size() == first_trace.size()) {
        for (std::size_t i = 0u; i < first_trace.size(); ++i) {
            CHECK(same_event(first_trace[i], replayed[i]));
        }
    }
}

void test_event_at_zero() {
    EuvTimeline timeline;
    CHECK(timeline.set_step(0.5) == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("zero", 0.0, "z") == EuvTimelineStatus::Ok);
    CHECK(timeline.advance_to(0.0) == EuvTimelineStatus::Ok);
    CHECK(timeline.current_time() == 0.0);
    CHECK(timeline.processed_events().size() == 1u);
    if (timeline.processed_events().size() == 1u) {
        CHECK(timeline.processed_events()[0u].id == "zero");
        CHECK(timeline.processed_events()[0u].payload == "z");
    }
}

void test_invalid_inputs() {
    EuvTimeline timeline;
    CHECK(timeline.set_step(0.25) == EuvTimelineStatus::Ok);
    CHECK(timeline.set_step(-0.1) == EuvTimelineStatus::InvalidStep);
    CHECK(timeline.set_step(0.0) == EuvTimelineStatus::InvalidStep);
    CHECK(timeline.set_step(std::numeric_limits<double>::quiet_NaN()) ==
          EuvTimelineStatus::InvalidStep);
    CHECK(timeline.set_step(std::numeric_limits<double>::infinity()) ==
          EuvTimelineStatus::InvalidStep);
    CHECK(timeline.step() == 0.25);

    CHECK(timeline.enqueue("", 0.1, "x") == EuvTimelineStatus::EmptyId);
    CHECK(timeline.enqueue("nan", std::numeric_limits<double>::quiet_NaN(),
                           "x") == EuvTimelineStatus::InvalidTime);
    CHECK(timeline.enqueue("inf", std::numeric_limits<double>::infinity(),
                           "x") == EuvTimelineStatus::InvalidTime);
    CHECK(timeline.enqueue("neg", -0.1, "x") ==
          EuvTimelineStatus::InvalidTime);
    CHECK(timeline.pending_count() == 0u);
    CHECK(timeline.event_count() == 0u);
    CHECK(timeline.processed_events().empty());

    CHECK(timeline.advance_to(-1.0) == EuvTimelineStatus::InvalidEndTime);
    CHECK(timeline.advance_to(std::numeric_limits<double>::quiet_NaN()) ==
          EuvTimelineStatus::InvalidEndTime);
    CHECK(timeline.current_time() == 0.0);
    CHECK(timeline.processed_events().empty());

    CHECK(timeline.enqueue("valid", 0.5, "p") == EuvTimelineStatus::Ok);
    CHECK(timeline.advance_to(0.5) == EuvTimelineStatus::Ok);
    CHECK(timeline.processed_events().size() == 1u);
    CHECK(timeline.advance_to(0.25) == EuvTimelineStatus::InvalidEndTime);
    CHECK(timeline.current_time() == 0.5);
    CHECK(timeline.processed_events().size() == 1u);
    CHECK(timeline.replay_to(-1.0) == EuvTimelineStatus::InvalidEndTime);
    CHECK(timeline.current_time() == 0.5);
    CHECK(timeline.processed_events().size() == 1u);
}

void test_invalid_enqueue_does_not_consume_sequence() {
    EuvTimeline timeline;
    CHECK(timeline.set_step(1.0) == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("first", 0.10, "p1") == EuvTimelineStatus::Ok);
    CHECK(timeline.enqueue("", 0.20, "bad") == EuvTimelineStatus::EmptyId);
    CHECK(timeline.enqueue("nan", std::numeric_limits<double>::quiet_NaN(),
                           "bad") == EuvTimelineStatus::InvalidTime);
    CHECK(timeline.enqueue("second", 0.30, "p2") == EuvTimelineStatus::Ok);
    CHECK(timeline.event_count() == 2u);
    CHECK(timeline.advance_to(1.0) == EuvTimelineStatus::Ok);

    const std::vector<EuvTimelineEvent>& events = timeline.processed_events();
    CHECK(events.size() == 2u);
    if (events.size() == 2u) {
        CHECK(events[0u].id == "first");
        CHECK(events[1u].id == "second");
        /* 两次非法入队不得消耗 sequence，否则第二事件序号会变成 3。 */
        CHECK(events[0u].sequence == 0u);
        CHECK(events[1u].sequence == 1u);
    }
}

void test_step_once_overflow_keeps_time() {
    EuvTimeline timeline;
    CHECK(timeline.set_step(std::numeric_limits<double>::max()) ==
          EuvTimelineStatus::Ok);
    CHECK(timeline.step_once() == EuvTimelineStatus::Ok);
    const double at_max = timeline.current_time();
    CHECK(at_max == std::numeric_limits<double>::max());
    CHECK(timeline.step_once() == EuvTimelineStatus::InvalidTime);
    CHECK(timeline.current_time() == at_max);
    CHECK(timeline.processed_events().empty());
}

void test_status_names() {
    CHECK(std::string(euv_timeline_status_name(EuvTimelineStatus::Ok)) == "ok");
    CHECK(std::string(euv_timeline_status_name(EuvTimelineStatus::InvalidStep)) ==
          "invalid_step");
    CHECK(std::string(euv_timeline_status_name(EuvTimelineStatus::InvalidTime)) ==
          "invalid_time");
    CHECK(std::string(euv_timeline_status_name(EuvTimelineStatus::EmptyId)) ==
          "empty_id");
    CHECK(std::string(
              euv_timeline_status_name(EuvTimelineStatus::InvalidEndTime)) ==
          "invalid_end_time");
}

}  // namespace

int main() {
    test_basic_order_and_stable_same_time();
    test_step_independence();
    test_awkward_step_boundary_independence();
    test_replay_same_step();
    test_event_at_zero();
    test_invalid_inputs();
    test_invalid_enqueue_does_not_consume_sequence();
    test_step_once_overflow_keeps_time();
    test_status_names();

    if (g_failures != 0) {
        std::printf("test_timeline: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_timeline: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
