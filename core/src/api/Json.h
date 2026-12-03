#pragma once

/*
 * PR0-04: thin C++ wrapper around the third-party header-only nlohmann/json
 * library (v3.11.3, 3rdparty/nlohmann/json.hpp). The library is a tool only;
 * it is not part of the core physics implementation.
 *
 * Naming boundary: every C++ type/function here uses the Euv prefix. The
 * frozen C ABI (core/include/euv/api.h) is unchanged by this card and must
 * never expose this class or any exception.
 *
 * Error policy (explicit contract):
 *   - parse() / parse_file() THROW EuvJsonError on malformed JSON or file IO
 *     failure. They are for C++-internal use only.
 *   - try_parse() / try_parse_file() return false on parse/IO failure and
 *     never throw; use these in code that borders the C ABI.
 *   - has() / get_string() / get_double() / get_int() / get_bool() / at()
 *     never throw: a missing key, a type mismatch, or a non-object node
 *     yields the supplied default value (or a null EuvJson for at()).
 *   - dump() never throws; if serialization fails it returns "{}".
 *
 * Do NOT let a throwing overload escape across the C ABI boundary. The
 * existing EuvSession::execute() already catches all exceptions; this card
 * deliberately does not modify Session.
 */

#include <nlohmann/json.hpp>

#include <exception>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

class EuvJsonError : public std::runtime_error {
public:
    explicit EuvJsonError(const std::string& message) : std::runtime_error(message) {}
};

class EuvJson {
public:
    EuvJson() = default;
    explicit EuvJson(nlohmann::json value) : value_(std::move(value)) {}

    // Throwing overloads: for C++-internal use only.
    static EuvJson parse(const std::string& text) {
        try {
            return EuvJson(nlohmann::json::parse(text));
        } catch (const std::exception& error) {
            throw EuvJsonError(std::string("JSON parse failed: ") + error.what());
        }
    }

    static EuvJson parse_file(const std::string& path) {
        std::ifstream stream(path.c_str(), std::ios::binary);
        if (!stream) {
            throw EuvJsonError("JSON file open failed: " + path);
        }
        std::ostringstream buffer;
        buffer << stream.rdbuf();
        if (stream.bad()) {
            throw EuvJsonError("JSON file read failed: " + path);
        }
        return parse(buffer.str());
    }

    // Non-throwing overloads: safe choice next to the C ABI boundary.
    static bool try_parse(const std::string& text, EuvJson& out) {
        try {
            out = parse(text);
            return true;
        } catch (...) {
            return false;
        }
    }

    static bool try_parse_file(const std::string& path, EuvJson& out) {
        try {
            out = parse_file(path);
            return true;
        } catch (...) {
            return false;
        }
    }

    bool has(const std::string& key) const {
        try {
            return value_.is_object() && value_.find(key) != value_.end();
        } catch (...) {
            return false;
        }
    }

    std::string get_string(const std::string& key,
                           const std::string& fallback = std::string()) const {
        try {
            return value_.is_object() ? value_.value(key, fallback) : fallback;
        } catch (...) {
            return fallback;
        }
    }

    double get_double(const std::string& key, double fallback = 0.0) const {
        try {
            return value_.is_object() ? value_.value(key, fallback) : fallback;
        } catch (...) {
            return fallback;
        }
    }

    int get_int(const std::string& key, int fallback = 0) const {
        try {
            return value_.is_object() ? value_.value(key, fallback) : fallback;
        } catch (...) {
            return fallback;
        }
    }

    bool get_bool(const std::string& key, bool fallback = false) const {
        try {
            return value_.is_object() ? value_.value(key, fallback) : fallback;
        } catch (...) {
            return fallback;
        }
    }

    // Returns a detached copy of a child node; a null EuvJson if absent.
    // Modifying the returned value does not modify the parent.
    EuvJson at(const std::string& key) const {
        try {
            if (!value_.is_object()) {
                return EuvJson();
            }
            const auto found = value_.find(key);
            return found == value_.end() ? EuvJson() : EuvJson(*found);
        } catch (...) {
            return EuvJson();
        }
    }

    bool is_null() const { return value_.is_null(); }
    bool is_object() const { return value_.is_object(); }
    const nlohmann::json& raw() const { return value_; }

    // Compact serialization; invalid UTF-8 is replaced rather than thrown.
    std::string dump() const {
        try {
            return value_.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        } catch (...) {
            return std::string("{}");
        }
    }

private:
    nlohmann::json value_;
};
