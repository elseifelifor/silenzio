#pragma once
// Silenzio - Nn/SelfRecorder.h : opt-in compact own-combat feature recorder
// (section 10.4). Records only compact numeric features/actions/visibility/
// shots/hits/damage to `.slzt` shards in %LOCALAPPDATA%\Silenzio\Training\self,
// never video and never over the network. In memory-only mode nothing is written.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace Silenzio {
namespace Nn {

struct SelfCombatRow {
    float aimDx = 0.f, aimDy = 0.f;
    float recoilX = 0.f, recoilY = 0.f;
    float targetAngle = 0.f;
    int   targetVisible = 0;
    int   shots = 0;
    int   hit = 0;       // auto-labelled hit/damage event
    int   kill = 0;
    float damage = 0.f;
    int   weaponDef = 0;
    float dt = 0.016f;
    float sens = 0.f;
    float fovAdjust = 1.f;
};

class SelfRecorder {
public:
    static SelfRecorder& Get() {
        static SelfRecorder inst;
        return inst;
    }

    static std::string DefaultDir() {
        const char* local = std::getenv("LOCALAPPDATA");
        if (local && local[0])
            return std::string(local) + "\\Silenzio\\Training\\self";
        return "Training\\self";
    }

    // Call every frame (cheap when disabled). Opens a shard lazily only when
    // recording is enabled and memory-only is off.
    void Configure(bool enabled, bool memoryOnly, const std::string& dir = std::string()) {
        if (enabled && !enabled_) {
            memoryOnly_ = memoryOnly;
            dir_ = dir.empty() ? DefaultDir() : dir;
            rows_.clear();
            if (!memoryOnly_) OpenShard();
        } else if (!enabled && enabled_) {
            Flush();
            CloseShard();
        }
        enabled_ = enabled;
        if (enabled) memoryOnly_ = memoryOnly;
    }

    bool Enabled() const { return enabled_; }
    bool MemoryOnly() const { return memoryOnly_; }

    void Push(const SelfCombatRow& r) {
        if (!enabled_) return;
        // Sanitize every numeric field; never record NaN/Inf.
        SelfCombatRow c = r;
        auto san = [](float& v) { if (!std::isfinite(v)) v = 0.f; };
        san(c.aimDx); san(c.aimDy); san(c.recoilX); san(c.recoilY);
        san(c.targetAngle); san(c.damage); san(c.dt); san(c.sens); san(c.fovAdjust);
        rowCount_++;
        if (memoryOnly_) {
            // Keep only a bounded in-RAM ring (training consumes it in-process).
            rows_.push_back(c);
            if (rows_.size() > 4096) rows_.erase(rows_.begin());
            return;
        }
        if (!file_.is_open()) OpenShard();
        if (!file_.is_open()) return;
        char line[512];
        std::snprintf(line, sizeof(line),
            "{\"a\":[%.5g,%.5g],\"r\":[%.5g,%.5g],\"ang\":%.5g,\"vis\":%d,"
            "\"shots\":%d,\"hit\":%d,\"kill\":%d,\"dmg\":%.5g,\"w\":%d,"
            "\"dt\":%.5g,\"sens\":%.5g,\"fov\":%.5g}\n",
            c.aimDx, c.aimDy, c.recoilX, c.recoilY, c.targetAngle, c.targetVisible,
            c.shots, c.hit, c.kill, c.damage, c.weaponDef, c.dt, c.sens, c.fovAdjust);
        file_ << line;
        if (++shardRows_ >= 4096) Rotate();
    }

    void Flush() {
        if (file_.is_open()) file_.flush();
    }

    // One-click delete of recorded own-experience shards.
    void DeleteAll() {
        CloseShard();
        rows_.clear();
        std::error_code ec;
        std::filesystem::remove_all(dir_, ec);
        shard_ = 0;
        rowCount_ = 0;
    }

    uint64_t RowCount() const { return rowCount_; }
    size_t RamRows() const { return rows_.size(); }
    const std::string& Dir() const { return dir_; }

private:
    void OpenShard() {
        if (dir_.empty()) dir_ = DefaultDir();
        std::error_code ec;
        std::filesystem::create_directories(dir_, ec);
        shard_++;
        char name[64];
        std::snprintf(name, sizeof(name), "self_%06llu.slzt",
                      static_cast<unsigned long long>(shard_));
        path_ = dir_ + "\\" + name;
        file_.open(path_, std::ios::out | std::ios::trunc);
        shardRows_ = 0;
    }
    void Rotate() {
        if (file_.is_open()) {
            file_.flush();
            file_.close();
        }
        OpenShard();
    }
    void CloseShard() {
        if (file_.is_open()) {
            file_.flush();
            file_.close();
        }
    }

    bool enabled_ = false;
    bool memoryOnly_ = true;
    std::string dir_;
    std::string path_;
    std::ofstream file_;
    std::vector<SelfCombatRow> rows_;
    uint64_t rowCount_ = 0;
    uint64_t shard_ = 0;
    int shardRows_ = 0;
};

} // namespace Nn
} // namespace Silenzio
