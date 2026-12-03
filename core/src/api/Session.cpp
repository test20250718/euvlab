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
#include "Json.h"
#include "Result.h"

#include "Constants.h"
#include "Imaging.h"

#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <memory>
#include <sstream>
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

// PR1-09: the real (teaching-scale) imaging path replaces the PR0-07
// placeholder. Large sample arrays are never serialized into JSON (ADR-04);
// they are exposed through the euv_field("aerial", ...) snapshot instead.
std::string format_number(double value) {
    std::ostringstream stream;
    stream << std::setprecision(10) << (std::isfinite(value) ? value : 0.0);
    return stream.str();
}

int32_t command_simulate(EuvSession& session, const std::string& request,
                         std::string& out_body) {
    EuvJson document;
    if (!EuvJson::try_parse(request, document)) {
        session.set_last_error("simulate: malformed request JSON");
        return EUV_ERR_INVALID_ARG;
    }
    const EuvJson config = document.at("config");
    if (config.is_null()) {
        session.set_last_error("simulate: missing config object");
        return EUV_ERR_INVALID_ARG;
    }

    // Missing fields intentionally fall back to the physics modules'
    // teaching-scale defaults; no field is silently invented here.
    EuvMaskParams mask;
    EuvIlluminationParams illumination;
    EuvPupilParams pupil;
    EuvImagingParams imaging;

    const EuvJson mask_config = config.at("mask");
    mask.pitch_nm = mask_config.get_double(
        "pitch_nm", mask_config.get_double("pitch", mask.pitch_nm));
    mask.cd_nm = mask_config.get_double(
        "cd_nm", mask_config.get_double("cd", mask.cd_nm));

    const EuvJson source_config = config.at("source");
    const std::string shape = source_config.get_string("shape", "circle");
    if (shape == "annulus") {
        illumination.shape = EuvIlluminationShape::Annulus;
    } else if (shape == "dipole") {
        illumination.shape = EuvIlluminationShape::Dipole;
    } else {
        illumination.shape = EuvIlluminationShape::Circle;
    }
    illumination.sigma = source_config.get_double("sigma", illumination.sigma);

    const EuvJson optics_config = config.at("optics");
    pupil.na = optics_config.get_double("na", pupil.na);
    pupil.defocus_nm = optics_config.get_double(
        "defocus_nm", optics_config.get_double("defocus", pupil.defocus_nm));

    EuvAerialImage image(mask, illumination, pupil, imaging);
    const std::vector<double> aerial = image.intensity_nm();
    // 1D pattern: the y spacing equals the x spacing.
    session.field_store().store("aerial", aerial, image.width(), image.height(),
                                image.dx_nm(), image.dx_nm());

    double minimum = 0.0;
    double maximum = 0.0;
    double total = 0.0;
    if (!aerial.empty()) {
        minimum = aerial[0];
        maximum = aerial[0];
        for (double value : aerial) {
            const double safe = std::isfinite(value) ? value : 0.0;
            if (safe < minimum) {
                minimum = safe;
            }
            if (safe > maximum) {
                maximum = safe;
            }
            total += safe;
        }
    }
    const double mean = aerial.empty()
                            ? 0.0
                            : total / static_cast<double>(aerial.size());

    std::ostringstream body;
    body << "{\"status\":\"ok\""
         << ",\"fidelity_level\":\"" << EuvConstants::fidelity_level << "\""
         << ",\"width\":" << image.width()
         << ",\"height\":" << image.height()
         << ",\"dx_nm\":" << format_number(image.dx_nm())
         << ",\"aerial\":{\"min\":" << format_number(minimum)
         << ",\"max\":" << format_number(maximum)
         << ",\"mean\":" << format_number(mean) << "}"
         << ",\"notes\":[\"teaching-scale / non-engineering-grade\","
         << "\"thin-mask approximation at 13.5 nm EUV: absorber phase and "
            "3D mask effects are ignored; aerial image only, no resist or "
            "metrology (PR2)\"]}";
    out_body = body.str();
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
        // PR1-09: every euv_exec call invalidates previously exported
        // snapshots, including malformed/failed commands. This is the
        // frozen "valid until the next euv_exec" lifetime contract.
        field_store_.clear();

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
    try {
        if (name == nullptr || name[0] == '\0' || out == nullptr) {
            return EUV_ERR_INVALID_ARG;
        }
        EuvSession* session = find_session(handle);
        if (session == nullptr) {
            return EUV_ERR_INVALID_ARG;
        }
        if (!session->field_store().get(name, out)) {
            // Frozen choice for this card: an unknown snapshot name is
            // reported as NOT_IMPLEMENTED (there is no such exported field),
            // not INVALID_ARG -- the arguments themselves are well formed.
            session->set_last_error(std::string("euv_field: unknown field: ") + name);
            return EUV_ERR_NOT_IMPLEMENTED;
        }
        session->clear_last_error();
        return EUV_OK;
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
