#pragma once
// Silenzio - Nn/PolicyRuntime.h : small helper shared by Aimbot/Triggerbot to
// cache a loaded PolicyRuntime per (model id, hash) pair and report fallback
// messages. Pure C++ (PolicyNet.h), no network, no Python.

#include "Silenzio/Nn/PolicyNet.h"
#include "Silenzio/Combat/AiSafety.h"

#include <string>

namespace Silenzio {
namespace Nn {

// Last model-load / fallback message from the runtime (shown in the settings
// block next to the model selectors).
inline std::string& LastMessage() {
    static std::string msg;
    return msg;
}

struct CachedPolicy {
    PolicyRuntime runtime;
    std::string key;
    std::string message;

    // Loads (or reuses) the model for the given config. Returns true only when
    // a valid model with matching hash is loaded; otherwise the caller keeps
    // the analytic path and `message` explains why (for logs/GUI).
    bool Ensure(const char* modelId, const char* expectedHash) {
        const std::string id = modelId ? modelId : "";
        const std::string h = expectedHash ? expectedHash : "";
        const std::string wantKey = id + "|" + h;
        if (wantKey == key && runtime.Loaded()) return true;
        key = wantKey;
        message.clear();
        runtime.Reset();
        std::string msg;
        const bool ok = LoadPolicyForConfig(runtime, modelId, expectedHash, msg);
        if (!ok) message = msg;
        return ok;
    }

    void Invalidate() {
        runtime.Reset();
        key.clear();
        message.clear();
    }
};

} // namespace Nn
} // namespace Silenzio
