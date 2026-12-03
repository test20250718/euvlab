/*
 * PR0-03: session pool and command dispatch skeleton.
 * This translation unit implements the frozen C ABI in core/include/euv/api.h.
 * No third-party JSON library is used (that belongs to PR0-04).
 */

// Build the ABI implementation directly into the test executable: no import
// library is involved here, so the declarations must not be dllimport.
#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Session.h"

#include <cctype>
#include <cstdio>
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

std::string json_escape(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 2);
    for (unsigned char c : value) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(c));
                out += buffer;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    return out;
}

void write_failure(std::string& buffer, const std::string& error) {
    buffer = "{\"ok\":false,\"error\":\"" + json_escape(error) + "\"}";
}

int32_t command_version(EuvSession&, const std::string&, std::string& out_json) {
    out_json = "{\"ok\":true,\"result\":{\"version\":\"" + std::string(kVersion) + "\"}}";
    return EUV_OK;
}

const EuvCommandEntry kCommands[] = {
    {"version", &command_version}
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
            set_last_error("null command request");
            write_failure(last_result_, last_error_);
            return EUV_ERR_INVALID_ARG;
        }

        const std::string command = extract_command(json);
        if (command.empty()) {
            set_last_error("missing or malformed \"cmd\" field");
            write_failure(last_result_, last_error_);
            return EUV_ERR_INVALID_ARG;
        }

        EuvCommandHandler handler = find_command(command);
        if (handler == nullptr) {
            set_last_error("unknown command: " + command);
            write_failure(last_result_, last_error_);
            return EUV_ERR_NOT_IMPLEMENTED;
        }

        std::string reply;
        const int32_t status = handler(*this, std::string(json), reply);
        if (status != EUV_OK && last_error_.empty()) {
            set_last_error("command failed: " + command);
        }
        if (status == EUV_OK) {
            set_last_result(reply);
        } else {
            write_failure(last_result_, last_error_);
        }
        return status;
    } catch (...) {
        // Nothing may escape across the C ABI.
        try {
            set_last_error("internal error while executing command");
            write_failure(last_result_, last_error_);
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
