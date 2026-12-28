#pragma once
// Silenzio - Nn/SelfTraining.h : pure shadow-mode comparison, candidate
// acceptance and model registry rules (section 10.4).
//
// A candidate is never promoted automatically unless the user enabled
// aiAutoPromote; by default it requires explicit manual approval. A candidate
// with a metric regression or failed safety regression is always rejected.

#include <cmath>
#include <string>
#include <vector>

namespace Silenzio {
namespace Nn {

struct CandidateMetrics {
    float angleErrorDeg = 0.f;      // lower is better
    float hitRate = 0.f;            // 0..1, higher is better
    float ttkMs = 0.f;              // lower is better
    float residualRecoilDeg = 0.f;  // lower is better
    float triggerPrecision = 0.f;   // 0..1, higher is better
    float triggerRecall = 0.f;      // 0..1, higher is better
    float residualRecoil = 0.f;     // alias kept for config/metric naming
};

struct AcceptanceThresholds {
    float maxAngleRegression = 0.05f;      // relative (+5%)
    float maxHitRateDrop = 0.02f;          // absolute
    float maxTtkRegression = 0.05f;        // relative (+5%)
    float maxRecoilRegression = 0.05f;     // relative (+5%)
    float maxTriggerMetricDrop = 0.02f;    // absolute precision/recall
};

struct AcceptanceResult {
    bool accepted = false;
    bool safetyRegressionPassed = false;
    bool metricRegression = false;
    std::string reason;
};

inline CandidateMetrics SanitizeMetrics(CandidateMetrics m) {
    auto fin = [](float& v) { if (!std::isfinite(v)) v = 0.f; };
    fin(m.angleErrorDeg); fin(m.hitRate); fin(m.ttkMs); fin(m.residualRecoilDeg);
    fin(m.triggerPrecision); fin(m.triggerRecall); fin(m.residualRecoil);
    m.angleErrorDeg = m.angleErrorDeg < 0.f ? 0.f : m.angleErrorDeg;
    m.hitRate = m.hitRate < 0.f ? 0.f : (m.hitRate > 1.f ? 1.f : m.hitRate);
    m.ttkMs = m.ttkMs < 0.f ? 0.f : m.ttkMs;
    m.residualRecoilDeg = m.residualRecoilDeg < 0.f ? 0.f : m.residualRecoilDeg;
    m.residualRecoil = m.residualRecoil < 0.f ? 0.f : m.residualRecoil;
    m.triggerPrecision = m.triggerPrecision < 0.f ? 0.f : (m.triggerPrecision > 1.f ? 1.f : m.triggerPrecision);
    m.triggerRecall = m.triggerRecall < 0.f ? 0.f : (m.triggerRecall > 1.f ? 1.f : m.triggerRecall);
    return m;
}

// Rejects a candidate when any held-out metric regresses beyond thresholds or
// when the mandatory safety regression suite did not pass.
inline AcceptanceResult EvaluateCandidate(const CandidateMetrics& baselineIn,
                                          const CandidateMetrics& candidateIn,
                                          bool safetyRegressionPassed,
                                          const AcceptanceThresholds& th = AcceptanceThresholds{}) {
    AcceptanceResult r{};
    r.safetyRegressionPassed = safetyRegressionPassed;
    if (!safetyRegressionPassed) {
        r.reason = "safety regression failed";
        return r;
    }
    const CandidateMetrics b = SanitizeMetrics(baselineIn);
    const CandidateMetrics c = SanitizeMetrics(candidateIn);
    const float baseRecoil = b.residualRecoilDeg > 1e-6f ? b.residualRecoilDeg
                                                         : (b.residualRecoil > 1e-6f ? b.residualRecoil : 1e-6f);
    const float candRecoil = c.residualRecoilDeg > 0.f ? c.residualRecoilDeg : c.residualRecoil;
    auto relWorse = [](float cand, float base, float tol, float floorVal) {
        return cand > base * (1.f + tol) + floorVal;
    };
    if (relWorse(c.angleErrorDeg, b.angleErrorDeg, th.maxAngleRegression, 1e-6f))
        { r.metricRegression = true; r.reason = "angle error regression"; return r; }
    if (c.hitRate + th.maxHitRateDrop < b.hitRate)
        { r.metricRegression = true; r.reason = "hit rate regression"; return r; }
    if (relWorse(c.ttkMs, b.ttkMs, th.maxTtkRegression, 1e-6f))
        { r.metricRegression = true; r.reason = "TTK regression"; return r; }
    if (relWorse(candRecoil, b.residualRecoilDeg > 0.f ? b.residualRecoilDeg : baseRecoil,
                 th.maxRecoilRegression, 1e-6f))
        { r.metricRegression = true; r.reason = "residual recoil regression"; return r; }
    if (c.triggerPrecision + th.maxTriggerMetricDrop < b.triggerPrecision)
        { r.metricRegression = true; r.reason = "trigger precision regression"; return r; }
    if (c.triggerRecall + th.maxTriggerMetricDrop < b.triggerRecall)
        { r.metricRegression = true; r.reason = "trigger recall regression"; return r; }
    r.accepted = true;
    r.reason = "accepted";
    return r;
}

// Promotion policy: a candidate is never auto-promoted by default; manual
// approval is required unless the user explicitly enabled auto-promote, and
// even then only an accepted candidate may be promoted.
inline bool CanPromote(const AcceptanceResult& r, bool autoPromoteEnabled, bool manualApproval) {
    if (!r.accepted) return false;
    if (manualApproval) return true;
    return autoPromoteEnabled;
}

// Shadow mode: candidate computes actions in parallel, never sends input.
// Compare the candidate angle error / aim time / residual recoil / trigger hit.
struct ShadowSample {
    float actualAngleErrorDeg = 0.f;
    float candidateAngleErrorDeg = 0.f;
    float actualAimTimeMs = 0.f;
    float candidateAimTimeMs = 0.f;
    float actualResidualRecoilDeg = 0.f;
    float candidateResidualRecoilDeg = 0.f;
    bool  actualTrigger = false;
    bool  candidateTrigger = false;
    bool  targetVisible = false;
    bool  candidateSentInput = false; // must stay false
};

struct ShadowSummary {
    int samples = 0;
    int invalid = 0;              // samples with input sent or invisible candidate fire
    float candidateAngleErrorDeg = 0.f;
    float candidateAimTimeMs = 0.f;
    float candidateResidualRecoilDeg = 0.f;
    float triggerPrecision = 0.f;
    float triggerRecall = 0.f;
};

inline ShadowSummary SummarizeShadow(const std::vector<ShadowSample>& samples) {
    ShadowSummary s{};
    double ang = 0.0, aim = 0.0, rec = 0.0;
    int tp = 0, fp = 0, fn = 0;
    for (const auto& x : samples) {
        if (x.candidateSentInput || (!x.targetVisible && x.candidateTrigger)) {
            ++s.invalid;
            continue;
        }
        ++s.samples;
        ang += std::isfinite(x.candidateAngleErrorDeg) ? std::max(0.f, x.candidateAngleErrorDeg) : 0.f;
        aim += std::isfinite(x.candidateAimTimeMs) ? std::max(0.f, x.candidateAimTimeMs) : 0.f;
        rec += std::isfinite(x.candidateResidualRecoilDeg) ? std::max(0.f, x.candidateResidualRecoilDeg) : 0.f;
        if (x.actualTrigger && x.candidateTrigger) ++tp;
        else if (!x.actualTrigger && x.candidateTrigger) ++fp;
        else if (x.actualTrigger && !x.candidateTrigger) ++fn;
    }
    if (s.samples > 0) {
        s.candidateAngleErrorDeg = static_cast<float>(ang / s.samples);
        s.candidateAimTimeMs = static_cast<float>(aim / s.samples);
        s.candidateResidualRecoilDeg = static_cast<float>(rec / s.samples);
    }
    s.triggerPrecision = (tp + fp > 0) ? static_cast<float>(tp) / static_cast<float>(tp + fp) : 1.f;
    s.triggerRecall = (tp + fn > 0) ? static_cast<float>(tp) / static_cast<float>(tp + fn) : 1.f;
    return s;
}

// ---- model registry (version / hash / date / metrics, apply/rollback/delete) ----
struct ModelRegistryEntry {
    std::string id;
    std::string version;
    std::string hash;
    std::string date;
    CandidateMetrics metrics{};
    bool active = false;
    bool candidate = true;
    bool safetyPassed = false;
};

class ModelRegistry {
public:
    void Add(ModelRegistryEntry e) {
        if (e.id.empty()) return;
        for (auto& x : entries_) {
            if (x.id == e.id) { x = e; return; }
        }
        entries_.push_back(e);
        if (entries_.size() == 1 && !entries_.back().candidate) entries_.back().active = true;
    }

    bool Apply(const std::string& id) {
        int idx = IndexOf(id);
        if (idx < 0) return false;
        // A failed or rejected candidate can never become active.
        if (entries_[idx].candidate && !entries_[idx].safetyPassed) return false;
        for (int i = 0; i < static_cast<int>(entries_.size()); ++i)
            if (entries_[i].active) rollbackId_ = entries_[i].id;
        for (auto& x : entries_) x.active = false;
        entries_[idx].active = true;
        entries_[idx].candidate = false;
        return true;
    }

    // Apply with explicit acceptance decision; stores rollback target.
    bool ApplyAccepted(const std::string& id, const AcceptanceResult& decision) {
        if (!decision.accepted) return false;
        int idx = IndexOf(id);
        if (idx < 0) return false;
        for (int i = 0; i < static_cast<int>(entries_.size()); ++i)
            if (entries_[i].active) rollbackId_ = entries_[i].id;
        for (auto& x : entries_) x.active = false;
        entries_[idx].active = true;
        entries_[idx].candidate = false;
        return true;
    }

    bool Rollback() {
        if (rollbackId_.empty()) return false;
        int idx = IndexOf(rollbackId_);
        if (idx < 0) return false;
        for (auto& x : entries_) x.active = false;
        entries_[idx].active = true;
        entries_[idx].candidate = false;
        return true;
    }

    bool Delete(const std::string& id) {
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->id == id) {
                const bool wasActive = it->active;
                entries_.erase(it);
                if (rollbackId_ == id) rollbackId_.clear();
                if (wasActive) {
                    // Deleting the active model leaves no active model; caller
                    // falls back to analytic and can apply/rollback another one.
                    for (auto& x : entries_) x.active = false;
                }
                return true;
            }
        }
        return false;
    }

    const std::vector<ModelRegistryEntry>& Entries() const { return entries_; }
    const ModelRegistryEntry* Active() const {
        for (const auto& x : entries_) if (x.active) return &x;
        return nullptr;
    }
    int IndexOf(const std::string& id) const {
        for (int i = 0; i < static_cast<int>(entries_.size()); ++i)
            if (entries_[i].id == id) return i;
        return -1;
    }

private:
    std::vector<ModelRegistryEntry> entries_;
    std::string rollbackId_;
};

} // namespace Nn
} // namespace Silenzio
