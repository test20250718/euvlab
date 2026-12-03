/*
 * PR0-06: unified error codes and result JSON envelope.
 *
 * C++-internal tool only: no type or exception from this file crosses the
 * frozen C ABI (core/include/euv/api.h). All functions absorb exceptions and
 * return safe fallback values. EuvJson is used for parsing, escaping and
 * serialization; key order is fixed to the documented envelope layout.
 */

#include "Result.h"

#include <euv/api.h>

#include "Json.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string>

namespace {

// JSON string literal with proper escaping (quotes, backslashes, control
// characters) produced by EuvJson's serializer.
std::string json_string(const std::string& value) {
    try {
        return EuvJson(nlohmann::json(value)).dump();
    } catch (...) {
        return std::string("\"unknown error\"");
    }
}

std::string notes_array(const std::vector<std::string>& notes) {
    std::string out("[");
    for (std::size_t i = 0; i < notes.size(); ++i) {
        if (i != 0) {
            out += ',';
        }
        out += json_string(notes[i]);
    }
    out += ']';
    return out;
}

}  // namespace

std::string EuvResult::error_message(int32_t code) {
    try {
        switch (code) {
        case EUV_OK:
            return std::string();
        case EUV_ERR_INVALID_ARG:
            return std::string("invalid argument");
        case EUV_ERR_NOT_IMPLEMENTED:
            return std::string("not implemented");
        case EUV_ERR_IO:
            return std::string("io error");
        case EUV_ERR_DIVERGENCE:
            return std::string("numerical divergence");
        case EUV_ERR_CANCELLED:
            return std::string("cancelled");
        case EUV_ERR_INTERNAL:
            return std::string("internal error");
        default:
            return std::string("unknown error");
        }
    } catch (...) {
        return std::string("unknown error");
    }
}

std::string EuvResult::success(const std::string& result_json_body,
                               const std::vector<std::string>& notes) {
    try {
        EuvJson parsed;
        const std::string body = EuvJson::try_parse(result_json_body, parsed)
                                     ? parsed.dump()
                                     : json_string(result_json_body);
        return std::string("{\"ok\":true,\"result\":") + body +
               ",\"notes\":" + notes_array(notes) + "}";
    } catch (...) {
        return std::string("{\"ok\":true,\"result\":{},\"notes\":[]}");
    }
}

std::string EuvResult::failure(int32_t code, const std::string& detail,
                               const std::vector<std::string>& notes) {
    try {
        std::string message = error_message(code);
        if (!detail.empty()) {
            message += ": ";
            message += detail;
        }
        return std::string("{\"ok\":false,\"error\":") + json_string(message) +
               ",\"notes\":" + notes_array(notes) + "}";
    } catch (...) {
        return std::string("{\"ok\":false,\"error\":\"unknown error\",\"notes\":[]}");
    }
}

bool EuvResult::error_of(const std::string& json, std::string& out_error) {
    try {
        EuvJson document;
        if (!EuvJson::try_parse(json, document) || !document.has("error")) {
            return false;
        }
        const nlohmann::json& raw = document.raw();
        const auto found = raw.find("error");
        if (found == raw.end() || !found->is_string()) {
            return false;
        }
        out_error = found->get<std::string>();
        return true;
    } catch (...) {
        return false;
    }
}
