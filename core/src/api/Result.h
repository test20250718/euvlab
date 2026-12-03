#pragma once

/*
 * PR0-06: unified error code messages and result JSON envelope.
 *
 * This is a C++-internal utility. Nothing in this header crosses the frozen
 * C ABI in core/include/euv/api.h; C++ names use the Euv prefix and all
 * exceptions are absorbed inside the implementation.
 */

#include <cstdint>
#include <string>
#include <vector>

class EuvResult {
public:
    // Frozen error code -> stable message. EUV_OK maps to the empty string;
    // codes outside the frozen enum map to "unknown error".
    static std::string error_message(int32_t code);

    // {"ok":true,"result":<body>,"notes":[...]}
    // result_json_body must be a JSON body (object/array/...). If it is not
    // parseable JSON it is embedded as a JSON string so the envelope stays
    // valid JSON.
    static std::string success(const std::string& result_json_body,
                               const std::vector<std::string>& notes = {});

    // {"ok":false,"error":"<message>","notes":[...]}
    // message = error_message(code) + ": " + detail when detail is non-empty.
    static std::string failure(int32_t code, const std::string& detail,
                               const std::vector<std::string>& notes = {});

    // Reads the "error" field from a result JSON. Returns false when the
    // input is not JSON, is not an object, or has no string "error" field.
    static bool error_of(const std::string& json, std::string& out_error);
};
