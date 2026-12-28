#pragma once
// Silenzio - Config/ConfigManager.h : local config library in
// %LOCALAPPDATA%\Silenzio. Header-only so it can be unit-tested without the
// GUI. Config text/code handling is delegated to Config/ConfigCodec.h.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include "Silenzio/Config/ConfigCodec.h"

namespace Silenzio {

struct ConfigEntry {
    std::string id;
    std::string name;
    long long   updatedAt = 0;
    std::string code;
};

class ConfigManager {
public:
    ConfigManager() = default;

    // Loads the library. `dirOverride` is for tests; empty = %LOCALAPPDATA%\Silenzio.
    bool Init(const std::string& dirOverride = "") {
        initialized_ = true;
        lastError_.clear();
        entries_.clear();
        activeId_.clear();
        root_ = dirOverride.empty() ? DefaultRoot() : dirOverride;
        std::error_code ec;
        std::filesystem::create_directories(ConfigDir(), ec);
        std::filesystem::create_directories(StagingDir(), ec);

        std::vector<ConfigEntry> found;
        if (std::filesystem::exists(ConfigDir(), ec)) {
            for (const auto& de : std::filesystem::directory_iterator(ConfigDir(), ec)) {
                if (ec) break;
                if (!de.is_regular_file(ec)) continue;
                if (de.path().extension() != ".slz") continue;
                ConfigEntry e;
                std::string text;
                if (!ReadFile(de.path().string(), text)) continue;
                if (!ParseStored(text, e, nullptr)) continue;
                e.id = de.path().stem().string();
                found.push_back(std::move(e));
            }
        }
        std::sort(found.begin(), found.end(), [](const ConfigEntry& a, const ConfigEntry& b) {
            return a.name < b.name;
        });
        entries_ = std::move(found);

        std::string active;
        if (ReadFile(ActivePath(), active)) active = Trim(active);
        if (Find(active)) activeId_ = active;
        else if (!entries_.empty()) activeId_ = entries_.front().id;
        return true;
    }

    bool Initialized() const { return initialized_; }
    const std::string& Root() const { return root_; }
    const std::string& LastError() const { return lastError_; }
    const std::vector<ConfigEntry>& Entries() const { return entries_; }
    const std::string& ActiveId() const { return activeId_; }

    const ConfigEntry* Find(const std::string& id) const {
        for (const auto& e : entries_) if (e.id == id) return &e;
        return nullptr;
    }

    const ConfigEntry* FindByName(const std::string& name) const {
        for (const auto& e : entries_) if (e.name == name) return &e;
        return nullptr;
    }

    std::string ConfigDir() const { return Join(root_, "configs"); }
    std::string StagingDir() const { return Join(root_, "staging"); }
    std::string ActivePath() const { return Join(root_, "active.txt"); }

    // Saves the current settings into the active entry (creating "silenzio" if
    // the library is empty). Refreshes the stored share code.
    bool SaveActive(const OverlayConfig& cfg, std::string* err = nullptr) {
        if (activeId_.empty() || !Find(activeId_))
            return Create("silenzio", cfg, nullptr, err);
        const ConfigEntry* e = Find(activeId_);
        return SaveEntry(activeId_, e ? e->name : "silenzio", cfg, err);
    }

    bool SaveEntry(const std::string& id, const std::string& name,
                   const OverlayConfig& cfg, std::string* err = nullptr) {
        ConfigEntry* e = MutableFind(id);
        if (!e) { SetErr(err, "config not found"); return false; }
        const std::string clean = SanitizeName(name);
        e->name = clean;
        e->updatedAt = NowUnix();
        e->code = EncodeConfigCode(cfg);
        const std::string text = SerializeConfig(cfg);
        if (!WriteEntry(*e, text)) { SetErr(err, "cannot write config file"); return false; }
        return true;
    }

    bool Create(const std::string& name, const OverlayConfig& cfg,
                std::string* newId = nullptr, std::string* err = nullptr) {
        ConfigEntry e;
        e.name = SanitizeName(name);
        e.updatedAt = NowUnix();
        e.id = NextId();
        e.code = EncodeConfigCode(cfg);
        const std::string text = SerializeConfig(cfg);
        if (!WriteEntry(e, text)) { SetErr(err, "cannot write config file"); return false; }
        entries_.push_back(e);
        SortEntries();
        SetActive(e.id);
        if (newId) *newId = e.id;
        return true;
    }

    // Creates a new entry from raw canonical text (legacy migration / duplicate).
    bool CreateFromText(const std::string& name, const std::string& text,
                        std::string* newId = nullptr, std::string* err = nullptr) {
        ConfigEntry e;
        e.name = SanitizeName(name);
        e.updatedAt = NowUnix();
        e.id = NextId();
        // Derive a code from the text; failures simply leave the code empty.
        EncodeConfigCodeFromText(text, e.code);
        if (!WriteEntry(e, text)) { SetErr(err, "cannot write config file"); return false; }
        entries_.push_back(e);
        SortEntries();
        SetActive(e.id);
        if (newId) *newId = e.id;
        return true;
    }

    // Loads entry into `out` and marks it active. Does not change UI state.
    bool Apply(const std::string& id, OverlayConfig& out, std::string* err = nullptr) {
        const ConfigEntry* e = Find(id);
        if (!e) { SetErr(err, "config not found"); return false; }
        std::string text;
        if (!ReadEntryText(id, text)) { SetErr(err, "cannot read config file"); return false; }
        std::string perr;
        if (ParseConfigText(text, out, &perr)) {
            SetActive(id);
            return true;
        }
        // Text damaged: fall back to the stored share code when possible.
        if (!e->code.empty()) {
            std::string fallback;
            std::string derr;
            if (DecodeConfigCodeToText(e->code, fallback, derr) &&
                ParseConfigText(fallback, out, &perr)) {
                SetActive(id);
                return true;
            }
        }
        SetErr(err, perr.empty() ? "config parse error" : perr);
        return false;
    }

    bool ImportCode(const std::string& rawCode, const std::string& name,
                    OverlayConfig& out, std::string* newId = nullptr,
                    std::string* err = nullptr) {
        const std::string code = Trim(rawCode);
        if (code.empty()) { SetErr(err, "empty code"); return false; }
        const bool isFull = code.size() >= 5 && code.compare(0, 5, "SLZ1-") == 0;
        if (!isFull) {
            // 8-character short code: resolve it against the local library by
            // matching the deterministic short code of each stored config.
            std::string up = code;
            for (char& ch : up) {
                if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
            }
            if (static_cast<int>(up.size()) != kConfigShortCodeLen) {
                SetErr(err, "code must be 8 characters or a full SLZ1-... code");
                return false;
            }
            for (char ch : up) {
                if (!((ch >= 'A' && ch <= 'Z') || (ch >= '2' && ch <= '7'))) {
                    SetErr(err, "invalid characters in 8-character code");
                    return false;
                }
            }
            for (const ConfigEntry& e : entries_) {
                if (ConfigShortCode(e.code) != up) continue;
                std::string text, derr;
                if (!e.code.empty() && DecodeConfigCodeToText(e.code, text, derr) &&
                    ParseConfigText(text, out, &derr))
                    return Create(name.empty() ? "imported" : name, out, newId, err);
                std::string raw;
                if (ReadEntryText(e.id, raw) && ParseConfigText(raw, out, &derr))
                    return Create(name.empty() ? "imported" : name, out, newId, err);
                SetErr(err, "config for this short code is damaged");
                return false;
            }
            SetErr(err, "8-character code not found in this library");
            return false;
        }
        std::string derr;
        const CodecStatus st = DecodeConfigCode(code, out, derr);
        if (st != CodecStatus::Ok) {
            const char* tag = CodecStatusName(st);
            std::string msg = tag ? tag : "invalid code";
            if (!derr.empty()) msg += ": " + derr;
            SetErr(err, msg);
            return false;
        }
        return Create(name.empty() ? "imported" : name, out, newId, err);
    }

    bool Duplicate(const std::string& id, const std::string& newName,
                   std::string* newId = nullptr, std::string* err = nullptr) {
        const ConfigEntry* src = Find(id);
        if (!src) { SetErr(err, "config not found"); return false; }
        std::string text;
        if (!ReadEntryText(id, text)) { SetErr(err, "cannot read config file"); return false; }
        ConfigEntry e;
        e.name = SanitizeName(newName);
        e.updatedAt = NowUnix();
        e.id = NextId();
        e.code = src->code;
        if (!WriteEntry(e, text)) { SetErr(err, "cannot write config file"); return false; }
        entries_.push_back(e);
        SortEntries();
        SetActive(e.id);
        if (newId) *newId = e.id;
        return true;
    }

    bool Rename(const std::string& id, const std::string& newName, std::string* err = nullptr) {
        ConfigEntry* e = MutableFind(id);
        if (!e) { SetErr(err, "config not found"); return false; }
        std::string text;
        if (!ReadEntryText(id, text)) { SetErr(err, "cannot read config file"); return false; }
        e->name = SanitizeName(newName);
        e->updatedAt = NowUnix();
        if (!WriteEntry(*e, text)) { SetErr(err, "cannot write config file"); return false; }
        SortEntries();
        return true;
    }

    bool Delete(const std::string& id, std::string* err = nullptr) {
        const ConfigEntry* e = Find(id);
        if (!e) { SetErr(err, "config not found"); return false; }
        std::error_code ec;
        std::filesystem::remove(EntryPath(id), ec);
        if (ec) { SetErr(err, "cannot delete config file"); return false; }
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                      [&](const ConfigEntry& c) { return c.id == id; }),
                       entries_.end());
        if (activeId_ == id) {
            activeId_ = entries_.empty() ? std::string() : entries_.front().id;
            WriteActive();
        }
        return true;
    }

    bool SetActive(const std::string& id) {
        if (!Find(id)) return false;
        activeId_ = id;
        WriteActive();
        return true;
    }

    bool ReadEntryText(const std::string& id, std::string& outText) const {
        std::string raw;
        if (!ReadFile(EntryPath(id), raw)) return false;
        ConfigEntry dummy;
        return ParseStored(raw, dummy, &outText);
    }

    std::string CodeFor(const std::string& id) const {
        const ConfigEntry* e = Find(id);
        return e ? e->code : std::string();
    }

    // 8-character deterministic code shown/copied in the Configs tab.
    std::string ShortCodeFor(const std::string& id) const {
        return ConfigShortCode(CodeFor(id));
    }

    // Removes legacy .cfg file after a successful migration (keeps a .migrated copy).
    static bool ArchiveLegacyFile(const std::string& path) {
        std::error_code ec;
        const std::string dst = path + ".migrated";
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(path, dst, ec);
        return !ec;
    }

    static std::string DefaultRoot() {
        const char* local = std::getenv("LOCALAPPDATA");
        if (local && local[0]) return Join(std::string(local), "Silenzio");
        return "Silenzio";
    }

    static std::string SanitizeName(const std::string& raw) {
        std::string s;
        for (char ch : raw) {
            const unsigned char u = static_cast<unsigned char>(ch);
            if (u < 0x20 || ch == '\r' || ch == '\n') { s.push_back(' '); continue; }
            s.push_back(ch);
        }
        std::size_t b = 0, e = s.size();
        while (b < e && (s[b] == ' ' || s[b] == '\t')) ++b;
        while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t')) --e;
        s = s.substr(b, e - b);
        if (s.size() > 47) {
            s.resize(47);
            while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80)
                s.pop_back();
        }
        if (s.empty()) s = "silenzio";
        return s;
    }

private:
    static std::string Join(const std::string& a, const std::string& b) {
        if (a.empty()) return b;
        const char last = a.back();
        if (last == '\\' || last == '/') return a + b;
        return a + "/" + b;
    }

    static std::string Trim(const std::string& s) {
        std::size_t b = 0, e = s.size();
        while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
        while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
        return s.substr(b, e - b);
    }

    static long long NowUnix() {
        return static_cast<long long>(std::time(nullptr));
    }

    static void SetErr(std::string* err, const std::string& msg) {
        if (err) *err = msg;
    }

    std::string EntryPath(const std::string& id) const {
        return Join(ConfigDir(), id + ".slz");
    }

    ConfigEntry* MutableFind(const std::string& id) {
        for (auto& e : entries_) if (e.id == id) return &e;
        return nullptr;
    }

    void SortEntries() {
        std::sort(entries_.begin(), entries_.end(), [](const ConfigEntry& a, const ConfigEntry& b) {
            if (a.name != b.name) return a.name < b.name;
            return a.id < b.id;
        });
    }

    std::string NextId() {
        for (int tries = 0; tries < 1000; ++tries) {
            char buf[48];
            std::snprintf(buf, sizeof(buf), "cfg_%lld_%d", NowUnix(), ++idCounter_);
            std::error_code ec;
            if (!std::filesystem::exists(EntryPath(buf), ec) &&
                !Find(buf)) return buf;
        }
        return "cfg_fallback";
    }

    static bool ReadFile(const std::string& path, std::string& out) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        std::ostringstream ss;
        ss << f.rdbuf();
        out = ss.str();
        return true;
    }

    static bool WriteFileAtomic(const std::string& path, const std::string& data) {
        const std::string tmp = path + ".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) return false;
            f.write(data.data(), static_cast<std::streamsize>(data.size()));
            f.flush();
            if (!f.good()) return false;
        }
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            ec.clear();
            std::filesystem::remove(path, ec);
            ec.clear();
            std::filesystem::rename(tmp, path, ec);
            if (ec) { std::filesystem::remove(tmp, ec); return false; }
        }
        return true;
    }

    bool WriteEntry(const ConfigEntry& e, const std::string& text) const {
        std::string out;
        out.reserve(text.size() + 256);
        out += "name="; out += e.name; out += "\n";
        out += "updated="; out += std::to_string(e.updatedAt); out += "\n";
        out += "code="; out += e.code; out += "\n";
        out += "---CONFIG---\n";
        out += text;
        return WriteFileAtomic(EntryPath(e.id), out);
    }

    static bool ParseStored(const std::string& raw, ConfigEntry& meta, std::string* outText) {
        const std::string marker = "---CONFIG---";
        std::size_t pos = raw.find(marker);
        if (pos == std::string::npos) return false;
        const std::string head = raw.substr(0, pos);
        std::size_t textStart = pos + marker.size();
        if (textStart < raw.size() && raw[textStart] == '\r') ++textStart;
        if (textStart < raw.size() && raw[textStart] == '\n') ++textStart;
        std::istringstream hs(head);
        std::string line;
        while (std::getline(hs, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("name=", 0) == 0) meta.name = line.substr(5);
            else if (line.rfind("updated=", 0) == 0) meta.updatedAt = std::atoll(line.substr(8).c_str());
            else if (line.rfind("code=", 0) == 0) meta.code = line.substr(5);
        }
        if (meta.name.empty()) meta.name = "silenzio";
        if (outText) *outText = raw.substr(textStart);
        return true;
    }

    void WriteActive() const {
        std::string s = activeId_;
        s += "\n";
        WriteFileAtomic(ActivePath(), s);
    }

    std::string root_;
    std::vector<ConfigEntry> entries_;
    std::string activeId_;
    std::string lastError_;
    bool initialized_ = false;
    int idCounter_ = 0;
};

} // namespace Silenzio
