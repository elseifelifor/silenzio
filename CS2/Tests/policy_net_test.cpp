// Checks Nn/PolicyNet.h and Nn/SelfTraining.h (section 10.8, pure runtime).
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "Silenzio/Nn/PolicyNet.h"
#include "Silenzio/Nn/SelfTraining.h"
#include "Silenzio/Combat/AiSafety.h"
#include "Silenzio/Combat/TriggerMachine.h"
#include "Silenzio/Nn/SelfRecorder.h"
#include <filesystem>

using namespace Silenzio::Nn;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static std::string Fmt(float v) {
    char b[64];
    std::snprintf(b, sizeof(b), "%.9g", static_cast<double>(v));
    return b;
}

static std::string BuildModel(const std::vector<float>& weights, bool addAdapter = false,
                              bool corruptHash = false) {
    std::string s;
    s += "SLZNET 1\narch policy_mlp_v1\nschema 1\nversion 1\nstyle average_pro\ndims 12 16\nweights";
    for (float f : weights) { s += ' '; s += Fmt(f); }
    s += '\n';
    if (addAdapter) {
        s += "adapter aggressive";
        for (int i = 0; i < kPolicyHidden; ++i) s += " 0.5";
        for (int i = 0; i < kPolicyHidden; ++i) s += " 0.25";
        s += '\n';
    }
    std::string h = PolicyHashWeights(weights);
    if (corruptHash) h[0] = (h[0] == 'a') ? 'b' : 'a';
    s += "hash " + h + "\n";
    return s;
}

int main() {
    // Deterministic non-trivial weights: identity-ish first layer + simple heads.
    std::vector<float> weights(kPolicyWeightCount, 0.f);
    {
        int off = 0;
        float* w1 = weights.data() + off; off += kPolicyHidden * kPolicyIn;
        float* b1 = weights.data() + off; off += kPolicyHidden;
        float* wA = weights.data() + off; off += kPolicyAimOut * kPolicyHidden;
        float* bA = weights.data() + off; off += kPolicyAimOut;
        float* wR = weights.data() + off; off += kPolicyRecoilOut * kPolicyHidden;
        float* bR = weights.data() + off; off += kPolicyRecoilOut;
        float* wT = weights.data() + off; off += kPolicyTriggerOut * kPolicyHidden;
        float* bT = weights.data() + off; off += kPolicyTriggerOut;
        for (int o = 0; o < kPolicyHidden; ++o) {
            w1[o * kPolicyIn + (o % kPolicyIn)] = 0.5f + 0.01f * o;
            b1[o] = 0.1f;
        }
        wA[0 * kPolicyHidden + 0] = 1.f;
        wA[1 * kPolicyHidden + 1] = 1.f;
        bA[0] = 0.2f; bA[1] = -0.1f;
        wR[0 * kPolicyHidden + 5] = 1.f;
        wR[1 * kPolicyHidden + 6] = 1.f;
        bR[0] = 0.05f; bR[1] = 0.f;
        for (int i = 0; i < kPolicyHidden; ++i) wT[i] = 0.15f;
        for (int o = 0; o < kPolicyHidden; ++o) {
            (void)bT;
        }
    }

    const std::string goodText = BuildModel(weights, true);
    {
        PolicyModel m;
        std::string err;
        CHECK(PolicyModel::ParseText(goodText, m, err));
        CHECK(m.Loaded());
        CHECK(m.hash.size() == 8);
        CHECK(m.adapters.size() == 1);
        // Corrupt hash is rejected; bad dims / NaN / missing header are rejected.
        PolicyModel bad;
        CHECK(!PolicyModel::ParseText(BuildModel(weights, false, true), bad, err));
        CHECK(!err.empty());
        std::string nanText = goodText;
        const std::size_t wp = nanText.find("weights ");
        nanText.replace(wp + 8, 6, "nan   ");
        CHECK(!PolicyModel::ParseText(nanText, bad, err));
        std::string dimsText = goodText;
        dimsText.replace(dimsText.find("dims 12 16"), 10, "dims 12 15");
        CHECK(!PolicyModel::ParseText(dimsText, bad, err));
        CHECK(!err.empty());
        PolicyModel empty;
        CHECK(!PolicyModel::ParseText("", empty, err));

        PolicyRuntime rt;
        CHECK(rt.LoadFromText(goodText, err));
        CHECK(rt.Loaded() && rt.Hash() == m.hash);

        PolicyInput in{};
        in.targetDx = 0.4f; in.targetDy = -0.2f; in.targetVisible = 1.f;
        in.targetAngleDeg = 2.f; in.targetDistance = 20.f;
        in.recoilPitch = 0.3f; in.recoilYaw = -0.1f;
        in.shots = 3.f; in.dt = 0.016f; in.crosshairOnTarget = 1.f;
        PolicyLimits lim{};
        lim.triggerThreshold = 0.6f;
        const PolicyOutput a = rt.Evaluate(in, lim);
        rt.ResetTemporal();
        const PolicyOutput b = rt.Evaluate(in, lim);
        CHECK(a.valid && !a.fallback && a.applied);
        CHECK(a.candidateAimDegX == b.candidateAimDegX && a.candidateAimDegY == b.candidateAimDegY);
        CHECK(a.triggerProb == b.triggerProb);
        CHECK(std::isfinite(a.aimDegX) && std::isfinite(a.aimDegY));
        CHECK(std::isfinite(a.recoilDegX) && std::isfinite(a.recoilDegY));
        // Speed/angle clamp.
        CHECK(std::fabs(a.aimDegX) <= lim.maxAimDegPerTick + 1e-5f);
        CHECK(std::fabs(a.aimDegY) <= lim.maxAimDegPerTick + 1e-5f);
        CHECK(std::fabs(a.recoilDegX) <= lim.maxRecoilDegPerTick + 1e-5f);
        CHECK(std::fabs(a.recoilDegY) <= lim.maxRecoilDegPerTick + 1e-5f);

        // No valid target / inactive game / uncalibrated -> zero outputs.
        PolicyInput invisible = in;
        invisible.targetVisible = 0.f;
        const PolicyOutput z = rt.Evaluate(invisible, lim);
        CHECK(!z.valid && !z.applied);
        CHECK(z.aimDegX == 0.f && z.aimDegY == 0.f && z.triggerProb == 0.f && !z.triggerFire);
        PolicyLimits inactive = lim;
        inactive.gameActive = false;
        const PolicyOutput z2 = rt.Evaluate(in, inactive);
        CHECK(!z2.valid && z2.aimDegX == 0.f && z2.triggerProb == 0.f);
        PolicyLimits uncal = lim;
        uncal.calibrated = false;
        const PolicyOutput z3 = rt.Evaluate(in, uncal);
        CHECK(!z3.valid && z3.aimDegX == 0.f);

        // Shadow mode computes a candidate but never marks input as applied.
        PolicyLimits shadow = lim;
        shadow.shadowMode = true;
        const PolicyOutput s = rt.Evaluate(in, shadow);
        CHECK(s.valid && s.shadow && !s.applied);
        CHECK(s.aimDegX == 0.f && s.recoilDegX == 0.f && s.triggerProb == 0.f && !s.triggerFire);
        CHECK(std::fabs(s.candidateAimDegX) > 0.f || std::fabs(s.candidateAimDegY) > 0.f);
        CHECK(std::isfinite(s.candidateTriggerProb));

        // Style adapter changes the forward output deterministically.
        const PolicyRawOutput base = rt.Forward(in, "average_pro");
        const PolicyRawOutput aggr = rt.Forward(in, "aggressive");
        CHECK(base.ok && aggr.ok);
        CHECK(base.aimX != aggr.aimX || base.aimY != aggr.aimY || base.triggerLogit != aggr.triggerLogit);
        // Weighted style ensemble (e.g. 50/50 base + aggressive) is deterministic
        // and lies between the two adapter outputs.
        const PolicyRawOutput ens = rt.Forward(in, "aggressive:0.5+average_pro:0.5");
        CHECK(ens.ok);
        CHECK(ens.aimX > std::min(base.aimX, aggr.aimX) - 1e-5f);
        CHECK(ens.aimX < std::max(base.aimX, aggr.aimX) + 1e-5f);

        // Invalid input (NaN) fails closed.
        PolicyInput nanIn = in;
        nanIn.targetDx = NAN;
        const PolicyOutput nf = rt.Evaluate(nanIn, lim);
        CHECK(!nf.valid && nf.fallback && nf.aimDegX == 0.f);

        // Safety regression passes for a valid model and rejects broken ones.
        CHECK(RunPolicySafetyRegression(rt, "average_pro"));
        rt.ResetTemporal();

        // Corrupt model rejected, then fallback without crash.
        PolicyRuntime broken;
        CHECK(!broken.LoadFromText(BuildModel(weights, false, true), err));
        CHECK(!broken.Loaded());
        const PolicyOutput fb = broken.Evaluate(in, lim);
        CHECK(!fb.valid && fb.fallback && fb.aimDegX == 0.f);
        CHECK(!RunPolicySafetyRegression(broken));
    }

    // Status message for a missing model is a clear fallback message.
    {
        PolicyRuntime missing;
        std::string msg;
        CHECK(!LoadPolicyForConfig(missing, "does_not_exist_12345", "", msg));
        CHECK(!msg.empty());
        CHECK(msg.find("аналитика") != std::string::npos);
        const std::string status = PolicyModelStatusMessage("x", "", false, "not found", true);
        CHECK(status.find("аналитика") != std::string::npos);
    }

    // ---- self-training acceptance / shadow / registry ----
    {
        CandidateMetrics base{};
        base.angleErrorDeg = 1.0f; base.hitRate = 0.60f; base.ttkMs = 500.f;
        base.residualRecoilDeg = 0.30f; base.triggerPrecision = 0.80f; base.triggerRecall = 0.70f;
        CandidateMetrics good = base;
        good.angleErrorDeg = 0.8f; good.hitRate = 0.65f; good.ttkMs = 470.f;
        CandidateMetrics bad = base;
        bad.angleErrorDeg = 1.5f;
        const AcceptanceResult rBad = EvaluateCandidate(base, bad, true);
        CHECK(!rBad.accepted && rBad.metricRegression);
        const AcceptanceResult rSafety = EvaluateCandidate(base, good, false);
        CHECK(!rSafety.accepted && !rSafety.safetyRegressionPassed);
        const AcceptanceResult rGood = EvaluateCandidate(base, good, true);
        CHECK(rGood.accepted);
        // Auto-promote off by default: never promoted without manual approval.
        CHECK(!CanPromote(rGood, false, false));
        CHECK(CanPromote(rGood, false, true));
        CHECK(CanPromote(rGood, true, false));
        CHECK(!CanPromote(rBad, true, true));

        // Shadow: invisible candidate trigger / sent input invalidates samples.
        std::vector<ShadowSample> sh(2);
        sh[0].targetVisible = true; sh[0].actualTrigger = true; sh[0].candidateTrigger = true;
        sh[0].candidateAngleErrorDeg = 0.5f; sh[0].candidateAimTimeMs = 120.f;
        sh[0].candidateResidualRecoilDeg = 0.2f;
        sh[1].targetVisible = false; sh[1].candidateTrigger = true; // illegal
        sh[1].candidateSentInput = true;
        const ShadowSummary sum = SummarizeShadow(sh);
        CHECK(sum.samples == 1 && sum.invalid == 1);
        CHECK(sum.triggerPrecision == 1.f && sum.triggerRecall == 1.f);
        CHECK(std::fabs(sum.candidateAngleErrorDeg - 0.5f) < 1e-5f);

        // Registry: apply/rollback/delete.
        ModelRegistry reg;
        ModelRegistryEntry e1; e1.id = "base"; e1.version = "1"; e1.hash = "aaaa";
        e1.active = true; e1.candidate = false; e1.safetyPassed = true;
        reg.Add(e1);
        ModelRegistryEntry e2; e2.id = "cand"; e2.version = "2"; e2.hash = "bbbb";
        e2.candidate = true; e2.safetyPassed = true;
        reg.Add(e2);
        CHECK(reg.Active() && reg.Active()->id == "base");
        CHECK(reg.ApplyAccepted("cand", rBad) == false);
        CHECK(reg.Active()->id == "base");
        CHECK(reg.ApplyAccepted("cand", rGood));
        CHECK(reg.Active()->id == "cand");
        CHECK(reg.Rollback());
        CHECK(reg.Active()->id == "base");
        CHECK(reg.Delete("cand"));
        CHECK(reg.Entries().size() == 1);
        CHECK(reg.Delete("base"));
        CHECK(reg.Active() == nullptr);
    }

    // ---- pure runtime safety merge / trigger gating ----
    {
        using namespace Silenzio::AiSafety;
        // Blend is a weighted merge, never analytic + NN stacked.
        CHECK(std::fabs(MergeComponent(1.f, 1.f, 2, 0.5f, true) - 1.f) < 1e-6f);
        CHECK(std::fabs(MergeComponent(2.f, 4.f, 2, 0.25f, true) - 2.5f) < 1e-6f);
        CHECK(MergeComponent(1.f, 5.f, 0, 1.f, true) == 1.f);       // analytic
        CHECK(MergeComponent(1.f, 5.f, 1, 0.f, true) == 5.f);       // pure NN
        CHECK(MergeComponent(1.f, 5.f, 1, 1.f, false) == 1.f);      // fallback analytic
        CHECK(MergeComponent(NAN, 2.f, 1, 0.f, true) == 2.f);
        CHECK(ClampDegrees(20.f, 5.f) == 5.f && ClampDegrees(-20.f, 5.f) == -5.f);
        CHECK(ClampDegrees(NAN, 5.f) == 0.f);

        // NN output unusable outside CS2, without target, invalid/corrupt,
        // uncalibrated or in shadow mode.
        CHECK(!NnOutputUsable(false, true, true, true, false));
        CHECK(!NnOutputUsable(true, false, true, true, false));
        CHECK(!NnOutputUsable(true, true, false, true, false));
        CHECK(!NnOutputUsable(true, true, true, false, false));
        CHECK(!NnOutputUsable(true, true, true, true, true));
        CHECK(NnOutputUsable(true, true, true, true, false));

        // NN trigger never fires on an invisible target or when safety/model
        // conditions are not satisfied.
        CHECK(!NnTriggerMayFire(true, false, true, true, false, 0.99f, 0.5f));
        CHECK(!NnTriggerMayFire(false, true, true, true, false, 0.99f, 0.5f));
        CHECK(!NnTriggerMayFire(true, true, false, true, false, 0.99f, 0.5f));
        CHECK(!NnTriggerMayFire(true, true, true, false, false, 0.99f, 0.5f));
        CHECK(!NnTriggerMayFire(true, true, true, true, true, 0.99f, 0.5f));
        CHECK(!NnTriggerMayFire(true, true, true, true, false, 0.4f, 0.5f));
        CHECK(NnTriggerMayFire(true, true, true, true, false, 0.6f, 0.5f));

        // TriggerMachine still enforces delayBefore / sprayHold / cooldown even
        // when the NN trigger threshold is met for a visible target.
        using namespace Silenzio::TriggerMachine;
        Machine m;
        MachineCfg mc;
        mc.delayBeforeMs = 100.f;
        mc.delayAfterMs = 50.f;
        mc.sprayHoldMs = 200.f;
        mc.automatic = true;
        int downs = 0, ups = 0;
        auto cb = [&](bool down) { if (down) ++downs; else ++ups; };
        const bool nnOk = NnTriggerMayFire(true, true, true, true, false, 0.99f, 0.5f);
        CHECK(nnOk);
        // 30 ms < delayBefore: no fire yet.
        for (int i = 0; i < 3; ++i) m.Tick(0.010f, nnOk, 7, true, mc, cb);
        CHECK(downs == 0 && !m.mouseDown);
        // After crossing the 100 ms delay: fires.
        for (int i = 0; i < 10 && downs == 0; ++i) m.Tick(0.010f, nnOk, 7, true, mc, cb);
        CHECK(downs == 1 && m.mouseDown);
        // Invisible target immediately releases, never bypasses gates.
        m.Tick(0.010f, false, 0, false, mc, cb);
        CHECK(ups == 1 && !m.mouseDown);
    }

    // Self-recorder: compact .slzt only, memory-only writes nothing, delete works.
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "silenzio_selfrec_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        SelfRecorder& sr = SelfRecorder::Get();
        sr.DeleteAll();
        sr.Configure(true, true, dir.string());
        SelfCombatRow row{};
        row.aimDx = 0.1f; row.targetVisible = 1; row.shots = 2;
        sr.Push(row);
        sr.Flush();
        CHECK(sr.MemoryOnly() && sr.RamRows() == 1);
        CHECK(!fs::exists(dir));
        sr.Configure(true, false, dir.string());
        sr.Push(row);
        sr.Flush();
        CHECK(sr.RowCount() >= 2);
        CHECK(fs::exists(dir));
        bool foundSlzt = false, foundVideo = false;
        for (const auto& e : fs::recursive_directory_iterator(dir, ec)) {
            if (!e.is_regular_file()) continue;
            const std::string ext = e.path().extension().string();
            if (ext == ".slzt") foundSlzt = true;
            if (ext == ".mp4" || ext == ".webm" || ext == ".mkv" || ext == ".ts")
                foundVideo = true;
        }
        CHECK(foundSlzt && !foundVideo);
        sr.Configure(false, true, dir.string());
        sr.DeleteAll();
        CHECK(!fs::exists(dir));
    }

    std::printf(g_fail ? "policy_net_test: %d FAILED\n" : "policy_net_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
