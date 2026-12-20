// Silenzio - CS2/Tools/ranker_train.cpp : offline trainer for module B (target ranker).
// Standalone C++17, no Windows API, no external libraries.
//
// Usage:
//   ranker_train [jsonl-file-or-dir] [--out NnWeightsRanker.h] [--epochs 220] [--folds 6] [--seed N] [--threshold 0.45]
//
// Reads the JSONL written by CS2/Tools/pro_aim_extract (one candidate row per line).
// Features are encoded with the same Nn::EncodeRanker as runtime.  Matches, not rows,
// define the folds: every part of a pro series stays in one held-out fold.  A model is
// trained on each K-1 fold split, predicts the held-out fold (out-of-fold), and is
// compared with the nearest-candidate baseline on candidate-set top-1 selection using
// the real runtime decision (best score >= threshold, otherwise nearest fallback).
// Weights are written to NnWeightsRanker.h only when the out-of-fold model beats the
// nearest baseline on both all multi-candidate sets and multi-candidate sets that
// contain a positive hit, with AUC > 0.5.
// Exit code 0 = weights exported, 2 = model lost (not exported), 1 = input/usage error.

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

constexpr int kIn  = kRankerIn;
constexpr int kH1  = kRankerH1;
constexpr int kH2  = kRankerH2;
constexpr int kOut = kRankerOut;

using Net = Mlp<kIn, kH1, kH2, kOut, false>;

struct Row {
    float x[kIn]{};
    float y = 0.f;
    int   sample = 0;
    int   matchIdx = -1;
    std::string match;
};

// Same flat layout and parameter names as Mlp, used for gradients and Adam moments.
struct Grad {
    float w1[kH1 * kIn]{};
    float b1[kH1]{};
    float w2[kH2 * kH1]{};
    float b2[kH2]{};
    float w3[kOut * kH2]{};
    float b3[kOut]{};
};

bool ParseDoubleAfter(const std::string& line, const char* key, double& out) {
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

bool ParseStringAfter(const std::string& line, const char* key, std::string& out) {
    const std::string pat = std::string("\"") + key + "\":\"";
    size_t pos = line.find(pat);
    if (pos == std::string::npos) return false;
    const size_t start = pos + pat.size();
    const size_t end = line.find('"', start);
    if (end == std::string::npos || end == start) return false;
    out = line.substr(start, end - start);
    return true;
}

bool ParseFeat(const std::string& line, float out[kIn]) {
    const std::string pat = "\"feat\":[";
    size_t pos = line.find(pat);
    if (pos == std::string::npos) return false;
    const char* p = line.c_str() + pos + pat.size();
    for (int i = 0; i < kIn; ++i) {
        while (*p == ' ' || *p == '\t' || *p == ',') ++p;
        char* end = nullptr;
        const double v = std::strtod(p, &end);
        if (end == p || !std::isfinite(v)) return false;
        out[i] = static_cast<float>(v);
        p = end;
    }
    while (*p == ' ' || *p == '\t') ++p;
    return *p == ']';
}

bool LoadFile(const fs::path& path, std::vector<Row>& out, int& badLines) {
    std::ifstream in(path);
    if (!in) {
        std::printf("cannot open %s\n", path.string().c_str());
        return false;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        double sample = 0.0, label = 0.0;
        std::string match;
        float raw[kIn]{};
        if (!ParseDoubleAfter(line, "sample", sample) ||
            !ParseDoubleAfter(line, "label", label) ||
            !ParseStringAfter(line, "match", match) || !ParseFeat(line, raw) ||
            !std::isfinite(sample) || !std::isfinite(label)) {
            ++badLines;
            continue;
        }
        Row r;
        r.sample = static_cast<int>(sample);
        r.y = label > 0.5 ? 1.f : 0.f;
        r.match = match;
        RankerInputs f;
        f.distNorm = raw[0];
        f.depth = raw[1];
        f.health = raw[2];
        f.distance = raw[3];
        f.spottedAgeMs = raw[4];
        f.bonesOk = raw[5];
        f.speed = raw[6];
        f.candidates = raw[7];
        EncodeRanker(f, r.x);
        out.push_back(std::move(r));
    }
    return true;
}

inline float SigmoidStable(float v) {
    if (v >= 0.f) {
        const float e = std::exp(-v);
        return 1.f / (1.f + e);
    }
    const float e = std::exp(v);
    return e / (1.f + e);
}

inline float BceWithLogits(float logit, float y) {
    const float m = logit > 0.f ? logit : 0.f;
    return m - logit * y + std::log1p(std::exp(-std::fabs(logit)));
}

void InitNet(Net& net, uint32_t seed) {
    net = Net{};
    std::mt19937 rng(seed);
    auto fill = [&](float* w, int rows, int cols) {
        const float sd = std::sqrt(2.f / static_cast<float>(rows + cols));
        std::normal_distribution<float> d(0.f, sd);
        for (int i = 0; i < rows * cols; ++i) w[i] = d(rng);
    };
    fill(net.w1, kH1, kIn);
    fill(net.w2, kH2, kH1);
    fill(net.w3, kOut, kH2);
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

    // Gradient of mean binary cross-entropy over the rows already accumulated in caches.
    void Backward(const Cache& c, float target) {
        const float p = SigmoidStable(c.out[0]);
        const float dOut = p - target;
        float dA2[kH2]{};
        for (int j = 0; j < kH2; ++j) {
            g.w3[j] += dOut * c.a2[j];
            dA2[j] += dOut * net.w3[j];
        }
        g.b3[0] += dOut;

        float dA1[kH1]{};
        for (int i = 0; i < kH2; ++i) {
            const float dZ = c.z2[i] > 0.f ? dA2[i] : 0.f;
            for (int j = 0; j < kH1; ++j) {
                g.w2[i * kH1 + j] += dZ * c.a1[j];
                dA1[j] += dZ * net.w2[i * kH1 + j];
            }
            g.b2[i] += dZ;
        }
        for (int i = 0; i < kH1; ++i) {
            const float dZ = c.z1[i] > 0.f ? dA1[i] : 0.f;
            for (int j = 0; j < kIn; ++j) g.w1[i * kIn + j] += dZ * c.x[j];
            g.b1[i] += dZ;
        }
    }

    void ZeroGrad() { g = Grad{}; }

    void Apply(float lr, int batch) {
        constexpr float beta1 = 0.9f, beta2 = 0.999f, eps = 1e-8f, l2 = 1e-5f;
        const float inv = 1.f / static_cast<float>(batch);
        ++step;
        const float bc1 = 1.f - std::pow(beta1, static_cast<float>(step));
        const float bc2 = 1.f - std::pow(beta2, static_cast<float>(step));
        auto upd = [&](float* p, const float* gg, float* mm, float* vv, int n, bool decay) {
            for (int i = 0; i < n; ++i) {
                const float gv = gg[i] * inv + (decay ? l2 * p[i] : 0.f);
                mm[i] = beta1 * mm[i] + (1.f - beta1) * gv;
                vv[i] = beta2 * vv[i] + (1.f - beta2) * gv * gv;
                p[i] -= lr * (mm[i] / bc1) / (std::sqrt(vv[i] / bc2) + eps);
            }
        };
        upd(net.w1, g.w1, m.w1, v.w1, kH1 * kIn, true);
        upd(net.b1, g.b1, m.b1, v.b1, kH1, false);
        upd(net.w2, g.w2, m.w2, v.w2, kH2 * kH1, true);
        upd(net.b2, g.b2, m.b2, v.b2, kH2, false);
        upd(net.w3, g.w3, m.w3, v.w3, kOut * kH2, true);
        upd(net.b3, g.b3, m.b3, v.b3, kOut, false);
    }
};

Net TrainModel(const std::vector<Row>& rows, const std::vector<int>& trainIdx,
               uint32_t seed, int epochs) {
    Trainer tr;
    InitNet(tr.net, seed);
    std::mt19937 rng(seed ^ 0x9E3779B9u);
    std::vector<int> order = trainIdx;
    constexpr int kBatch = 32;
    for (int ep = 0; ep < epochs; ++ep) {
        std::shuffle(order.begin(), order.end(), rng);
        const float lr = 0.01f / (1.f + 0.003f * static_cast<float>(ep));
        for (size_t b = 0; b < order.size(); b += kBatch) {
            const size_t n = std::min<size_t>(kBatch, order.size() - b);
            tr.ZeroGrad();
            for (size_t i = 0; i < n; ++i) {
                const Row& r = rows[static_cast<size_t>(order[b + i])];
                Trainer::Cache c;
                tr.Forward(r.x, c);
                tr.Backward(c, r.y);
            }
            tr.Apply(lr, static_cast<int>(n));
        }
    }
    return tr.net;
}

// Calibration applied after training: Platt scaling (1-D logistic regression on the
// training logits).  It preserves candidate ordering while making the exported score a
// usable probability for the runtime confidence threshold.
Net Calibrate(Net net, const std::vector<Row>& rows, const std::vector<int>& trainIdx) {
    if (trainIdx.empty()) return net;
    std::vector<float> z;
    z.reserve(trainIdx.size());
    for (int idx : trainIdx) {
        const Row& r = rows[static_cast<size_t>(idx)];
        float out[kOut]{};
        net.Forward(r.x, out);
        z.push_back(out[0]);
    }
    double a = 1.0, b = 0.0;
    constexpr double l2 = 1e-3;
    for (int it = 0; it < 40; ++it) {
        double ga = 0.0, gb = 0.0, haa = l2, hab = 0.0, hbb = l2;
        for (size_t i = 0; i < z.size(); ++i) {
            const double zi = static_cast<double>(z[i]);
            const double yi = static_cast<double>(rows[static_cast<size_t>(trainIdx[i])].y);
            const double s = a * zi + b;
            const double p = s >= 0.0 ? 1.0 / (1.0 + std::exp(-s)) : std::exp(s) / (1.0 + std::exp(s));
            const double d = p - yi;
            const double w = p * (1.0 - p);
            ga += d * zi;
            gb += d;
            haa += w * zi * zi;
            hab += w * zi;
            hbb += w;
        }
        const double det = haa * hbb - hab * hab;
        if (!(det > 1e-12)) break;
        const double da = (hbb * ga - hab * gb) / det;
        const double db = (haa * gb - hab * ga) / det;
        a -= da;
        b -= db;
        if (a < 1e-3) a = 1e-3;
        if (std::fabs(da) + std::fabs(db) < 1e-9) break;
    }
    const float af = static_cast<float>(a);
    const float bf = static_cast<float>(b);
    for (int j = 0; j < kOut * kH2; ++j) net.w3[j] *= af;
    net.b3[0] = net.b3[0] * af + bf;
    return net;
}

float Predict(const Net& net, const float x[kIn]) {
    float out[kOut]{};
    net.Forward(x, out);
    return SigmoidStable(out[0]);
}

struct Metrics {
    double logLoss = 0.0;
    double auc = 0.0;
    double modelAll = 0.0, nearestAll = 0.0, argmaxAll = 0.0;
    double modelPos = 0.0, nearestPos = 0.0, argmaxPos = 0.0;
    int multiSets = 0, posMultiSets = 0, usedSets = 0;
};

Metrics Evaluate(const std::vector<Row>& rows, const std::vector<double>& prob, float threshold) {
    Metrics m;
    const size_t n = rows.size();
    double ll = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double p = std::min(1.0 - 1e-12, std::max(1e-12, prob[i]));
        const double y = static_cast<double>(rows[i].y);
        ll += -(y * std::log(p) + (1.0 - y) * std::log(1.0 - p));
    }
    m.logLoss = n ? ll / static_cast<double>(n) : 0.0;

    // AUC via average ranks, with ties sharing the mean rank.
    std::vector<size_t> ord(n);
    std::iota(ord.begin(), ord.end(), 0);
    std::sort(ord.begin(), ord.end(), [&](size_t a, size_t b) {
        if (prob[a] != prob[b]) return prob[a] < prob[b];
        return a < b;
    });
    double n1 = 0.0, n0 = 0.0, rankSumPos = 0.0;
    for (size_t i = 0; i < n;) {
        size_t j = i + 1;
        while (j < n && prob[ord[j]] == prob[ord[i]]) ++j;
        const double avgRank = 0.5 * (static_cast<double>(i + 1) + static_cast<double>(j));
        for (size_t k = i; k < j; ++k) {
            if (rows[ord[k]].y > 0.5f) {
                n1 += 1.0;
                rankSumPos += avgRank;
            } else {
                n0 += 1.0;
            }
        }
        i = j;
    }
    m.auc = (n1 > 0.0 && n0 > 0.0)
                ? (rankSumPos - n1 * (n1 + 1.0) * 0.5) / (n1 * n0)
                : 0.0;

    std::map<int, std::vector<size_t>> sets;
    for (size_t i = 0; i < n; ++i) sets[rows[i].sample].push_back(i);
    int modelAllHits = 0, nearestAllHits = 0, argmaxAllHits = 0;
    int modelPosHits = 0, nearestPosHits = 0, argmaxPosHits = 0;
    int used = 0;
    for (const auto& kv : sets) {
        const auto& idx = kv.second;
        if (idx.size() < 2) continue;
        size_t nearest = idx.front(), best = idx.front();
        bool anyPos = false;
        for (size_t i : idx) {
            if (rows[i].x[0] < rows[nearest].x[0]) nearest = i;
            if (prob[i] > prob[best]) best = i;
            if (rows[i].y > 0.5f) anyPos = true;
        }
        // Exact runtime decision: use the model only when its best confidence reaches
        // the threshold, otherwise keep the nearest candidate.
        const bool useModel = prob[best] >= static_cast<double>(threshold);
        const size_t picked = useModel ? best : nearest;
        if (useModel) ++used;
        ++m.multiSets;
        nearestAllHits += rows[nearest].y > 0.5f ? 1 : 0;
        argmaxAllHits += rows[best].y > 0.5f ? 1 : 0;
        modelAllHits += rows[picked].y > 0.5f ? 1 : 0;
        if (anyPos) {
            ++m.posMultiSets;
            nearestPosHits += rows[nearest].y > 0.5f ? 1 : 0;
            argmaxPosHits += rows[best].y > 0.5f ? 1 : 0;
            modelPosHits += rows[picked].y > 0.5f ? 1 : 0;
        }
    }
    m.usedSets = used;
    if (m.multiSets > 0) {
        m.modelAll = static_cast<double>(modelAllHits) / m.multiSets;
        m.nearestAll = static_cast<double>(nearestAllHits) / m.multiSets;
        m.argmaxAll = static_cast<double>(argmaxAllHits) / m.multiSets;
    }
    if (m.posMultiSets > 0) {
        m.modelPos = static_cast<double>(modelPosHits) / m.posMultiSets;
        m.nearestPos = static_cast<double>(nearestPosHits) / m.posMultiSets;
        m.argmaxPos = static_cast<double>(argmaxPosHits) / m.posMultiSets;
    }
    return m;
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
    std::fprintf(f, "// Silenzio - NnWeightsRanker.h : generated by CS2/Tools/ranker_train.cpp. Do not edit by hand.\n");
    std::fprintf(f, "// Ranker MLP: exported only after beating nearest-candidate selection on held-out matches.\n\n");
    std::fprintf(f, "#include \"Nn.h\"\n\n");
    std::fprintf(f, "namespace Silenzio {\nnamespace NnWeights {\n\n");
    std::fprintf(f, "inline constexpr Nn::Mlp<Nn::kRankerIn, Nn::kRankerH1, Nn::kRankerH2, Nn::kRankerOut, false> kRanker = {\n");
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
    std::printf("usage: ranker_train [jsonl-file-or-dir] [--out NnWeightsRanker.h] [--epochs 220] [--folds 6] [--seed N] [--threshold 0.45]\n");
}

} // namespace

int main(int argc, char** argv) {
    std::string input = "ranker_data";
    std::string outPath = "CS2/Include/Silenzio/Nn/NnWeightsRanker.h";
    int epochs = 220;
    int folds = 6;
    uint32_t seed = 0u;
    float threshold = 0.45f;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--out" && i + 1 < argc) outPath = argv[++i];
        else if (a == "--epochs" && i + 1 < argc) epochs = std::max(1, std::atoi(argv[++i]));
        else if (a == "--folds" && i + 1 < argc) folds = std::max(2, std::atoi(argv[++i]));
        else if (a == "--seed" && i + 1 < argc) seed = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (a == "--threshold" && i + 1 < argc) threshold = static_cast<float>(std::atof(argv[++i]));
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

    std::vector<Row> rows;
    int badLines = 0;
    for (const fs::path& f : files)
        if (!LoadFile(f, rows, badLines)) return 1;
    std::printf("loaded %zu candidate rows from %zu file(s), %d bad line(s)\n",
                rows.size(), files.size(), badLines);
    if (badLines > 0) {
        std::printf("bad input lines are fatal for ranker training\n");
        return 1;
    }
    if (rows.size() < 64) {
        std::printf("need at least 64 rows, got %zu\n", rows.size());
        return 1;
    }

    std::vector<std::string> matches;
    for (const Row& r : rows) matches.push_back(r.match);
    std::sort(matches.begin(), matches.end());
    matches.erase(std::unique(matches.begin(), matches.end()), matches.end());
    if (static_cast<int>(matches.size()) < 2) {
        std::printf("need at least 2 match groups for held-out validation, got %zu\n", matches.size());
        return 1;
    }
    for (Row& r : rows) {
        r.matchIdx = static_cast<int>(std::lower_bound(matches.begin(), matches.end(), r.match) - matches.begin());
    }
    folds = std::min<int>(folds, static_cast<int>(matches.size()));

    // Shuffle match groups deterministically, then round-robin into K folds.
    std::vector<int> matchOrder(matches.size());
    std::iota(matchOrder.begin(), matchOrder.end(), 0);
    {
        std::mt19937 shuffleRng(0xBEEFu);
        std::shuffle(matchOrder.begin(), matchOrder.end(), shuffleRng);
    }
    std::vector<int> matchFold(matches.size(), 0);
    for (size_t i = 0; i < matchOrder.size(); ++i)
        matchFold[static_cast<size_t>(matchOrder[i])] = static_cast<int>(i % static_cast<size_t>(folds));

    std::vector<double> oof(rows.size(), 0.0);
    int posRows = 0;
    for (const Row& r : rows) if (r.y > 0.5f) ++posRows;
    std::printf("matches: %zu, folds: %d, positives: %d/%zu (%.1f%%)\n",
                matches.size(), folds, posRows, rows.size(), 100.0 * posRows / rows.size());

    for (int fold = 0; fold < folds; ++fold) {
        std::vector<int> trainIdx, valIdx;
        for (size_t i = 0; i < rows.size(); ++i) {
            if (matchFold[static_cast<size_t>(rows[i].matchIdx)] == fold)
                valIdx.push_back(static_cast<int>(i));
            else
                trainIdx.push_back(static_cast<int>(i));
        }
        if (trainIdx.empty() || valIdx.empty()) {
            std::printf("empty fold %d after match grouping (train=%zu val=%zu)\n",
                        fold, trainIdx.size(), valIdx.size());
            return 1;
        }
        const Net net = Calibrate(
            TrainModel(rows, trainIdx, seed + static_cast<uint32_t>(fold) * 7919u, epochs),
            rows, trainIdx);
        for (int i : valIdx)
            oof[static_cast<size_t>(i)] = Predict(net, rows[static_cast<size_t>(i)].x);
        std::printf("fold %d: train=%zu val=%zu\n", fold, trainIdx.size(), valIdx.size());
    }

    const Metrics m = Evaluate(rows, oof, threshold);
    std::printf("\nout-of-fold held-out metrics (grouped by match, threshold %.2f):\n", threshold);
    std::printf("  candidate sets with >1 candidate: %d (ranker used on %d)\n", m.multiSets, m.usedSets);
    std::printf("  top-1 hit accuracy (all multi sets):      model %.4f  nearest %.4f  argmax %.4f\n",
                m.modelAll, m.nearestAll, m.argmaxAll);
    std::printf("  top-1 hit accuracy (positive multi sets): model %.4f  nearest %.4f  argmax %.4f  (%d sets)\n",
                m.modelPos, m.nearestPos, m.argmaxPos, m.posMultiSets);
    std::printf("  row AUC:          %.4f\n", m.auc);
    std::printf("  row log loss:     %.4f\n", m.logLoss);

    const bool win = m.modelAll > m.nearestAll + 1e-12 &&
                     m.modelPos > m.nearestPos + 1e-12 && m.auc > 0.5;
    if (!win) {
        std::printf("\nranker did not beat the nearest baseline -> %s left untouched\n", outPath.c_str());
        return 2;
    }

    std::vector<int> allIdx(rows.size());
    std::iota(allIdx.begin(), allIdx.end(), 0);
    const Net finalNet = Calibrate(TrainModel(rows, allIdx, seed, epochs), rows, allIdx);
    if (!WriteWeights(outPath, finalNet)) return 1;
    std::printf("\nranker beats the nearest baseline -> wrote %s\n", outPath.c_str());
    return 0;
}
