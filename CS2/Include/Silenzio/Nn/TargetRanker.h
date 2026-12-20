#pragma once
// Silenzio — TargetRanker.h : module B scoring for already-gated candidates.
//
// The ranker never sees invisible enemies: callers build candidates only after the
// visibility/smoke gate. Its score is used only to pick between close distances and to
// steady switching; with a low confidence the caller falls back to the nearest target.

#include "Silenzio/Nn/Nn.h"
#include "Silenzio/Nn/NnWeights.h"

namespace Silenzio {
namespace Nn {

// Confidence in [0, 1] that this candidate is the right target.
inline float ScoreCandidate(const RankerInputs& in) {
    float x[kRankerIn];
    EncodeRanker(in, x);
    float out[kRankerOut]{};
    NnWeights::kRanker.Forward(x, out);
    return Sigmoid(out[0]);
}

} // namespace Nn
} // namespace Silenzio
