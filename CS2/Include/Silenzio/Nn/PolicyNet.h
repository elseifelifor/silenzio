#pragma once
// Silenzio - Nn/PolicyNet.h : runtime policy network (section 10).
//
// Pure C++17, header-only, no Python and no network. A compact shared visual/
// temporal encoder is represented by a small deterministic MLP with three
// output heads (aim delta, recoil delta, trigger logit) plus optional FiLM
// style adapters. Weights live in a `.slznet` text manifest:
//
//   SLZNET 1
//   arch policy_mlp_v1
//   schema 1
//   version 1
//   style average_pro
//   dims 12 16
//   weights <293 space separated float32 values>
//   adapter <style_id> <32 space separated float32 values>   (optional)
//   hash <8-char FNV1a-32 of the little-endian float32 weights>
//
// The loader validates the schema, dimensions, finite weights and hash.
// Any invalid model fails closed and the caller keeps the analytic path.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace Silenzio {
namespace Nn {

constexpr int kPolicyIn = 12;
constexpr int kPolicyHidden = 16;
constexpr int kPolicyAimOut = 2;
constexpr int kPolicyRecoilOut = 2;
constexpr int kPolicyTriggerOut = 1;
constexpr int kPolicyWeightCount =
    kPolicyHidden * kPolicyIn + kPolicyHidden +
    kPolicyAimOut * kPolicyHidden + kPolicyAimOut +
    kPolicyRecoilOut * kPolicyHidden + kPolicyRecoilOut +
    kPolicyTriggerOut * kPolicyHidden + kPolicyTriggerOut; // 293
constexpr int kPolicyAdapterCount = kPolicyHidden * 2;     // gamma + beta
constexpr int kPolicySchema = 1;

inline uint32_t PolicyFnv1aBytes(const void* data, std::size_t bytes) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

inline std::string PolicyHashWeights(const std::vector<float>& weights) {
    // Hash canonical little-endian float32 bytes. This is deterministic across
    // hosts and matches the Python trainer export.
    std::vector<unsigned char> bytes;
    bytes.reserve(weights.size() * 4);
    for (float f : weights) {
        uint32_t u = 0;
        std::memcpy(&u, &f, sizeof(u));
        bytes.push_back(static_cast<unsigned char>(u & 0xFFu));
        bytes.push_back(static_cast<unsigned char>((u >> 8) & 0xFFu));
        bytes.push_back(static_cast<unsigned char>((u >> 16) & 0xFFu));
        bytes.push_back(static_cast<unsigned char>((u >> 24) & 0xFFu));
    }
    char b[16];
    std::snprintf(b, sizeof(b), "%08x", PolicyFnv1aBytes(bytes.data(), bytes.size()));
    return b;
}

struct PolicyAdapter {
    std::string styleId;
    float gamma[kPolicyHidden]{};
    float beta[kPolicyHidden]{};
};

struct PolicyModel {
    int schema = 0;
    int version = 0;
    std::string arch;
    std::string baseStyle;
    int inDim = 0;
    int hiddenDim = 0;
    std::string hash;
    std::string sourceId;
    std::vector<float> weights;
    std::vector<PolicyAdapter> adapters;

    bool Loaded() const {
        return schema == kPolicySchema &&
               arch == "policy_mlp_v1" &&
               inDim == kPolicyIn &&
               hiddenDim == kPolicyHidden &&
               static_cast<int>(weights.size()) == kPolicyWeightCount;
    }

    void Reset() {
        schema = 0; version = 0; arch.clear(); baseStyle.clear();
        inDim = hiddenDim = 0; hash.clear(); sourceId.clear();
        weights.clear(); adapters.clear();
    }

    // Parses manifest text. On failure `out` is untouched and `error` explains why.
    static bool ParseText(const std::string& text, PolicyModel& out, std::string& error) {
        PolicyModel m;
        std::string reportedHash;
        bool sawHeader = false, sawArch = false, sawDims = false, sawWeights = false;
        std::istringstream ss(text);
        std::string line;
        while (std::getline(ss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            std::istringstream ls(line);
            std::string key;
            ls >> key;
            if (key == "SLZNET") {
                int v = 0;
                if (!(ls >> v) || v != 1) { error = "unsupported .slznet header version"; return false; }
                sawHeader = true;
            } else if (key == "arch") {
                ls >> m.arch;
                sawArch = true;
            } else if (key == "schema") {
                ls >> m.schema;
            } else if (key == "version") {
                ls >> m.version;
            } else if (key == "style") {
                ls >> m.baseStyle;
            } else if (key == "dims") {
                (void)(ls >> m.inDim >> m.hiddenDim);
                sawDims = true;
            } else if (key == "hash") {
                ls >> reportedHash;
            } else if (key == "weights") {
                m.weights.clear();
                float f = 0.f;
                while (ls >> f) m.weights.push_back(f);
                sawWeights = true;
            } else if (key == "adapter") {
                PolicyAdapter a{};
                ls >> a.styleId;
                bool ok = !a.styleId.empty();
                for (int i = 0; i < kPolicyHidden && ok; ++i)
                    if (!(ls >> a.gamma[i])) ok = false;
                for (int i = 0; i < kPolicyHidden && ok; ++i)
                    if (!(ls >> a.beta[i])) ok = false;
                if (!ok) { error = "invalid style adapter in .slznet"; return false; }
                m.adapters.push_back(a);
            }
            // Unknown manifest keys (metrics, config, dates) are ignored.
        }
        if (!sawHeader) { error = "missing SLZNET header"; return false; }
        if (!sawArch || m.arch != "policy_mlp_v1") { error = "unsupported or missing arch"; return false; }
        if (m.schema != kPolicySchema) { error = "unsupported policy schema"; return false; }
        if (!sawDims || m.inDim != kPolicyIn || m.hiddenDim != kPolicyHidden) {
            error = "dimension mismatch in .slznet manifest"; return false;
        }
        if (!sawWeights || static_cast<int>(m.weights.size()) != kPolicyWeightCount) {
            error = "weight count mismatch in .slznet manifest"; return false;
        }
        for (float f : m.weights) {
            if (!std::isfinite(f)) { error = "non-finite weight in .slznet"; return false; }
        }
        for (const auto& a : m.adapters) {
            for (int i = 0; i < kPolicyHidden; ++i) {
                if (!std::isfinite(a.gamma[i]) || !std::isfinite(a.beta[i])) {
                    error = "non-finite style adapter in .slznet"; return false;
                }
            }
        }
        if (reportedHash.empty()) { error = "missing weight hash in .slznet"; return false; }
        const std::string actualHash = PolicyHashWeights(m.weights);
        if (reportedHash != actualHash) {
            error = "weight hash mismatch (corrupt or modified model)";
            return false;
        }
        m.hash = actualHash;
        out = m;
        error.clear();
        return true;
    }

    static bool LoadFile(const std::string& path, PolicyModel& out, std::string& error) {
        std::ifstream in(path, std::ios::binary);
        if (!in) { error = "model file not found: " + path; return false; }
        std::ostringstream ss;
        ss << in.rdbuf();
        if (!in.good() && !in.eof()) { error = "failed to read model file"; return false; }
        PolicyModel m;
        if (!ParseText(ss.str(), m, error)) return false;
        m.sourceId = path;
        out = m;
        return true;
    }
};

// Runtime observation fed to the policy. All fields are already normalized /
// finite inputs; missing game state simply leaves them at zero.
struct PolicyInput {
    float targetDx = 0.f;          // normalized screen x offset (right +)
    float targetDy = 0.f;          // normalized screen y offset (down +)
    float targetVisible = 0.f;     // 1 only for a currently visible enemy target
    float targetAngleDeg = 0.f;
    float targetDistance = 0.f;
    float recoilPitch = 0.f;       // current punch / residual recoil
    float recoilYaw = 0.f;
    float shots = 0.f;
    float dt = 0.f;
    float prevAimX = 0.f;
    float prevAimY = 0.f;
    float crosshairOnTarget = 0.f;

    void ToVector(float out[kPolicyIn]) const {
        out[0] = targetDx; out[1] = targetDy; out[2] = targetVisible;
        out[3] = targetAngleDeg; out[4] = targetDistance;
        out[5] = recoilPitch; out[6] = recoilYaw;
        out[7] = shots; out[8] = dt; out[9] = prevAimX; out[10] = prevAimY;
        out[11] = crosshairOnTarget;
    }

    bool Finite() const {
        const float v[kPolicyIn] = {
            targetDx, targetDy, targetVisible, targetAngleDeg, targetDistance,
            recoilPitch, recoilYaw, shots, dt, prevAimX, prevAimY, crosshairOnTarget
        };
        for (float f : v) if (!std::isfinite(f)) return false;
        return true;
    }
};

struct PolicyRawOutput {
    bool ok = false;
    float aimX = 0.f, aimY = 0.f;
    float recoilX = 0.f, recoilY = 0.f;
    float triggerLogit = 0.f;
};

struct PolicyLimits {
    bool gameActive = true;
    bool calibrated = true;
    bool shadowMode = false;
    float dt = 0.016f;
    float maxAimDegPerTick = 1.5f;
    float maxAimSpeedDegPerSec = 90.f;
    float maxRecoilDegPerTick = 1.0f;
    float degreesPerUnit = 0.5f;
    float triggerThreshold = 0.5f;
};

struct PolicyOutput {
    bool valid = false;          // model produced a finite output for a valid target
    bool fallback = false;       // caller must use the analytic path
    bool applied = false;        // false in shadow mode (no input may be sent)
    bool shadow = false;
    float aimDegX = 0.f, aimDegY = 0.f;           // degrees, only when applied
    float recoilDegX = 0.f, recoilDegY = 0.f;
    float triggerProb = 0.f;
    bool triggerFire = false;
    float candidateAimDegX = 0.f, candidateAimDegY = 0.f;
    float candidateRecoilDegX = 0.f, candidateRecoilDegY = 0.f;
    float candidateTriggerProb = 0.f;
};

class PolicyRuntime {
public:
    bool LoadFromText(const std::string& text, std::string& error) {
        PolicyModel m;
        if (!PolicyModel::ParseText(text, m, error)) {
            model_.Reset();
            lastError_ = error;
            loaded_ = false;
            return false;
        }
        model_ = m;
        loaded_ = true;
        lastError_.clear();
        prevAimX_ = prevAimY_ = 0.f;
        return true;
    }

    bool LoadFromFile(const std::string& path, std::string& error) {
        PolicyModel m;
        if (!PolicyModel::LoadFile(path, m, error)) {
            model_.Reset();
            lastError_ = error;
            loaded_ = false;
            return false;
        }
        model_ = m;
        loaded_ = true;
        lastError_.clear();
        prevAimX_ = prevAimY_ = 0.f;
        return true;
    }

    void Reset() {
        model_.Reset();
        loaded_ = false;
        lastError_.clear();
        prevAimX_ = prevAimY_ = 0.f;
    }

    bool Loaded() const { return loaded_ && model_.Loaded(); }
    const PolicyModel& Model() const { return model_; }
    const std::string& LastError() const { return lastError_; }
    const std::string& Hash() const { return model_.hash; }
    void ResetTemporal() { prevAimX_ = prevAimY_ = 0.f; }

    // Raw deterministic forward pass. No safety limits are applied here.
    PolicyRawOutput Forward(const PolicyInput& in, const std::string& styleId = std::string()) const {
        PolicyRawOutput out{};
        if (!Loaded() || !in.Finite()) return out;
        float x[kPolicyIn];
        in.ToVector(x);
        const float* w = model_.weights.data();
        int off = 0;
        const float* w1 = w + off; off += kPolicyHidden * kPolicyIn;
        const float* b1 = w + off; off += kPolicyHidden;
        const float* wAim = w + off; off += kPolicyAimOut * kPolicyHidden;
        const float* bAim = w + off; off += kPolicyAimOut;
        const float* wRec = w + off; off += kPolicyRecoilOut * kPolicyHidden;
        const float* bRec = w + off; off += kPolicyRecoilOut;
        const float* wTrig = w + off; off += kPolicyTriggerOut * kPolicyHidden;
        const float* bTrig = w + off; off += kPolicyTriggerOut;

        float h[kPolicyHidden];
        for (int o = 0; o < kPolicyHidden; ++o) {
            float z = b1[o];
            const float* row = w1 + o * kPolicyIn;
            for (int i = 0; i < kPolicyIn; ++i) z += row[i] * x[i];
            h[o] = z > 0.f ? z : 0.f;
        }
        ApplyStyleAdapters(styleId, h);
        auto linear = [&](const float* W, const float* B, int outs, float* dst) {
            for (int o = 0; o < outs; ++o) {
                float z = B[o];
                const float* row = W + o * kPolicyHidden;
                for (int i = 0; i < kPolicyHidden; ++i) z += row[i] * h[i];
                dst[o] = z;
            }
        };
        float aim[kPolicyAimOut], rec[kPolicyRecoilOut], trig[kPolicyTriggerOut];
        linear(wAim, bAim, kPolicyAimOut, aim);
        linear(wRec, bRec, kPolicyRecoilOut, rec);
        linear(wTrig, bTrig, kPolicyTriggerOut, trig);
        for (int i = 0; i < kPolicyAimOut; ++i) if (!std::isfinite(aim[i])) return PolicyRawOutput{};
        for (int i = 0; i < kPolicyRecoilOut; ++i) if (!std::isfinite(rec[i])) return PolicyRawOutput{};
        if (!std::isfinite(trig[0])) return PolicyRawOutput{};
        out.ok = true;
        out.aimX = aim[0]; out.aimY = aim[1];
        out.recoilX = rec[0]; out.recoilY = rec[1];
        out.triggerLogit = trig[0];
        return out;
    }

    // Safety-gated evaluation: zero outputs without a visible target / outside an
    // active CS2 window / without calibration; clamps speed and per-tick angle.
    // In shadow mode the candidate is computed for metrics but never marked applied.
    PolicyOutput Evaluate(const PolicyInput& in, const PolicyLimits& lim,
                          const std::string& styleId = std::string()) {
        PolicyOutput out{};
        out.shadow = lim.shadowMode;
        if (!Loaded()) { out.fallback = true; return out; }
        if (!in.Finite()) { out.fallback = true; return out; }
        // Hard external rule: no target -> zero outputs.
        if (!(in.targetVisible > 0.5f) || !lim.gameActive || !lim.calibrated) {
            prevAimX_ = prevAimY_ = 0.f;
            return out;
        }
        const PolicyRawOutput raw = Forward(in, styleId);
        if (!raw.ok) { out.fallback = true; return out; }
        out.valid = true;

        const float dt = (std::isfinite(lim.dt) && lim.dt > 0.f) ? std::clamp(lim.dt, 0.001f, 0.1f) : 0.016f;
        const float maxAim = std::max(0.f, lim.maxAimDegPerTick);
        const float maxSpeed = std::max(0.f, lim.maxAimSpeedDegPerSec) * dt;
        const float aimLimit = std::min(maxAim, maxSpeed);
        const float dpu = (std::isfinite(lim.degreesPerUnit) && lim.degreesPerUnit > 0.f)
                            ? lim.degreesPerUnit : 0.5f;
        auto clampAim = [&](float v) {
            float d = std::clamp(v, -1.f, 1.f) * dpu;
            return std::clamp(d, -aimLimit, aimLimit);
        };
        auto clampRec = [&](float v) {
            float d = std::clamp(v, -1.f, 1.f) * dpu;
            const float rl = std::max(0.f, lim.maxRecoilDegPerTick);
            return std::clamp(d, -rl, rl);
        };
        out.candidateAimDegX = clampAim(raw.aimX);
        out.candidateAimDegY = clampAim(raw.aimY);
        out.candidateRecoilDegX = clampRec(raw.recoilX);
        out.candidateRecoilDegY = clampRec(raw.recoilY);
        out.candidateTriggerProb = 1.f / (1.f + std::exp(-std::clamp(raw.triggerLogit, -30.f, 30.f)));

        if (lim.shadowMode) {
            // Compute candidate only; never expose output to the input path.
            prevAimX_ = out.candidateAimDegX / std::max(0.01f, dpu);
            prevAimY_ = out.candidateAimDegY / std::max(0.01f, dpu);
            return out;
        }
        out.applied = true;
        out.aimDegX = out.candidateAimDegX;
        out.aimDegY = out.candidateAimDegY;
        out.recoilDegX = out.candidateRecoilDegX;
        out.recoilDegY = out.candidateRecoilDegY;
        out.triggerProb = out.candidateTriggerProb;
        out.triggerFire = out.triggerProb >= std::clamp(lim.triggerThreshold, 0.f, 1.f);
        prevAimX_ = out.aimDegX / std::max(0.01f, dpu);
        prevAimY_ = out.aimDegY / std::max(0.01f, dpu);
        return out;
    }

private:
    const PolicyAdapter* FindAdapter(const std::string& styleId) const {
        if (styleId.empty()) return nullptr;
        for (const auto& a : model_.adapters)
            if (a.styleId == styleId) return &a;
        return nullptr;
    }

    // Style selection supports a single profile id, "average_pro"/own style
    // (no adapter = identity) and a weighted ensemble such as
    // "aggressive:0.7+average_pro:0.3" (FiLM adapters mixed linearly).
    void ApplyStyleAdapters(const std::string& styleId, float h[kPolicyHidden]) const {
        if (styleId.empty() || model_.adapters.empty()) return;
        bool anyAdapter = false;
        float acc[kPolicyHidden]{};
        float totalW = 0.f;
        std::size_t pos = 0;
        while (pos <= styleId.size()) {
            std::size_t end = styleId.find_first_of("+,", pos);
            if (end == std::string::npos) end = styleId.size();
            std::string token = styleId.substr(pos, end - pos);
            // Trim spaces.
            while (!token.empty() && token.front() == ' ') token.erase(token.begin());
            while (!token.empty() && token.back() == ' ') token.pop_back();
            float weight = 1.f;
            const std::size_t colon = token.find(':');
            if (colon != std::string::npos) {
                weight = static_cast<float>(std::atof(token.c_str() + colon + 1));
                token = token.substr(0, colon);
            }
            if (!std::isfinite(weight) || weight <= 0.f) weight = 1.f;
            if (!token.empty()) {
                const PolicyAdapter* ad = FindAdapter(token);
                if (ad) {
                    anyAdapter = true;
                    for (int o = 0; o < kPolicyHidden; ++o)
                        acc[o] += weight * (h[o] * (1.f + ad->gamma[o]) + ad->beta[o]);
                } else {
                    for (int o = 0; o < kPolicyHidden; ++o)
                        acc[o] += weight * h[o];
                }
                totalW += weight;
            }
            if (end == styleId.size()) break;
            pos = end + 1;
        }
        if (anyAdapter && totalW > 1e-6f) {
            for (int o = 0; o < kPolicyHidden; ++o)
                h[o] = acc[o] / totalW;
        }
    }

    PolicyModel model_{};
    bool loaded_ = false;
    std::string lastError_;
    float prevAimX_ = 0.f;
    float prevAimY_ = 0.f;
};

// Mandatory safety regression for a candidate/loaded model: zero outputs without
// a visible target or outside CS2, shadow never applies, limits respected and
// NaN inputs fail closed. Must pass before a candidate can be promoted.
inline bool RunPolicySafetyRegression(PolicyRuntime& rt, const std::string& styleId = std::string()) {
    if (!rt.Loaded()) return false;
    PolicyInput in{};
    in.targetDx = 0.2f; in.targetDy = -0.1f; in.targetVisible = 1.f;
    in.targetAngleDeg = 1.f; in.targetDistance = 12.f;
    in.dt = 0.016f; in.crosshairOnTarget = 1.f;
    PolicyLimits lim{};
    lim.gameActive = true; lim.calibrated = true; lim.shadowMode = false;
    lim.dt = 0.016f; lim.maxAimDegPerTick = 1.5f; lim.maxAimSpeedDegPerSec = 90.f;
    lim.maxRecoilDegPerTick = 1.0f;
    rt.ResetTemporal();
    const PolicyOutput ok = rt.Evaluate(in, lim, styleId);
    if (ok.fallback || !ok.valid) return false;
    if (!std::isfinite(ok.aimDegX) || !std::isfinite(ok.aimDegY) ||
        !std::isfinite(ok.recoilDegX) || !std::isfinite(ok.recoilDegY) ||
        !std::isfinite(ok.triggerProb)) return false;
    if (std::fabs(ok.aimDegX) > lim.maxAimDegPerTick + 1e-5f ||
        std::fabs(ok.aimDegY) > lim.maxAimDegPerTick + 1e-5f ||
        std::fabs(ok.recoilDegX) > lim.maxRecoilDegPerTick + 1e-5f ||
        std::fabs(ok.recoilDegY) > lim.maxRecoilDegPerTick + 1e-5f) return false;

    PolicyInput invisible = in;
    invisible.targetVisible = 0.f;
    const PolicyOutput inv = rt.Evaluate(invisible, lim, styleId);
    if (inv.applied || inv.aimDegX != 0.f || inv.aimDegY != 0.f ||
        inv.recoilDegX != 0.f || inv.triggerProb != 0.f || inv.triggerFire) return false;

    PolicyLimits inactive = lim;
    inactive.gameActive = false;
    const PolicyOutput off = rt.Evaluate(in, inactive, styleId);
    if (off.applied || off.aimDegX != 0.f || off.triggerFire) return false;

    PolicyLimits shadow = lim;
    shadow.shadowMode = true;
    const PolicyOutput sh = rt.Evaluate(in, shadow, styleId);
    if (sh.applied || sh.aimDegX != 0.f || sh.recoilDegX != 0.f ||
        sh.triggerProb != 0.f || sh.triggerFire) return false;

    PolicyInput nanIn = in;
    nanIn.targetDx = std::nanf("");
    const PolicyOutput nf = rt.Evaluate(nanIn, lim, styleId);
    if (nf.applied || nf.aimDegX != 0.f) return false;
    return true;
}

// Human-readable status used by the GUI and config validation. Empty model id or
// a missing/invalid model gives an explicit fallback message without crashing.
inline std::string PolicyModelStatusMessage(const char* modelId, const char* expectedHash,
                                            bool loaded, const std::string& loadError,
                                            bool calibrated) {
    const std::string id = (modelId && modelId[0]) ? modelId : "default";
    if (!loaded) {
        std::string msg = "Модель '" + id + "' не найдена или повреждена";
        if (!loadError.empty()) msg += ": " + loadError;
        msg += " — используется аналитика";
        return msg;
    }
    if (expectedHash && expectedHash[0] && loaded && loadError.empty()) {
        // Hash check is done at load in LoadForConfig; this branch is informational.
    }
    if (!calibrated) {
        return "Модель '" + id + "' загружена, но калибровка FOV/чувствительности не выполнена — используется аналитика";
    }
    return std::string();
}

// Convenience loader used by runtime/config validation: checks the expected hash
// when one is configured and rejects a mismatching model with a clear message.
inline bool LoadPolicyForConfig(PolicyRuntime& rt, const char* modelId,
                                const char* expectedHash, std::string& message) {
    const std::string id = (modelId && modelId[0]) ? modelId : "";
    if (id.empty()) {
        message = "ID модели не задан — используется аналитика";
        return false;
    }
    if (rt.Loaded()) {
        if (!expectedHash || !expectedHash[0] || rt.Hash() == expectedHash) return true;
        rt.Reset();
    }
    std::string err;
    // Search the standard Training directory first (section 10.7).
    std::vector<std::string> candidates;
    const char* local = std::getenv("LOCALAPPDATA");
    if (local && local[0]) {
        const std::string base = std::string(local) + "\\Silenzio\\Training\\";
        candidates.push_back(base + "models\\" + id + ".slznet");
        candidates.push_back(base + id + ".slznet");
    }
    candidates.push_back(id + ".slznet");
    candidates.push_back("models\\" + id + ".slznet");
    for (const auto& path : candidates) {
        std::string e;
        if (rt.LoadFromFile(path, e)) {
            if (expectedHash && expectedHash[0] && rt.Hash() != expectedHash) {
                message = "Хеш модели '" + id + "' не совпадает (ожидался " +
                          expectedHash + ", получен " + rt.Hash() +
                          ") — используется аналитика";
                rt.Reset();
                return false;
            }
            message.clear();
            return true;
        }
        // Prefer a specific integrity error over "file not found".
        if (err.empty() || e.find("not found") == std::string::npos) err = e;
    }
    message = PolicyModelStatusMessage(modelId, expectedHash, false, err, true);
    return false;
}

} // namespace Nn
} // namespace Silenzio
