// Silenzio - Skins/SkinCatalog.cpp : small dependency-free JSON reader for the
// generated local skin catalog plus validation/lookup helpers.

#include "Silenzio/Skins/SkinCatalog.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#endif

namespace Silenzio {
namespace Skins {

namespace {

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

class JsonParser {
public:
    JsonParser(const std::string& text, std::string* error)
        : s_(text), error_(error) {}

    bool ParseCatalog(std::vector<WeaponInfo>& out) {
        SkipBom();
        SkipWs();
        if (!Expect('{')) return Fail("root is not an object");
        int schema = 0;
        bool sawWeapons = false;
        std::vector<WeaponInfo> weapons;
        while (true) {
            SkipWs();
            if (Consume('}')) break;
            std::string key;
            if (!ParseString(key)) return false;
            if (!Expect(':')) return false;
            if (key == "schema") {
                if (!ParseInt(schema)) return false;
            } else if (key == "source") {
                std::string ignored;
                if (!ParseString(ignored)) return false;
            } else if (key == "weapons") {
                sawWeapons = true;
                if (!ParseWeapons(weapons)) return false;
            } else {
                if (!SkipValue()) return false;
            }
            SkipWs();
            if (Consume(',')) continue;
            if (Consume('}')) break;
            return Fail("expected ',' or '}' in root object");
        }
        SkipWs();
        if (p_ != s_.size()) return Fail("trailing data after JSON root");
        if (schema != 1) return Fail("unsupported catalog schema");
        if (!sawWeapons) return Fail("catalog has no weapons array");
        if (!Validate(weapons)) return false;
        out = std::move(weapons);
        return true;
    }

private:
    const std::string& s_;
    std::size_t p_ = 0;
    std::string* error_ = nullptr;

    bool Fail(const char* msg) {
        if (error_) *error_ = std::string(msg) + " at byte " + std::to_string(p_);
        return false;
    }

    void SkipBom() {
        if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF &&
            static_cast<unsigned char>(s_[1]) == 0xBB &&
            static_cast<unsigned char>(s_[2]) == 0xBF) {
            p_ = 3;
        }
    }

    void SkipWs() {
        while (p_ < s_.size()) {
            const unsigned char c = static_cast<unsigned char>(s_[p_]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { ++p_; continue; }
            // Tolerate // comments if someone hand-edits the generated file.
            if (c == '/' && p_ + 1 < s_.size() && s_[p_ + 1] == '/') {
                p_ += 2;
                while (p_ < s_.size() && s_[p_] != '\n') ++p_;
                continue;
            }
            break;
        }
    }

    bool Consume(char c) {
        if (p_ < s_.size() && s_[p_] == c) { ++p_; return true; }
        return false;
    }

    bool Expect(char c) {
        SkipWs();
        if (!Consume(c)) return Fail("unexpected token");
        return true;
    }

    bool ParseString(std::string& out) {
        SkipWs();
        if (p_ >= s_.size() || s_[p_] != '"') return Fail("expected string");
        ++p_;
        out.clear();
        while (p_ < s_.size()) {
            const char c = s_[p_++];
            if (c == '"') return true;
            if (c != '\\') { out.push_back(c); continue; }
            if (p_ >= s_.size()) return Fail("unterminated escape");
            const char e = s_[p_++];
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                if (p_ + 4 > s_.size()) return Fail("bad unicode escape");
                uint32_t cp = 0;
                for (int i = 0; i < 4; ++i) {
                    const int v = HexVal(s_[p_ + static_cast<std::size_t>(i)]);
                    if (v < 0) return Fail("bad unicode escape");
                    cp = (cp << 4) | static_cast<uint32_t>(v);
                }
                p_ += 4;
                AppendUtf8(out, cp);
                break;
            }
            default: return Fail("bad escape");
            }
        }
        return Fail("unterminated string");
    }

    bool ParseInt(int& out) {
        SkipWs();
        const char* start = s_.c_str() + p_;
        char* end = nullptr;
        errno = 0;
        const long v = std::strtol(start, &end, 10);
        if (end == start || errno != 0) return Fail("expected integer");
        p_ += static_cast<std::size_t>(end - start);
        out = static_cast<int>(v);
        return true;
    }

    bool ParseFloat(float& out) {
        SkipWs();
        const char* start = s_.c_str() + p_;
        char* end = nullptr;
        errno = 0;
        const double v = std::strtod(start, &end);
        if (end == start || errno != 0 || !std::isfinite(v)) return Fail("expected number");
        p_ += static_cast<std::size_t>(end - start);
        out = static_cast<float>(v);
        return true;
    }

    bool ParseBool(bool& out) {
        SkipWs();
        if (s_.compare(p_, 4, "true") == 0) { p_ += 4; out = true; return true; }
        if (s_.compare(p_, 5, "false") == 0) { p_ += 5; out = false; return true; }
        return Fail("expected boolean");
    }

    bool SkipValue() {
        SkipWs();
        if (p_ >= s_.size()) return Fail("expected value");
        const char c = s_[p_];
        if (c == '"') { std::string tmp; return ParseString(tmp); }
        if (c == '{') {
            ++p_;
            SkipWs();
            if (Consume('}')) return true;
            while (true) {
                std::string k;
                if (!ParseString(k)) return false;
                if (!Expect(':')) return false;
                if (!SkipValue()) return false;
                SkipWs();
                if (Consume(',')) continue;
                if (Consume('}')) return true;
                return Fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++p_;
            SkipWs();
            if (Consume(']')) return true;
            while (true) {
                if (!SkipValue()) return false;
                SkipWs();
                if (Consume(',')) continue;
                if (Consume(']')) return true;
                return Fail("expected ',' or ']'");
            }
        }
        if (s_.compare(p_, 4, "null") == 0) { p_ += 4; return true; }
        if (s_.compare(p_, 4, "true") == 0 || s_.compare(p_, 5, "false") == 0) {
            bool b = false;
            return ParseBool(b);
        }
        // number
        const char* start = s_.c_str() + p_;
        char* end = nullptr;
        (void)std::strtod(start, &end);
        if (end == start) return Fail("expected value");
        p_ += static_cast<std::size_t>(end - start);
        return true;
    }

    bool ParseWeapons(std::vector<WeaponInfo>& out) {
        if (!Expect('[')) return false;
        SkipWs();
        if (Consume(']')) return true;
        while (true) {
            WeaponInfo w;
            if (!ParseWeapon(w)) return false;
            out.push_back(std::move(w));
            SkipWs();
            if (Consume(',')) continue;
            if (Consume(']')) return true;
            return Fail("expected ',' or ']' in weapons");
        }
    }

    bool ParseWeapon(WeaponInfo& w) {
        if (!Expect('{')) return false;
        while (true) {
            SkipWs();
            if (Consume('}')) break;
            std::string key;
            if (!ParseString(key)) return false;
            if (!Expect(':')) return false;
            if (key == "id") { if (!ParseInt(w.id)) return false; }
            else if (key == "defindex") { if (!ParseInt(w.defindex)) return false; }
            else if (key == "key") { if (!ParseString(w.key)) return false; }
            else if (key == "nameEn") { if (!ParseString(w.nameEn)) return false; }
            else if (key == "nameRu") { if (!ParseString(w.nameRu)) return false; }
            else if (key == "icon") { if (!ParseString(w.icon)) return false; }
            else if (key == "group") { if (!ParseInt(w.group)) return false; }
            else if (key == "team") { if (!ParseInt(w.team)) return false; }
            else if (key == "model") { if (!ParseString(w.model)) return false; }
            else if (key == "skins") {
                if (!Expect('[')) return false;
                SkipWs();
                if (!Consume(']')) {
                    while (true) {
                        SkinInfo sk;
                        if (!ParseSkin(sk)) return false;
                        w.skins.push_back(std::move(sk));
                        SkipWs();
                        if (Consume(',')) continue;
                        if (Consume(']')) break;
                        return Fail("expected ',' or ']' in skins");
                    }
                }
            } else {
                if (!SkipValue()) return false;
            }
            SkipWs();
            if (Consume(',')) continue;
            if (Consume('}')) break;
            return Fail("expected ',' or '}' in weapon");
        }
        return true;
    }

    bool ParseSkin(SkinInfo& sk) {
        if (!Expect('{')) return false;
        std::string colorHex, accentHex;
        while (true) {
            SkipWs();
            if (Consume('}')) break;
            std::string key;
            if (!ParseString(key)) return false;
            if (!Expect(':')) return false;
            if (key == "id") { if (!ParseString(sk.id)) return false; }
            else if (key == "paintKit") { if (!ParseInt(sk.paintKit)) return false; }
            else if (key == "nameEn") { if (!ParseString(sk.nameEn)) return false; }
            else if (key == "nameRu") { if (!ParseString(sk.nameRu)) return false; }
            else if (key == "rarity") { if (!ParseString(sk.rarity)) return false; }
            else if (key == "rarityRu") { if (!ParseString(sk.rarityRu)) return false; }
            else if (key == "rarityColor") { if (!ParseString(sk.rarityColor)) return false; }
            else if (key == "collectionEn") { if (!ParseString(sk.collectionEn)) return false; }
            else if (key == "collectionRu") { if (!ParseString(sk.collectionRu)) return false; }
            else if (key == "team") { if (!ParseInt(sk.team)) return false; }
            else if (key == "color") { if (!ParseString(colorHex)) return false; }
            else if (key == "accent") { if (!ParseString(accentHex)) return false; }
            else if (key == "metallic") { if (!ParseFloat(sk.metallic)) return false; }
            else if (key == "roughness") { if (!ParseFloat(sk.roughness)) return false; }
            else if (key == "pattern") { if (!ParseInt(sk.pattern)) return false; }
            else { if (!SkipValue()) return false; }
            SkipWs();
            if (Consume(',')) continue;
            if (Consume('}')) break;
            return Fail("expected ',' or '}' in skin");
        }
        if (!ParseHexColor(colorHex, sk.color)) return Fail("bad skin color");
        if (!ParseHexColor(accentHex, sk.accent)) return Fail("bad skin accent color");
        return true;
    }

    bool Validate(const std::vector<WeaponInfo>& weapons) {
        if (weapons.empty() || weapons.size() > static_cast<std::size_t>(kWeaponCount))
            return Fail("invalid weapon count");
        bool seenW[kWeaponCount]{};
        std::unordered_set<int> seenDef;
        std::unordered_set<std::string> seenKeys;
        std::unordered_set<std::string> seenIds;
        for (const WeaponInfo& w : weapons) {
            if (w.id < 0 || w.id >= kWeaponCount || seenW[w.id])
                return Fail("invalid or duplicate weapon id");
            seenW[w.id] = true;
            if (w.key.empty() || w.nameEn.empty() || w.nameRu.empty() || w.icon.empty())
                return Fail("weapon has empty required field");
            if (!seenKeys.insert(w.key).second)
                return Fail("duplicate weapon key");
            if (w.team < 0 || w.team > 2) return Fail("invalid weapon team");
            if (w.group < 0 || w.group > 8) return Fail("invalid weapon group");
            if (!seenDef.insert(w.defindex).second) return Fail("duplicate weapon defindex");
            if (w.skins.empty()) return Fail("weapon has no skins");
            std::unordered_set<int> seenPk;
            for (const SkinInfo& sk : w.skins) {
                if (sk.paintKit <= 0) return Fail("invalid paint kit id");
                if (sk.nameEn.empty() || sk.nameRu.empty()) return Fail("skin has empty name");
                if (sk.team < 0 || sk.team > 2) return Fail("invalid skin team");
                if (w.team != kTeamBoth && sk.team != w.team)
                    return Fail("skin team does not match weapon team");
                if (w.team == kTeamBoth && sk.team != kTeamBoth)
                    return Fail("team-restricted skin on shared weapon");
                if (!seenPk.insert(sk.paintKit).second)
                    return Fail("duplicate paint kit id");
                if (!seenIds.insert(sk.id).second) return Fail("duplicate skin id");
                const std::string prefix = w.key + ":" + std::to_string(sk.paintKit);
                if (sk.id != prefix) return Fail("skin id does not match weapon/paint kit");
                if (sk.metallic < 0.f || sk.metallic > 2.f ||
                    sk.roughness < 0.f || sk.roughness > 2.f)
                    return Fail("skin material out of range");
                if (sk.pattern < 0 || sk.pattern > 8) return Fail("skin pattern out of range");
            }
        }
        return true;
    }
};

} // namespace

bool IsSupportedKnifeType(int defIndex) {
    if (defIndex == 0) return true; // automatic
    static const int kTypes[] = {
        500, 503, 505, 506, 507, 508, 509, 512, 514, 515, 516, 517, 518,
        519, 520, 521, 522, 523, 525, 526
    };
    for (const int t : kTypes)
        if (t == defIndex) return true;
    return false;
}

bool IsSupportedGloveType(int defIndex) {
    if (defIndex == 0) return true;
    return defIndex >= 5030 && defIndex <= 5035;
}

int GloveTypeForSynthetic(int syntheticId) {
    switch (syntheticId) {
    case 950: case 951: case 952: case 953: return 5030; // Sport
    case 954: case 955: case 956: return 5034;           // Specialist
    case 957: case 958: case 959: return 5031;           // Driver
    case 960: case 961: case 962: return 5033;           // Moto
    case 963: case 964: return 5032;                     // Hand Wraps
    case 965: return 5035;                               // Hydra
    default: return 0;
    }
}

bool ParseHexColor(const std::string& hex, float out[3]) {
    if (hex.size() != 7 || hex[0] != '#') return false;
    int v[6];
    for (int i = 0; i < 6; ++i) {
        v[i] = HexVal(hex[static_cast<std::size_t>(i + 1)]);
        if (v[i] < 0) return false;
    }
    out[0] = static_cast<float>((v[0] << 4) | v[1]) / 255.0f;
    out[1] = static_cast<float>((v[2] << 4) | v[3]) / 255.0f;
    out[2] = static_cast<float>((v[4] << 4) | v[5]) / 255.0f;
    return true;
}

bool Catalog::LoadFromFile(const char* path) {
    loaded_ = false;
    error_.clear();
    weapons_.clear();
    if (!path || !*path) { error_ = "empty catalog path"; return false; }
    std::ifstream f(path, std::ios::binary);
    if (!f) { error_ = std::string("cannot open ") + path; return false; }
    std::ostringstream ss;
    ss << f.rdbuf();
    return LoadFromJson(ss.str(), &error_);
}

bool Catalog::LoadFromJson(const std::string& json, std::string* error) {
    loaded_ = false;
    weapons_.clear();
    std::string err;
    JsonParser parser(json, &err);
    std::vector<WeaponInfo> parsed;
    if (!parser.ParseCatalog(parsed)) {
        error_ = err.empty() ? "catalog parse failed" : err;
        if (error) *error = error_;
        return false;
    }
    weapons_ = std::move(parsed);
    loaded_ = true;
    error_.clear();
    if (error) error->clear();
    return true;
}

const WeaponInfo* Catalog::WeaponById(int id) const {
    if (id < 0) return nullptr;
    for (const WeaponInfo& w : weapons_)
        if (w.id == id) return &w;
    // Fast path once loaded: ids are validated unique but not necessarily sorted.
    return nullptr;
}

const WeaponInfo* Catalog::WeaponByDefIndex(int defindex) const {
    for (const WeaponInfo& w : weapons_)
        if (w.defindex == defindex) return &w;
    return nullptr;
}

const WeaponInfo* Catalog::WeaponByKey(const char* key) const {
    if (!key || !*key) return nullptr;
    for (const WeaponInfo& w : weapons_)
        if (w.key == key) return &w;
    return nullptr;
}

const SkinInfo* Catalog::FindSkin(const WeaponInfo& weapon, int paintKit) const {
    if (paintKit <= 0) return nullptr;
    for (const SkinInfo& s : weapon.skins)
        if (s.paintKit == paintKit) return &s;
    return nullptr;
}

const SkinInfo* Catalog::FindSkinById(const char* id) const {
    if (!id || !*id) return nullptr;
    return FindSkinById(std::string(id));
}

const SkinInfo* Catalog::FindSkinById(const std::string& id) const {
    for (const WeaponInfo& w : weapons_)
        for (const SkinInfo& s : w.skins)
            if (s.id == id) return &s;
    return nullptr;
}

int Catalog::SanitizePaintKit(int weaponId, int paintKit) const {
    if (paintKit <= 0) return 0;
    const WeaponInfo* w = WeaponById(weaponId);
    if (!w) return 0;
    return FindSkin(*w, paintKit) ? paintKit : 0;
}

bool Catalog::IsValidSelection(int weaponId, int paintKit) const {
    return SanitizePaintKit(weaponId, paintKit) != 0;
}

const SkinInfo* Catalog::ResolveForTeam(int weaponId, int paintKit, int team) const {
    if (team != kTeamCT && team != kTeamT) return nullptr;
    if (paintKit <= 0) return nullptr;
    const WeaponInfo* w = WeaponById(weaponId);
    if (!w) return nullptr;
    const SkinInfo* s = FindSkin(*w, paintKit);
    if (!s) return nullptr;
    if (!TeamCompatible(w->team, team) || !TeamCompatible(s->team, team)) return nullptr;
    return s;
}

int Catalog::ResolvePaintKitForTeam(int weaponId, int paintKit, int team) const {
    const SkinInfo* s = ResolveForTeam(weaponId, paintKit, team);
    return s ? s->paintKit : 0;
}

namespace {

bool FileReadable(const std::string& path) {
    if (path.empty()) return false;
    std::ifstream f(path, std::ios::binary);
    return static_cast<bool>(f);
}

std::string ExeDir() {
#ifdef _WIN32
    char mod[MAX_PATH]{};
    if (!GetModuleFileNameA(nullptr, mod, MAX_PATH)) return {};
    char* slash = std::strrchr(mod, '\\');
    if (!slash) slash = std::strrchr(mod, '/');
    if (slash) *slash = 0;
    return std::string(mod);
#else
    return {};
#endif
}

std::string FindCatalogPath() {
    std::vector<std::string> candidates;
    if (const char* env = std::getenv("SILENZIO_CATALOG_PATH"))
        candidates.push_back(env);
#ifdef SILENZIO_SOURCE_DIR
    candidates.push_back(std::string(SILENZIO_SOURCE_DIR) + "/CS2/Resources/Skins/catalog.json");
    candidates.push_back(std::string(SILENZIO_SOURCE_DIR) + "\\CS2\\Resources\\Skins\\catalog.json");
#endif
    const std::string exe = ExeDir();
    if (!exe.empty()) {
        candidates.push_back(exe + "\\Resources\\Skins\\catalog.json");
        candidates.push_back(exe + "\\..\\Resources\\Skins\\catalog.json");
        candidates.push_back(exe + "\\CS2\\Resources\\Skins\\catalog.json");
        candidates.push_back(exe + "\\..\\CS2\\Resources\\Skins\\catalog.json");
    }
    candidates.push_back("Resources/Skins/catalog.json");
    candidates.push_back("Resources\\Skins\\catalog.json");
    candidates.push_back("CS2/Resources/Skins/catalog.json");
    candidates.push_back("CS2\\Resources\\Skins\\catalog.json");
    candidates.push_back("../CS2/Resources/Skins/catalog.json");
    candidates.push_back("..\\CS2\\Resources\\Skins\\catalog.json");
    for (const std::string& p : candidates)
        if (FileReadable(p)) return p;
    return {};
}

std::unique_ptr<Catalog> g_shared;

} // namespace

const Catalog& Shared() {
    if (!g_shared) {
        g_shared = std::make_unique<Catalog>();
        const std::string path = FindCatalogPath();
        if (!path.empty()) g_shared->LoadFromFile(path.c_str());
        else g_shared->SetLoadError("catalog.json not found");
    }
    return *g_shared;
}

void ResetSharedForTests() {
    g_shared.reset();
}

} // namespace Skins
} // namespace Silenzio
