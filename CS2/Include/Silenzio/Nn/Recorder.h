#pragma once
// Silenzio — Recorder.h : JSONL recorder for both NN modules (Phase 2 + module B labels).
//
// Files live in `nn_data/` next to the exe, one pair per session:
//   recoil_<pid>_<tick>.jsonl  — one line per frame while shots > 0; the label is the
//                                next-frame punch delta (dpx, dpy), computed for free
//                                because punch is a game-side angle.
//   ranker_<pid>_<tick>.jsonl  — candidate features; label = 1 when the target took
//                                damage within 250 ms after our shot, else 0.
//
// `spray` groups recoil frames, `round` groups ranker frames; trainers split by group
// (never per frame) so one spray/round cannot leak into both train and validation.

#include <Windows.h>
#include <cstdio>
#include <cstdint>
#include <cstring>

#include "Silenzio/Nn/Nn.h"

namespace Silenzio {
namespace Nn {

class Recorder {
public:
    static constexpr double kLabelWindowMs = 250.0;
    static constexpr int    kMaxPending    = 16;

    static Recorder& Get() {
        static Recorder inst;
        return inst;
    }

    bool enabled() const { return enabled_; }

    void SetEnabled(bool on) {
        if (on == enabled_) return;
        enabled_ = on;
        if (on) Open(); else Close();
    }

    // ---- module A: recoil ------------------------------------------------------------
    struct Frame {
        int   shots = 0;
        float punchX = 0.f, punchY = 0.f;
        float velX = 0.f, velY = 0.f;
        bool  velOk = false;
        float dt = 0.f, sens = 0.f, fovAdjust = 1.f;
        int   weaponDef = 0;
        float mouseDX = 0.f, mouseDY = 0.f;
    };

    // Call once per combat frame while recording. Frame with shots <= 0 ends a spray.
    void PushFrame(const Frame& f) {
        if (!enabled_ || !recoilFile_) return;
        if (f.shots <= 0) {
            inSpray_ = false;
            hasPrev_ = false;
            return;
        }
        if (!inSpray_ || (hasPrev_ && f.shots < prev_.shots)) {
            inSpray_ = true;
            ++spray_;
            hasPrev_ = false;
        }
        if (hasPrev_) {
            // label for the previous frame = punch[t+1] - punch[t]
            const float dpx = f.punchX - prev_.punchX;
            const float dpy = f.punchY - prev_.punchY;
            WriteRecoil(prev_, dpx, dpy);
        }
        prev_ = f;
        hasPrev_ = true;
    }

    int RecoilSamples() const { return recoilSamples_; }
    const char* RecoilPath() const { return recoilPath_; }

    // ---- module B: target ranker -------------------------------------------------------
    void SetRound(int round) { round_ = round; }

    // Candidate that we are about to shoot / are shooting. Written once its 250 ms label
    // window closes with the label given by OnHit.
    void PushRanker(const RankerInputs& in, uintptr_t pawn, double nowMs) {
        if (!enabled_ || !rankerFile_) return;
        FlushExpired(nowMs);
        if (pendingCount_ >= kMaxPending) return; // bounded, never allocates
        Pending& p = pending_[pendingCount_++];
        EncodeRanker(in, p.feat);
        p.pawn = pawn;
        p.tMs = nowMs;
        p.round = round_;
    }

    // Damage landed on `pawn`: label every pending sample for it inside the window as 1.
    void OnHit(uintptr_t pawn, double nowMs) {
        if (!enabled_ || !rankerFile_) return;
        for (int i = 0; i < pendingCount_; ) {
            Pending& p = pending_[i];
            const double age = nowMs - p.tMs;
            if (p.pawn == pawn && age >= 0.0 && age <= kLabelWindowMs) {
                WriteRanker(p, 1);
                pending_[i] = pending_[--pendingCount_];
            } else {
                ++i;
            }
        }
        FlushExpired(nowMs);
    }

    void Tick(double nowMs) {
        if (enabled_ && rankerFile_) FlushExpired(nowMs);
    }

    int RankerSamples() const { return rankerSamples_; }
    const char* RankerPath() const { return rankerPath_; }

private:
    Recorder() = default;
    ~Recorder() { Close(); }
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    struct Pending {
        float     feat[kRankerIn]{};
        uintptr_t pawn = 0;
        double    tMs = 0.0;
        int       round = 0;
    };

    void Open() {
        char dir[MAX_PATH]{};
        char mod[MAX_PATH]{};
        if (!GetModuleFileNameA(nullptr, mod, MAX_PATH)) return;
        char* slash = std::strrchr(mod, '\\');
        if (!slash) slash = std::strrchr(mod, '/');
        if (slash) *slash = 0;
        std::snprintf(dir, sizeof(dir), "%s\\nn_data", mod);
        CreateDirectoryA(dir, nullptr);

        const unsigned long pid = GetCurrentProcessId();
        const unsigned long long tick = static_cast<unsigned long long>(GetTickCount64());
        if (!recoilPath_[0])
            std::snprintf(recoilPath_, sizeof(recoilPath_), "%s\\recoil_%lu_%llu.jsonl",
                          dir, pid, tick);
        if (!rankerPath_[0])
            std::snprintf(rankerPath_, sizeof(rankerPath_), "%s\\ranker_%lu_%llu.jsonl",
                          dir, pid, tick);
        if (!recoilFile_) recoilFile_ = std::fopen(recoilPath_, "wb");
        if (!rankerFile_) rankerFile_ = std::fopen(rankerPath_, "wb");
    }

    void Close() {
        if (recoilFile_) { std::fflush(recoilFile_); std::fclose(recoilFile_); recoilFile_ = nullptr; }
        if (rankerFile_) { std::fflush(rankerFile_); std::fclose(rankerFile_); rankerFile_ = nullptr; }
        // start a fresh file on the next recording session
        recoilPath_[0] = 0;
        rankerPath_[0] = 0;
        inSpray_ = false;
        hasPrev_ = false;
        pendingCount_ = 0;
    }

    void WriteRecoil(const Frame& f, float dpx, float dpy) {
        std::fprintf(recoilFile_,
            "{\"spray\":%d,\"shots\":%d,\"dt\":%.6g,\"sens\":%.6g,\"fov\":%.6g,"
            "\"weapon\":%d,\"px\":%.6g,\"py\":%.6g,\"vx\":%.6g,\"vy\":%.6g,"
            "\"velOk\":%d,\"mx\":%.6g,\"my\":%.6g,\"dpx\":%.6g,\"dpy\":%.6g}\n",
            spray_, f.shots, f.dt, f.sens, f.fovAdjust, f.weaponDef,
            f.punchX, f.punchY, f.velX, f.velY, f.velOk ? 1 : 0,
            f.mouseDX, f.mouseDY, dpx, dpy);
        ++recoilSamples_;
        if ((recoilSamples_ & 63) == 0) std::fflush(recoilFile_);
    }

    void WriteRanker(const Pending& p, int label) {
        std::fprintf(rankerFile_, "{\"round\":%d,\"label\":%d,\"feat\":[", p.round, label);
        for (int i = 0; i < kRankerIn; ++i)
            std::fprintf(rankerFile_, "%s%.6g", i ? "," : "", p.feat[i]);
        std::fprintf(rankerFile_, "]}\n");
        ++rankerSamples_;
        if ((rankerSamples_ & 15) == 0) std::fflush(rankerFile_);
    }

    void FlushExpired(double nowMs) {
        for (int i = 0; i < pendingCount_; ) {
            const double age = nowMs - pending_[i].tMs;
            if (age > kLabelWindowMs) {
                WriteRanker(pending_[i], 0);
                pending_[i] = pending_[--pendingCount_];
            } else {
                ++i;
            }
        }
    }

    bool   enabled_ = false;
    FILE*  recoilFile_ = nullptr;
    FILE*  rankerFile_ = nullptr;
    char   recoilPath_[MAX_PATH]{};
    char   rankerPath_[MAX_PATH]{};

    bool   inSpray_ = false;
    bool   hasPrev_ = false;
    int    spray_ = 0;
    Frame  prev_{};
    int    recoilSamples_ = 0;

    int    round_ = 1;
    Pending pending_[kMaxPending]{};
    int    pendingCount_ = 0;
    int    rankerSamples_ = 0;
};

} // namespace Nn
} // namespace Silenzio
