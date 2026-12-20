// Checks for Nn.h (manual MLP forward pass) and the generated weight headers (shape + trained values).
// No game, no Windows API. Build + run:
//   g++ -std=c++17 -Wall -Wextra -I../Include nn_test.cpp -o nn_test && ./nn_test
#include <cstdio>
#include <cmath>

#include "Silenzio/Nn/Nn.h"
#include "Silenzio/Nn/NnWeights.h"

using namespace Silenzio;
using namespace Silenzio::Nn;

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)
static bool Near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

int main() {
    // ---- manually computed MLP: 2 -> 2 -> 2 -> 1, ReLU hidden, linear output ---------
    // in  = {1, -2}
    // z1  = {1*1 + 0*(-2) + 0.5, 0*1 + 1*(-2) + 1} = {1.5, -1} -> a1 = {1.5, 0}
    // z2  = {1*1.5 + 1*0 + 0, 2*1.5 + (-1)*0 + 0.5} = {1.5, 3.5} -> a2 = {1.5, 3.5}
    // out = 1*1.5 + (-1)*3.5 + 0.25 = -1.75
    Mlp<2, 2, 2, 1, false> m{};
    m.w1[0] = 1.f;  m.w1[1] = 0.f;   // row 0 (to neuron 0)
    m.w1[2] = 0.f;  m.w1[3] = 1.f;   // row 1
    m.b1[0] = 0.5f; m.b1[1] = 1.f;
    m.w2[0] = 1.f;  m.w2[1] = 1.f;   // row 0
    m.w2[2] = 2.f;  m.w2[3] = -1.f;  // row 1
    m.b2[0] = 0.f;  m.b2[1] = 0.5f;
    m.w3[0] = 1.f;  m.w3[1] = -1.f;
    m.b3[0] = 0.25f;

    const float in[2] = { 1.f, -2.f };
    float out[1] = { 0.f };
    m.Forward(in, out);
    CHECK(Near(out[0], -1.75f, 1e-5f));

    // zero network: every output is the zero bias
    {
        Mlp<2, 2, 2, 1, false> z{};
        z.Forward(in, out);
        CHECK(out[0] == 0.f);
    }

    // tanh variant: single hidden neuron, check against std::tanh of the manual sum
    {
        Mlp<1, 1, 1, 1, true> th{};
        th.w1[0] = 2.f; th.b1[0] = -0.5f;       // tanh(2*0.5-0.5)=tanh(0.5)
        th.w2[0] = 1.f; th.b2[0] = 0.f;         // tanh(tanh(0.5))
        th.w3[0] = 3.f; th.b3[0] = 1.f;
        const float x = 0.5f;
        float y = 0.f;
        th.Forward(&x, &y);
        const float expect = 3.f * std::tanh(std::tanh(2.f * x - 0.5f)) + 1.f;
        CHECK(Near(y, expect, 1e-5f));
    }

    // ---- generated weight headers compile and shapes match Nn.h -----------------------
    static_assert(decltype(NnWeights::kRecoil)::kIn  == kRecoilIn,  "recoil in");
    static_assert(decltype(NnWeights::kRecoil)::kH1  == kRecoilH1,  "recoil h1");
    static_assert(decltype(NnWeights::kRecoil)::kH2  == kRecoilH2,  "recoil h2");
    static_assert(decltype(NnWeights::kRecoil)::kOut == kRecoilOut, "recoil out");
    static_assert(decltype(NnWeights::kRanker)::kIn  == kRankerIn,  "ranker in");
    static_assert(decltype(NnWeights::kRanker)::kH1  == kRankerH1,  "ranker h1");
    static_assert(decltype(NnWeights::kRanker)::kH2  == kRankerH2,  "ranker h2");
    static_assert(decltype(NnWeights::kRanker)::kOut == kRankerOut, "ranker out");
    static_assert(sizeof(NnWeights::kRecoil.w1) == sizeof(float) * kRecoilH1 * kRecoilIn, "w1 size");
    static_assert(sizeof(NnWeights::kRanker.w3) == sizeof(float) * kRankerOut * kRankerH2, "ranker w3 size");

    // trained recoil weights: finite output, and no longer the all-zero stub
    {
        RecoilInputs f;
        f.shots = 10.f;
        f.punchX = 3.f;
        f.punchY = -0.5f;
        f.velX = -20.f;
        f.velY = 4.f;
        f.dt = 1.f / 64.f;
        f.sens = 1.f;
        f.fovAdjust = 1.f;
        f.weaponDef = 7.f;
        f.mouseDX = 0.f;
        f.mouseDY = 0.f;
        f.velOk = true;
        float in[kRecoilIn];
        EncodeRecoil(f, in);
        float recoilOut[kRecoilOut] = {};
        NnWeights::kRecoil.Forward(in, recoilOut);
        CHECK(std::isfinite(recoilOut[0]) && std::isfinite(recoilOut[1]));
        CHECK(std::fabs(recoilOut[0]) + std::fabs(recoilOut[1]) > 1e-6f);

        // trained ranker weights: finite sigmoid output and no longer the all-zero stub
        const float rankIn[kRankerIn] = { 0.2f, 0.4f, 0.8f, 0.3f, 0.f, 1.f, 0.4f, 0.2f };
        float rankOut[kRankerOut] = { 1.f };
        NnWeights::kRanker.Forward(rankIn, rankOut);
        CHECK(std::isfinite(rankOut[0]));
        CHECK(std::fabs(rankOut[0]) > 1e-6f);
        CHECK(Sigmoid(rankOut[0]) > 0.f && Sigmoid(rankOut[0]) < 1.f);
    }

    // ---- feature encoding layout -------------------------------------------------------
    {
        RecoilInputs f;
        f.shots = 30.f;
        f.punchX = 10.f;
        f.punchY = -10.f;
        f.velX = 100.f;
        f.velY = 0.f;
        f.dt = 1.f / 60.f;
        f.sens = 1.f;
        f.fovAdjust = 1.f;
        f.weaponDef = 64.f;
        f.mouseDX = 10.f;
        f.mouseDY = -10.f;
        f.velOk = true;
        float x[kRecoilIn];
        EncodeRecoil(f, x);
        CHECK(Near(x[0], 1.f, 1e-6f));
        CHECK(Near(x[1], 1.f, 1e-6f));
        CHECK(Near(x[2], -1.f, 1e-6f));
        CHECK(Near(x[3], 1.f, 1e-6f));
        CHECK(Near(x[5], 1.f, 1e-6f));
        CHECK(Near(x[8], 1.f, 1e-6f));
        CHECK(Near(x[11], 1.f, 1e-6f));
    }

    std::printf(g_fail ? "nn_test: %d FAILED\n" : "nn_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
