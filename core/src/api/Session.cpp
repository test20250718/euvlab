/*
 * PR0-03 session pool / command dispatch skeleton, extended by PR0-06 with the
 * unified EuvResult result JSON envelope. This translation unit implements the
 * frozen C ABI in core/include/euv/api.h; that header is unchanged.
 */

// Build the ABI implementation directly into the test executable: no import
// library is involved here, so the declarations must not be dllimport.
#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Session.h"
#include "Result.h"

#include <cctype>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {

const char kVersion[] = "0.1.0-pr0";
const char kEmpty[] = "";

using EuvCommandHandler = int32_t (*)(EuvSession&, const std::string&, std::string&);

struct EuvCommandEntry {
    const char* name;
    EuvCommandHandler handler;
};

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Deliberately minimal extraction of `"cmd":"name"`; real JSON parsing is PR0-04.
std::string extract_command(const char* json) {
    const std::string text(json);
    const std::string key("\"cmd\"");
    size_t pos = text.find(key);
    if (pos == std::string::npos) {
        return std::string();
    }
    pos += key.size();
    while (pos < text.size() && is_space(text[pos])) {
        ++pos;
    }
    if (pos >= text.size() || text[pos] != ':') {
        return std::string();
    }
    ++pos;
    while (pos < text.size() && is_space(text[pos])) {
        ++pos;
    }
    if (pos >= text.size() || text[pos] != '"') {
        return std::string();
    }
    ++pos;
    const size_t end = text.find('"', pos);
    if (end == std::string::npos) {
        return std::string();
    }
    return text.substr(pos, end - pos);
}

// PR0-06: build the failure JSON first, then read the error text back from
// that same JSON. euv_last_error() and the JSON "error" field are therefore
// identical by construction.
int32_t report_failure(EuvSession& session, int32_t code, const std::string& detail) {
    const std::string json = EuvResult::failure(code, detail);
    std::string message;
    if (!EuvResult::error_of(json, message)) {
        message = EuvResult::error_message(code);
    }
    session.set_last_result(json);
    session.set_last_error(message);
    return code;
}

int32_t command_version(EuvSession&, const std::string&, std::string& out_body) {
    out_body = "{\"version\":\"" + std::string(kVersion) + "\"}";
    return EUV_OK;
}

// PR0-07: placeholder simulate command on the shared dispatch path. The CLI,
// GUI and tests all reach this same handler through euv_exec. A simple key
// lookup is enough here; no new JSON parsing dependency is introduced.
int32_t command_simulate(EuvSession&, const std::string& request, std::string& out_body) {
    if (request.find("\"config\"") == std::string::npos) {
        return EUV_ERR_INVALID_ARG;
    }
    out_body = "{\"status\":\"placeholder\",\"fidelity_level\":\"L0\","
               "\"notes\":[\"physics not implemented; PR1+\"]}";
    return EUV_OK;
}

const EuvCommandEntry kCommands[] = {
    {"version", &command_version},
    {"simulate", &command_simulate}
};

EuvCommandHandler find_command(const std::string& name) {
    for (const EuvCommandEntry& entry : kCommands) {
        if (name == entry.name) {
            return entry.handler;
        }
    }
    return nullptr;
}

std::vector<std::unique_ptr<EuvSession>>& session_pool() {
    static std::vector<std::unique_ptr<EuvSession>> pool;
    return pool;
}

EuvSession* find_session(int32_t handle) {
    if (handle < 0) {
        return nullptr;
    }
    std::vector<std::unique_ptr<EuvSession>>& pool = session_pool();
    const size_t index = static_cast<size_t>(handle);
    if (index >= pool.size()) {
        return nullptr;
    }
    return pool[index].get();
}

}  // namespace

int32_t EuvSession::execute(const char* json) {
    try {
        last_error_.clear();
        last_result_.clear();

        if (json == nullptr) {
            return report_failure(*this, EUV_ERR_INVALID_ARG, "null command request");
        }

        const std::string command = extract_command(json);
        if (command.empty()) {
            return report_failure(*this, EUV_ERR_INVALID_ARG,
                                  "missing or malformed \"cmd\" field");
        }

        EuvCommandHandler handler = find_command(command);
        if (handler == nullptr) {
            return report_failure(*this, EUV_ERR_NOT_IMPLEMENTED,
                                  "unknown command: " + command);
        }

        std::string reply;
        const int32_t status = handler(*this, std::string(json), reply);
        if (status != EUV_OK) {
            const std::string detail = last_error_.empty()
                                           ? std::string("command failed: ") + command
                                           : last_error_;
            return report_failure(*this, status, detail);
        }
        set_last_result(EuvResult::success(reply));
        return status;
    } catch (...) {
        // Nothing may escape across the C ABI.
        try {
            report_failure(*this, EUV_ERR_INTERNAL,
                           "internal error while executing command");
        } catch (...) {
        }
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API int32_t euv_create(void) {
    try {
        std::vector<std::unique_ptr<EuvSession>>& pool = session_pool();
        for (size_t i = 0; i < pool.size(); ++i) {
            if (!pool[i]) {
                pool[i].reset(new EuvSession());
                return static_cast<int32_t>(i);
            }
        }
        if (pool.size() >= static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
            return EUV_ERR_INTERNAL;
        }
        pool.emplace_back(new EuvSession());
        return static_cast<int32_t>(pool.size() - 1);
    } catch (...) {
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API void euv_destroy(int32_t handle) {
    try {
        if (handle < 0) {
            return;
        }
        std::vector<std::unique_ptr<EuvSession>>& pool = session_pool();
        const size_t index = static_cast<size_t>(handle);
        if (index < pool.size()) {
            pool[index].reset();  // slot stays available for reuse
        }
    } catch (...) {
        // No exception may escape across the C ABI.
    }
}

extern "C" EUV_API int32_t euv_exec(int32_t handle, const char* json, const char** result) {
    if (result != nullptr) {
        *result = kEmpty;
    }
    try {
        EuvSession* session = find_session(handle);
        if (session == nullptr) {
            return EUV_ERR_INVALID_ARG;
        }
        const int32_t status = session->execute(json);
        if (result != nullptr) {
            *result = session->last_result().c_str();
        }
        return status;
    } catch (...) {
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API int32_t euv_field(int32_t handle, const char* name, EuvField* out) {
    (void)name;
    (void)out;
    try {
        EuvSession* session = find_session(handle);
        if (session == nullptr) {
            return EUV_ERR_INVALID_ARG;
        }
        session->set_last_error("euv_field is not implemented yet (PR1-09)");
        return EUV_ERR_NOT_IMPLEMENTED;
    } catch (...) {
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API int32_t euv_cancel(int32_t handle) {
    try {
        EuvSession* session = find_session(handle);
        if (session == nullptr) {
            return EUV_ERR_INVALID_ARG;
        }
        session->cancel();
        return EUV_OK;
    } catch (...) {
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API const char* euv_last_error(int32_t handle) {
    try {
        EuvSession* session = find_session(handle);
        return session == nullptr ? kEmpty : session->last_error().c_str();
    } catch (...) {
        return kEmpty;
    }
}

extern "C" EUV_API const char* euv_version(void) {
    return kVersion;
}
