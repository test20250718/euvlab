/*
 * PR1-09 implementation of the per-session field snapshot store.
 * No exceptions are thrown deliberately; the ABI boundary in Session.cpp
 * still catches everything as a final safety net.
 */

#include "FieldStore.h"

#include <cmath>
#include <limits>

void EuvFieldStore::store(const std::string& name,
                          const std::vector<double>& values,
                          int width,
                          int height,
                          double dx_nm,
                          double dy_nm) {
    EuvFieldEntry entry;
    entry.data.reserve(values.size());
    for (double value : values) {
        // Physics outputs are clamped to [0,1]; keep the ABI float array
        // finite even if an upstream numeric path degrades.
        const double safe = std::isfinite(value) ? value : 0.0;
        entry.data.push_back(static_cast<float>(safe));
    }
    entry.width = width;
    entry.height = height;
    entry.dx_nm = static_cast<float>(std::isfinite(dx_nm)
                                         ? dx_nm
                                         : 0.0);
    entry.dy_nm = static_cast<float>(std::isfinite(dy_nm)
                                         ? dy_nm
                                         : 0.0);
    entries_[name] = entry;
}

bool EuvFieldStore::get(const std::string& name, EuvField* out) const {
    if (out == nullptr) {
        return false;
    }
    const std::map<std::string, EuvFieldEntry>::const_iterator found =
        entries_.find(name);
    if (found == entries_.end()) {
        return false;
    }
    const EuvFieldEntry& entry = found->second;
    out->data = entry.data.empty() ? nullptr : entry.data.data();
    out->width = static_cast<int32_t>(entry.width);
    out->height = static_cast<int32_t>(entry.height);
    out->dx_nm = entry.dx_nm;
    out->dy_nm = entry.dy_nm;
    return true;
}
