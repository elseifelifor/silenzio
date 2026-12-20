// Silenzio — CS2/Tools/nn_train.cpp : offline trainer for module A (recoil MLP).
// Standalone C++17, no Windows API, no external libraries.
//
// Usage:
//   nn_train [jsonl-file-or-dir] [--out NnWeightsRecoil.h] [--epochs 200]
//
// Reads JSONL written by Nn::Recorder, splits by SPRAY (group split — never by frame),
// trains the fixed-shape MLP with Adam, prints MAE for zero / velocity*dt / MLP, and
// writes NnWeightsRecoil.h only when the MLP beats the analytic baseline on held-out sprays.
// Exit code 0 = weights exported, 2 = MLP lost (not exported), 1 = input/usage error.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "Silenzio/Nn/Nn.h"

using namespace Silenzio::Nn;

namespace fs = std::filesystem;

namespace {

constexpr int kIn  = kRecoilIn;
constexpr int kH1  = kRecoilH1;
constexpr int kH2  = kRecoilH2;
constexpr int kOut = kRecoilOut;

struct Sample {
    float x[kRecoilIn]{};
    float y[kRecoilOut]{};
    int   spray = 0;
    float velX = 0.f, velY = 0.f, dt = 0.f;
    bool  velOk = false;
    int   weapon = 0;
};

using Net = Mlp<kIn, kH1, kH2, kOut, false>;

// Same member names as Mlp: gradients and Adam moments share the flat layout.
struct Grad {
    float w1[kH1 * kIn]{};
    float b1[kH1]{};
    float w2[kH2 * kH1]{};
    float b2[kH2]{};
    float w3[kOut * kH2]{};
    float b3[kOut]{};
};

bool ParseField(const std::string& line, const char* key, double& out) {
    const std::string pat = std::string("\"") + key + "\":";
    size_t pos = line.find(pat);
    if (pos == std::string::npos) return false;
    const char* p = line.c_str() + pos + pat.size();
    while (*p == ' ' || *p == '\t') ++p;
    char* end = nullptr;
    const double v = std::strtod(p, &end);
    if (end == p || !std::isfinite(v)) return false;
    out = v;
    return true;
}

bool LoadFile(const fs::path& path, std::vector<Sample>& out, int& badLines) {
    std::ifstream in(path);
    if (!in) {
        std::printf("cannot open %s\n", path.string().c_str());
        return false;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        double spray = 0, shots = 0, dt = 0, sens = 0, fov = 1, weapon = 0;
        double px = 0, py = 0, vx = 0, vy = 0, velOk = 0, mx = 0, my = 0, dpx = 0, dpy = 0;
        const bool ok =
            ParseField(line, "spray", spray) && ParseField(line, "shots", shots) &&
            ParseField(line, "dt", dt) && ParseField(line, "sens", sens) &&
            ParseField(line, "fov", fov) && ParseField(line, "weapon", weapon) &&
            ParseField(line, "px", px) && ParseField(line, "py", py) &&
            ParseField(line, "vx", vx) && ParseField(line, "vy", vy) &&
            ParseField(line, "velOk", velOk) && ParseField(line, "mx", mx) &&
            ParseField(line, "my", my) && ParseField(line, "dpx", dpx) &&
            ParseField(line, "dpy", dpy);
        if (!ok || !(dt > 0.0) || !(shots > 0.0)) {
            ++badLines;
            continue;
        }
        Sample s{};
        RecoilInputs in;
        in.shots = static_cast<float>(shots);
        in.punchX = static_cast<float>(px);
        in.punchY = static_cast<float>(py);
        in.velX = static_cast<float>(vx);
        in.velY = static_cast<float>(vy);
        in.dt = static_cast<float>(dt);
        in.sens = static_cast<float>(sens);
        in.fovAdjust = static_cast<float>(fov);
        in.weaponDef = static_cast<float>(weapon);
        in.mouseDX = static_cast<float>(mx);
        in.mouseDY = static_cast<float>(my);
        in.velOk = velOk != 0.0;
        EncodeRecoil(in, s.x);
        s.y[0] = static_cast<float>(dpx);
        s.y[1] = static_cast<float>(dpy);
        s.spray = static_cast<int>(spray);
        s.velX = in.velX;
        s.velY = in.velY;
        s.dt = in.dt;
        s.velOk = in.velOk;
        s.weapon = static_cast<int>(weapon);
        out.push_back(s);
    }
    return true;
}

struct Trainer {
    Net net{};
    Grad g{}, m{}, v{};
    int step = 0;

    struct Cache {
        float x[kIn]{};
        float z1[kH1]{}, a1[kH1]{};
        float z2[kH2]{}, a2[kH2]{};
        float out[kOut]{};
    };

    void Forward(const float* x, Cache& c) const {
        for (int j = 0; j < kIn; ++j) c.x[j] = x[j];
        for (int i = 0; i < kH1; ++i) {
            float s = net.b1[i];
            for (int j = 0; j < kIn; ++j) s += net.w1[i * kIn + j] * x[j];
            c.z1[i] = s;
            c.a1[i] = Relu(s);
        }
        for (int i = 0; i < kH2; ++i) {
            float s = net.b2[i];
            for (int j = 0; j < kH1; ++j) s += net.w2[i * kH1 + j] * c.a1[j];
            c.z2[i] = s;
            c.a2[i] = Relu(s);
        }
        for (int o = 0; o < kOut; ++o) {
            float s = net.b3[o];
            for (int j = 0; j < kH2; ++j) s += net.w3[o * kH2 + j] * c.a2[j];
            c.out[o] = s;
        }
    }

    void Backward(const Cache& c, const float* y) {
        float dA2[kH2]{};
        for (int o = 0; o < kOut; ++o) {
            const float dO = c.out[o] - y[o]; // d(0.5*sum((out-y)^2))/d(out)
            for (int j = 0; j < kH2; ++j) {
                g.w3[o * kH2 + j] += dO * c.a2[j];
                dA2[j] += dO * net.w3[o * kH2 + j];
            }
            g.b3[o] += dO;
        }
        float dA1[kH1]{};
        for (int i = 0; i < kH2; ++i) {
            const float dZ = (c.z2[i] > 0.f) ? dA2[i] : 0.f;
            for (int j = 0; j < kH1; ++j) {
                g.w2[i * kH1 + j] += dZ * c.a1[j];
                dA1[j] += dZ * net.w2[i * kH1 + j];
            }
            g.b2[i] += dZ;
        }
        for (int i = 0; i < kH1; ++i) {
            const float dZ = (c.z1[i] > 0.f) ? dA1[i] : 0.f;
            for (int j = 0; j < kIn; ++j) g.w1[i * kIn + j] += dZ * c.x[j];
            g.b1[i] += dZ;
        }
    }

    void ZeroGrad() { g = Grad{}; }

    void Apply(float lr, int batch) {
        constexpr float b1 = 0.9f, b2 = 0.999f, eps = 1e-8f;
        const float inv = 1.f / static_cast<float>(batch);
        ++step;
        const float bc1 = 1.f - std::pow(b1, static_cast<float>(step));
        const float bc2 = 1.f - std::pow(b2, static_cast<float>(step));
        auto upd = [&](float* p, float* gg, float* mm, float* vv, int n) {
            for (int i = 0; i < n; ++i) {
                const float gv = gg[i] * inv;
                mm[i] = b1 * mm[i] + (1.f - b1) * gv;
                vv[i] = b2 * vv[i] + (1.f - b2) * gv * gv;
                p[i] -= lr * (mm[i] / bc1) / (std::sqrt(vv[i] / bc2) + eps);
            }
        };
        upd(net.w1, g.w1, m.w1, v.w1, kH1 * kIn);
        upd(net.b1, g.b1, m.b1, v.b1, kH1);
        upd(net.w2, g.w2, m.w2, v.w2, kH2 * kH1);
        upd(net.b2, g.b2, m.b2, v.b2, kH2);
        upd(net.w3, g.w3, m.w3, v.w3, kOut * kH2);
        upd(net.b3, g.b3, m.b3, v.b3, kOut);
    }
};

void InitNet(Net& net, std::mt19937& rng) {
    net = Net{};
    auto fill = [&](float* w, int rows, int cols) {
        const float lim = std::sqrt(6.f / static_cast<float>(rows + cols)); // Xavier
        std::uniform_real_distribution<float> d(-lim, lim);
        for (int i = 0; i < rows * cols; ++i) w[i] = d(rng);
    };
    fill(net.w1, kH1, kIn);
    fill(net.w2, kH2, kH1);
    fill(net.w3, kOut, kH2);
}

float MseNet(const Net& net, const std::vector<Sample>& data) {
    double sum = 0.0;
    for (const Sample& s : data) {
        float out[kOut]{};
        net.Forward(s.x, out);
        const double e0 = out[0] - s.y[0], e1 = out[1] - s.y[1];
        sum += 0.5 * (e0 * e0 + e1 * e1);
    }
    return data.empty() ? 0.f : static_cast<float>(sum / data.size());
}

// MAE is the mean over both output components (degrees).
float MaeZero(const std::vector<Sample>& data) {
    double sum = 0.0;
    for (const Sample& s : data)
        sum += 0.5 * (std::fabs(static_cast<double>(s.y[0])) + std::fabs(static_cast<double>(s.y[1])));
    return data.empty() ? 0.f : static_cast<float>(sum / data.size());
}

float MaeBaseline(const std::vector<Sample>& data) {
    double sum = 0.0;
    for (const Sample& s : data) {
        const double px = s.velOk ? static_cast<double>(s.velX) * s.dt : 0.0;
        const double py = s.velOk ? static_cast<double>(s.velY) * s.dt : 0.0;
        sum += 0.5 * (std::fabs(px - s.y[0]) + std::fabs(py - s.y[1]));
    }
    return data.empty() ? 0.f : static_cast<float>(sum / data.size());
}

float MaeNet(const Net& net, const std::vector<Sample>& data) {
    double sum = 0.0;
    for (const Sample& s : data) {
        float out[kOut]{};
        net.Forward(s.x, out);
        sum += 0.5 * (std::fabs(static_cast<double>(out[0] - s.y[0])) +
                      std::fabs(static_cast<double>(out[1] - s.y[1])));
    }
    return data.empty() ? 0.f : static_cast<float>(sum / data.size());
}

void PrintWeaponTable(const std::vector<Sample>& data) {
    std::map<int, std::array<double, 3>> acc; // count, sumDpx, sumDpy
    for (const Sample& s : data) {
        auto& a = acc[s.weapon];
        a[0] += 1.0;
        a[1] += s.y[0];
        a[2] += s.y[1];
    }
    std::printf("\nMLP did not beat the baseline; optional per-weapon mean punch delta:\n");
    std::printf("%-8s %8s %12s %12s\n", "weapon", "samples", "meanDpx", "meanDpy");
    for (const auto& kv : acc) {
        if (kv.second[0] < 20.0) continue;
        std::printf("%-8d %8.0f %12.5f %12.5f\n", kv.first, kv.second[0],
                    kv.second[1] / kv.second[0], kv.second[2] / kv.second[0]);
    }
}

bool WriteWeights(const std::string& path, const Net& net) {
    std::error_code ec;
    const fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::printf("cannot write %s\n", path.c_str());
        return false;
    }
    std::fprintf(f, "#pragma once\n");
    std::fprintf(f, "// Silenzio - NnWeightsRecoil.h : generated by CS2/Tools/nn_train.cpp. Do not edit by hand.\n");
    std::fprintf(f, "// Recoil MLP: exported only after beating the velocity*dt baseline on held-out sprays.\n\n");
    std::fprintf(f, "#include \"Nn.h\"\n\n");
    std::fprintf(f, "namespace Silenzio {\nnamespace NnWeights {\n\n");
    std::fprintf(f, "inline constexpr Nn::Mlp<Nn::kRecoilIn, Nn::kRecoilH1, Nn::kRecoilH2, Nn::kRecoilOut, false> kRecoil = {\n");

    // Scientific notation always carries a decimal point + exponent ("0f" is not a valid
    // C++ float literal without GNU extensions).
    auto emit = [&](const float* v, int n) {
        std::fprintf(f, "    { ");
        for (int i = 0; i < n; ++i)
            std::fprintf(f, "%s%.9ef", i ? ", " : "", static_cast<double>(v[i]));
        std::fprintf(f, " },\n");
    };
    emit(net.w1, kH1 * kIn);
    emit(net.b1, kH1);
    emit(net.w2, kH2 * kH1);
    emit(net.b2, kH2);
    emit(net.w3, kOut * kH2);
    emit(net.b3, kOut);
    std::fprintf(f, "};\n\n");
    std::fprintf(f, "} // namespace NnWeights\n} // namespace Silenzio\n");

    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}

void Usage() {
    std::printf("usage: nn_train [jsonl-file-or-dir] [--out NnWeightsRecoil.h] [--epochs 200]\n");
}

} // namespace

int main(int argc, char** argv) {
    std::string input = "nn_data";
    std::string outPath = "CS2/Include/Silenzio/Nn/NnWeightsRecoil.h";
    int epochs = 200;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--out" && i + 1 < argc) outPath = argv[++i];
        else if (a == "--epochs" && i + 1 < argc) epochs = std::max(1, std::atoi(argv[++i]));
        else if (a == "--help" || a == "-h") { Usage(); return 0; }
        else if (!a.empty() && a[0] != '-') input = a;
        else { Usage(); return 1; }
    }

    std::error_code ec;
    std::vector<fs::path> files;
    const fs::path inPath(input);
    if (fs::is_directory(inPath, ec)) {
        for (const auto& e : fs::directory_iterator(inPath, ec)) {
            if (e.is_regular_file() && e.path().extension() == ".jsonl")
                files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
    } else if (fs::is_regular_file(inPath, ec)) {
        files.push_back(inPath);
    }
    if (files.empty()) {
        std::printf("no .jsonl input found at %s\n", input.c_str());
        return 1;
    }

    std::vector<Sample> all;
    int badLines = 0;
    for (const fs::path& f : files)
        if (!LoadFile(f, all, badLines)) return 1;
    std::printf("loaded %zu samples from %zu file(s), %d bad line(s)\n",
                all.size(), files.size(), badLines);
    if (all.empty()) return 1;

    // ---- group split by spray ----------------------------------------------------------
    std::vector<int> sprays;
    sprays.reserve(all.size());
    for (const Sample& s : all) sprays.push_back(s.spray);
    std::sort(sprays.begin(), sprays.end());
    sprays.erase(std::unique(sprays.begin(), sprays.end()), sprays.end());
    if (sprays.size() < 2) {
        std::printf("need at least 2 sprays for a group split, got %zu\n", sprays.size());
        return 1;
    }
    {
        std::mt19937 splitRng(0xC0FFEEu);
        std::shuffle(sprays.begin(), sprays.end(), splitRng);
    }
    const size_t valSprays = std::max<size_t>(1, sprays.size() / 5);
    std::vector<int> valSet(sprays.begin(), sprays.begin() + valSprays);
    std::sort(valSet.begin(), valSet.end());

    std::vector<Sample> train, val;
    for (const Sample& s : all) {
        if (std::binary_search(valSet.begin(), valSet.end(), s.spray)) val.push_back(s);
        else train.push_back(s);
    }
    if (train.empty() || val.empty()) {
        std::printf("empty split after grouping: train=%zu val=%zu\n", train.size(), val.size());
        return 1;
    }
    std::printf("groups: %zu sprays total, %zu train / %zu val; samples: %zu train / %zu val\n",
                sprays.size(), sprays.size() - valSprays, valSprays, train.size(), val.size());

    // ---- baselines ---------------------------------------------------------------------
    const float maeZero = MaeZero(val);
    const float maeBaseline = MaeBaseline(val);

    // ---- train -------------------------------------------------------------------------
    std::mt19937 rng(12345u); // fixed seed: identical data -> identical weights
    Trainer tr;
    InitNet(tr.net, rng);
    Net bestNet = tr.net;
    float bestValMse = 1e30f;

    std::vector<size_t> order(train.size());
    std::iota(order.begin(), order.end(), 0);
    constexpr size_t kBatch = 32;

    for (int ep = 0; ep < epochs; ++ep) {
        std::shuffle(order.begin(), order.end(), rng);
        const float lr = 0.003f / (1.f + 0.005f * static_cast<float>(ep));
        for (size_t b = 0; b < order.size(); b += kBatch) {
            const size_t n = std::min(kBatch, order.size() - b);
            tr.ZeroGrad();
            for (size_t i = 0; i < n; ++i) {
                const Sample& s = train[order[b + i]];
                Trainer::Cache c;
                tr.Forward(s.x, c);
                tr.Backward(c, s.y);
            }
            tr.Apply(lr, static_cast<int>(n));
        }
        const float valMse = MseNet(tr.net, val);
        if (valMse < bestValMse) {
            bestValMse = valMse;
            bestNet = tr.net;
        }
    }

    const float maeMlp = MaeNet(bestNet, val);
    std::printf("\nheld-out MAE (degrees, mean of x/y):\n");
    std::printf("  zero            %.6f\n", maeZero);
    std::printf("  velocity*dt     %.6f\n", maeBaseline);
    std::printf("  MLP             %.6f\n", maeMlp);

    if (maeMlp < maeBaseline && maeMlp < maeZero) {
        if (!WriteWeights(outPath, bestNet)) return 1;
        std::printf("\nMLP beats the baseline -> wrote %s\n", outPath.c_str());
        return 0;
    }

    std::printf("\nMLP did not beat the analytic baseline -> %s left untouched (module A stays off)\n",
                outPath.c_str());
    PrintWeaponTable(val);
    return 2;
}
