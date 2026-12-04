/*
 * PR0-03 unit tests for the session pool and command dispatch skeleton.
 * No test framework is used; CHECK increments a failure counter.
 */

#define EUV_API_EXPORTS
#include <euv/api.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

// PR3-06: 多线程压力测试会并发写失败计数，使用 atomic 避免测试自身引入数据竞争。
std::atomic<int> g_failures{0};

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                       \
        }                                                                       \
    } while (false)

bool contains(const char* text, const char* needle) {
    return text != nullptr && std::strstr(text, needle) != nullptr;
}

void test_version() {
    const char* version = euv_version();
    CHECK(version != nullptr);
    CHECK(version != nullptr && version[0] != '\0');
}

void test_unknown_command() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);

    const char* result = nullptr;
    const int32_t status = euv_exec(handle, "{\"cmd\":\"no_such_command\"}", &result);
    CHECK(status == EUV_ERR_NOT_IMPLEMENTED);
    CHECK(contains(result, "\"ok\":false"));
    CHECK(contains(result, "no_such_command"));
    CHECK(contains(euv_last_error(handle), "no_such_command"));

    euv_destroy(handle);
}

void test_supported_command() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);

    const char* result = nullptr;
    const int32_t status = euv_exec(handle, "{\"cmd\":\"version\"}", &result);
    CHECK(status == EUV_OK);
    CHECK(contains(result, "\"ok\":true"));
    CHECK(contains(result, "version"));
    CHECK(euv_last_error(handle) != nullptr);
    CHECK(euv_last_error(handle)[0] == '\0');

    euv_destroy(handle);
}

void test_invalid_requests() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);

    const char* result = nullptr;
    CHECK(euv_exec(handle, nullptr, &result) == EUV_ERR_INVALID_ARG);
    CHECK(euv_exec(handle, "{\"other\":1}", &result) == EUV_ERR_INVALID_ARG);

    euv_destroy(handle);
}

void test_field_and_cancel() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);

    EuvField field = {nullptr, 0, 0, 0.0f, 0.0f};
    CHECK(euv_field(handle, "aerial", &field) == EUV_ERR_NOT_IMPLEMENTED);
    CHECK(euv_cancel(handle) == EUV_OK);

    euv_destroy(handle);
}

void test_invalid_handle() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    euv_destroy(handle);

    const char* result = nullptr;
    CHECK(euv_exec(handle, "{\"cmd\":\"version\"}", &result) == EUV_ERR_INVALID_ARG);
    CHECK(euv_cancel(handle) == EUV_ERR_INVALID_ARG);
    CHECK(euv_exec(-1, "{\"cmd\":\"version\"}", &result) == EUV_ERR_INVALID_ARG);
    CHECK(euv_exec(handle + 1000, "{\"cmd\":\"version\"}", &result) == EUV_ERR_INVALID_ARG);
    CHECK(euv_last_error(handle) != nullptr);
    CHECK(euv_last_error(handle)[0] == '\0');
    euv_destroy(handle);  // double destroy must be safe
}

void test_slot_reuse() {
    const int max_handles = 100;
    int32_t handles[100] = {0};

    for (int i = 0; i < max_handles; ++i) {
        handles[i] = euv_create();
        CHECK(handles[i] >= 0);
    }
    for (int i = 0; i < max_handles; ++i) {
        for (int j = 0; j < i; ++j) {
            CHECK(handles[i] != handles[j]);
        }
    }

    for (int i = 0; i < max_handles; ++i) {
        euv_destroy(handles[i]);
    }

    for (int i = 0; i < max_handles; ++i) {
        const int32_t reused = euv_create();
        CHECK(reused >= 0 && reused < max_handles);  // reused freed slots
        const char* result = nullptr;
        CHECK(euv_exec(reused, "{\"cmd\":\"version\"}", &result) == EUV_OK);
        euv_destroy(reused);
    }
}

/// PR3-06 回归：UI worker 与并行测试会同时调用 C ABI，会话池必须线程安全。
void test_concurrent_session_pool() {
    constexpr int kThreads = 8;
    constexpr int kRounds = 40;
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([kRounds]() {
            for (int r = 0; r < kRounds; ++r) {
                const int32_t handle = euv_create();
                CHECK(handle >= 0);
                const char* result = nullptr;
                CHECK(euv_exec(handle, "{\"cmd\":\"version\"}", &result) == EUV_OK);
                CHECK(contains(result, "version"));
                CHECK(euv_cancel(handle) == EUV_OK);
                euv_destroy(handle);
            }
        });
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
}

/// cancel 与 exec 来自不同线程时不应使用悬空会话指针。
void test_concurrent_cancel_and_exec() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    std::thread canceller([handle]() {
        for (int i = 0; i < 200; ++i) {
            euv_cancel(handle);
        }
    });
    for (int i = 0; i < 200; ++i) {
        const char* result = nullptr;
        CHECK(euv_exec(handle, "{\"cmd\":\"version\"}", &result) == EUV_OK);
    }
    canceller.join();
    euv_destroy(handle);
}

}  // namespace

int main() {
    test_version();
    test_unknown_command();
    test_supported_command();
    test_invalid_requests();
    test_field_and_cancel();
    test_invalid_handle();
    test_slot_reuse();
    test_concurrent_session_pool();
    test_concurrent_cancel_and_exec();

    if (g_failures != 0) {
        std::printf("test_session: %d failure(s)\n", g_failures.load());
        return 1;
    }
    std::printf("test_session: all checks passed\n");
    return 0;
}
