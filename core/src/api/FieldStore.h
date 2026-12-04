#ifndef EUVLAB_CORE_SRC_API_FIELDSTORE_H_
#define EUVLAB_CORE_SRC_API_FIELDSTORE_H_

/*
 * PR1-09: per-session named field snapshots exported through euv_field().
 *
 * FROZEN LIFETIME CONTRACT (core/include/euv/api.h, task card section 2):
 *   The `data` pointer returned by euv_field() points into this store's
 *   internal float buffer. It stays valid ONLY until the next euv_exec()
 *   call, which clears the store. Callers MUST copy the data immediately;
 *   retaining the pointer across another euv_exec() is undefined behavior.
 *
 * The snapshot intentionally carries float samples (the frozen EuvField C
 * ABI uses `const float*`) even though the physics chain uses double.
 */

#include <euv/api.h>

#include <map>
#include <string>
#include <vector>

class EuvFieldStore {
public:
    // Copies double samples into an internal row-major float buffer and
    // records width/height/pitch. Replaces any previous snapshot with the
    // same name. Physical spacing is stored in nanometres.
    // NaN is preserved on purpose (PR4-02 fit_compare: no measured point at
    // that dose grid cell); UI callers must skip non-finite values.
    void store(const std::string& name,
               const std::vector<double>& values,
               int width,
               int height,
               double dx_nm,
               double dy_nm);

    // On a hit, fills `out` with a pointer to the internal buffer and the
    // recorded geometry, then returns true. Returns false for a null `out`
    // or an unknown name; `out` is untouched on a miss.
    bool get(const std::string& name, EuvField* out) const;

    // Invalidates every snapshot. EuvSession::execute() calls this at the
    // top of every command so a snapshot never outlives the euv_exec that
    // produced it.
    void clear() { entries_.clear(); }

private:
    struct EuvFieldEntry {
        std::vector<float> data;
        int width = 0;
        int height = 0;
        float dx_nm = 0.0f;
        float dy_nm = 0.0f;
    };

    std::map<std::string, EuvFieldEntry> entries_;
};

#endif  // EUVLAB_CORE_SRC_API_FIELDSTORE_H_
