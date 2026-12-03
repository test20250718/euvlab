#pragma once

/*
 * Session object behind the frozen integer-handle C ABI (PR0-03).
 *
 * A handle is an index into an internal pool of std::unique_ptr<EuvSession>.
 * Callers of the C ABI never see this type and never own the pointer.
 */

#include "FieldStore.h"

#include <atomic>
#include <cstdint>
#include <string>

class EuvSession {
public:
    EuvSession() = default;
    EuvSession(const EuvSession&) = delete;
    EuvSession& operator=(const EuvSession&) = delete;

    // Executes {"cmd":"...", ...}. Stores the JSON reply in last_result_ and
    // a human-readable failure message in last_error_. Does not throw.
    int32_t execute(const char* json);

    const std::string& last_error() const noexcept { return last_error_; }
    const std::string& last_result() const noexcept { return last_result_; }

    void set_last_error(const std::string& message) { last_error_ = message; }
    void set_last_result(const std::string& result) { last_result_ = result; }
    void clear_last_error() { last_error_.clear(); }

    // Cooperative cancellation flag only; no worker thread in this PR.
    void cancel() noexcept { cancel_requested_.store(true); }
    bool is_cancelled() const noexcept { return cancel_requested_.load(); }

    // PR1-09: named snapshots exported via euv_field(). execute() clears
    // this store before dispatching every command.
    EuvFieldStore& field_store() noexcept { return field_store_; }
    const EuvFieldStore& field_store() const noexcept { return field_store_; }

private:
    std::string last_error_;
    std::string last_result_;
    std::atomic<bool> cancel_requested_{false};
    EuvFieldStore field_store_;
};
