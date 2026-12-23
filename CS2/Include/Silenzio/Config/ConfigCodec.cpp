// Silenzio - Config/ConfigCodec.cpp : canonical serialization, migrations and
// the SLZ1 share-code format.

#include "Silenzio/Config/ConfigCodec.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "Silenzio/Gui/Gui.h"

namespace Silenzio {

namespace {

std::string FmtFloat(float v) {
    if (!std::isfinite(v)) v = 0.f;
    if (std::fabs(v) < 1e-9f) v = 0.f;
    char b[48];
    std::snprintf(b, sizeof(b), "%.6g", static_cast<double>(v));
    if (std::strcmp(b, "-0") == 0) std::snprintf(b, sizeof(b), "0");
    return b;
}

void AppendBool(std::string& out, const char* k, bool v) {
    out += k;
    out += v ? " 1\n" : " 0\n";
}
void AppendInt(std::string& out, const char* k, int v) {
    out += k; out += ' '; out += std::to_string(v); out += '\n';
}
void AppendFloat(std::string& out, const char* k, float v) {
    out += k; out += ' '; out += FmtFloat(v); out += '\n';
}
void AppendCol(std::string& out, const char* k, const float v[4]) {
    out += k;
    for (int i = 0; i < 4; ++i) { out += ' '; out += FmtFloat(v[i]); }
    out += '\n';
}
void AppendOff(std::string& out, const char* k, const EspElementOffset& o) {
    out += k; out += ' '; out += FmtFloat(o.nx); out += ' '; out += FmtFloat(o.ny);
    out += ' '; out += FmtFloat(o.px); out += ' '; out += FmtFloat(o.py); out += '\n';
}
void AppendBind(std::string& out, const char* k, const KeyBind& b) {
    char key[96];
    std::snprintf(key, sizeof(key), "%sVk", k);
    AppendInt(out, key, b.vk);
    std::snprintf(key, sizeof(key), "%sMode", k);
    AppendInt(out, key, static_cast<int>(b.mode));
}

void AppendOff2(std::string& out, const char* k, const HudElementPos& p) {
    out += k; out += ' '; out += FmtFloat(p.nx); out += ' '; out += FmtFloat(p.ny); out += '\n';
}

// ---- canonical text -----------------------------------------------------------------

} // namespace

std::string SerializeConfig(const OverlayConfig& c) {
    std::string o;
    o.reserve(8192);
    AppendInt(o, "cfgVersion", kConfigSchemaVersion);
    AppendBool(o, "trustedMode", c.trustedMode);
    AppendBool(o, "darkTheme", c.darkTheme);
    AppendFloat(o, "guiScale", c.guiScale);
    AppendInt(o, "lang", c.lang);
    AppendInt(o, "colorPreset", c.colorPreset);
    AppendCol(o, "accentColor", c.accentColor);

    AppendBool(o, "espEnabled", c.espEnabled);
    AppendBool(o, "espOnlyVisible", c.espOnlyVisible);
    AppendBool(o, "espBox", c.espBox);
    AppendBool(o, "espSkeleton", c.espSkeleton);
    AppendBool(o, "espHead", c.espHead);
    AppendBool(o, "espHealth", c.espHealth);
    AppendBool(o, "espName", c.espName);
    AppendBool(o, "espWeapon", c.espWeapon);
    AppendBool(o, "espDistance", c.espDistance);
    AppendBool(o, "espSnapline", c.espSnapline);
    AppendCol(o, "espBoxColor", c.espBoxColor);
    AppendCol(o, "espSkelColor", c.espSkelColor);
    AppendCol(o, "espNameColor", c.espNameColor);
    AppendCol(o, "espWeaponColor", c.espWeaponColor);
    for (int e = 0; e < EspElemCount; ++e) {
        char k[64];
        std::snprintf(k, sizeof(k), "espLayout_%s", kEspElementNames[e]);
        AppendOff(o, k, c.espLayout[e]);
    }
    AppendOff(o, "espWeaponLayout_box", c.espWeaponLayout.box);
    AppendOff(o, "espWeaponLayout_name", c.espWeaponLayout.name);
    AppendOff(o, "espWeaponLayout_distance", c.espWeaponLayout.distance);

    AppendBool(o, "espWeaponWorld", c.espWeaponWorld);
    AppendBool(o, "espWeaponBox", c.espWeaponBox);
    AppendBool(o, "espWeaponDist", c.espWeaponDist);
    AppendBool(o, "espWeaponName", c.espWeaponName);
    AppendCol(o, "espWeaponWorldColor", c.espWeaponWorldColor);

    AppendBool(o, "chamsEnabled", c.chamsEnabled);
    AppendCol(o, "chamsVisColor", c.chamsVisColor);
    AppendCol(o, "chamsOccColor", c.chamsOccColor);
    AppendInt(o, "chamsVisStyle", c.chamsVisStyle);
    AppendInt(o, "chamsOccStyle", c.chamsOccStyle);

    AppendBool(o, "aimbotEnabled", c.aimbotEnabled);
    AppendInt(o, "aimActivation", static_cast<int>(c.aimActivation));
    AppendBind(o, "aimBind", c.aimBind);
    AppendBind(o, "triggerBind", c.triggerBind);
    AppendBool(o, "aimbotDrawFov", c.aimbotDrawFov);
    AppendBool(o, "aimbotDrawTarget", c.aimbotDrawTarget);
    AppendBool(o, "aimbotFlashCheck", c.aimbotFlashCheck);
    AppendBool(o, "aimbotOnlyVisible", c.aimbotOnlyVisible);
    AppendBool(o, "triggerOnlyVisible", c.triggerOnlyVisible);
    AppendFloat(o, "aimbotFov", c.aimbotFov);
    AppendFloat(o, "aimbotSmooth", c.aimbotSmooth);
    AppendInt(o, "aimbotBone", c.aimbotBone);
    AppendInt(o, "aimbotHitboxMask", c.aimbotHitboxMask);
    AppendFloat(o, "aimbotTargetSwitchDelay", c.aimbotTargetSwitchDelay);
    AppendFloat(o, "hitHeadRadius", c.hitHeadRadius);
    AppendFloat(o, "hitBodyRadius", c.hitBodyRadius);
    AppendFloat(o, "hitLegsRadius", c.hitLegsRadius);
    AppendFloat(o, "hitArmsRadius", c.hitArmsRadius);

    AppendBool(o, "gateVisibility", c.gateVisibility);
    AppendInt(o, "gateMemoryMs", c.gateMemoryMs);
    AppendBool(o, "gateSmoke", c.gateSmoke);
    AppendFloat(o, "smokeRadius", c.smokeRadius);
    AppendBool(o, "gateFailOpen", c.gateFailOpen);
    AppendBool(o, "nnRecoil", c.nnRecoil);
    AppendFloat(o, "nnRecoilStrength", c.nnRecoilStrength);
    AppendBool(o, "nnRecord", c.nnRecord);
    AppendBool(o, "nnRanker", c.nnRanker);
    AppendFloat(o, "nnRankerThreshold", c.nnRankerThreshold);

    AppendInt(o, "weaponSelected", c.weaponSelected);
    AppendBool(o, "triggerMaster", c.triggerMaster);
    AppendBool(o, "rcsMaster", c.rcsMaster);
    AppendInt(o, "triggerHitboxMask", c.triggerHitboxMask);
    for (int p = 0; p < WeaponProfiles::kProfileCount; ++p) {
        const char* pk = WeaponProfiles::kProfiles[p].key;
        char k[96];
        const auto& t = c.triggerWeapons[p];
        std::snprintf(k, sizeof(k), "trig_%s_useAim", pk); AppendBool(o, k, t.useAim);
        std::snprintf(k, sizeof(k), "trig_%s_sticky", pk); AppendBool(o, k, t.sticky);
        std::snprintf(k, sizeof(k), "trig_%s_delayBefore", pk); AppendFloat(o, k, t.delayBeforeMs);
        std::snprintf(k, sizeof(k), "trig_%s_delayAfter", pk); AppendFloat(o, k, t.delayAfterMs);
        const auto& r = c.rcsWeapons[p];
        std::snprintf(k, sizeof(k), "rcs_%s_strengthX", pk); AppendFloat(o, k, r.strengthX);
        std::snprintf(k, sizeof(k), "rcs_%s_strengthY", pk); AppendFloat(o, k, r.strengthY);
        std::snprintf(k, sizeof(k), "rcs_%s_startBullet", pk); AppendInt(o, k, r.startBullet);
        std::snprintf(k, sizeof(k), "rcs_%s_errorDeg", pk); AppendFloat(o, k, r.errorDeg);
        std::snprintf(k, sizeof(k), "rcs_%s_errorHz", pk); AppendFloat(o, k, r.errorHz);
        std::snprintf(k, sizeof(k), "rcs_%s_errorJitter", pk); AppendFloat(o, k, r.errorJitter);
    }

    AppendBool(o, "bhop", c.bhop);
    AppendBool(o, "autoStrafe", c.autoStrafe);
    AppendBool(o, "autoStop", c.autoStop);
    AppendBool(o, "radarHack", c.radarHack);
    AppendBool(o, "noFlash", c.noFlash);
    AppendBool(o, "obsBypass", c.obsBypass);

    AppendBind(o, "bindMenu", c.bindMenu);
    AppendBind(o, "bindEsp", c.bindEsp);
    AppendBind(o, "bindChams", c.bindChams);
    AppendBind(o, "bindBhop", c.bindBhop);
    AppendBind(o, "bindRadar", c.bindRadar);
    AppendBind(o, "bindNoFlash", c.bindNoFlash);
    AppendBind(o, "bindGrenadeTraj", c.bindGrenadeTraj);
    AppendBind(o, "bindSoundEsp", c.bindSoundEsp);

    AppendBool(o, "fxRain", c.fxRain);
    AppendBool(o, "fxSnow", c.fxSnow);
    AppendBool(o, "fxSparks", c.fxSparks);
    AppendBool(o, "fxKillAnim", c.fxKillAnim);
    AppendFloat(o, "fxIntensity", c.fxIntensity);
    AppendCol(o, "fxRainColor", c.fxRainColor);
    AppendCol(o, "fxSnowColor", c.fxSnowColor);
    AppendCol(o, "fxSparksColor", c.fxSparksColor);
    AppendCol(o, "fxKillColor", c.fxKillColor);

    AppendBool(o, "soundEsp", c.soundEsp);
    AppendBool(o, "soundEspChamsBurst", c.soundEspChamsBurst);
    AppendCol(o, "soundEspColor", c.soundEspColor);
    AppendFloat(o, "soundEspMaxDist", c.soundEspMaxDist);
    AppendFloat(o, "soundEspMinSpeed", c.soundEspMinSpeed);
    AppendFloat(o, "soundEspRadius", c.soundEspRadius);
    AppendFloat(o, "soundEspDuration", c.soundEspDuration);
    AppendFloat(o, "soundEspThickness", c.soundEspThickness);
    AppendInt(o, "soundEspRingCount", c.soundEspRingCount);
    AppendBool(o, "soundEspFill", c.soundEspFill);

    AppendBool(o, "hitmarker", c.hitmarker);
    AppendBool(o, "crosshairCustom", c.crosshairCustom);
    AppendCol(o, "crosshairColor", c.crosshairColor);
    AppendFloat(o, "crosshairSize", c.crosshairSize);
    AppendFloat(o, "crosshairGap", c.crosshairGap);
    AppendFloat(o, "crosshairThick", c.crosshairThick);
    AppendBool(o, "spectatorList", c.spectatorList);
    AppendBool(o, "grenadeTrajectory", c.grenadeTrajectory);

    AppendBool(o, "showWatermark", c.showWatermark);
    o += "watermarkNick ";
    o += c.watermarkNick;
    o += '\n';
    AppendBool(o, "showBindsHud", c.showBindsHud);
    AppendBool(o, "showBombTimer", c.showBombTimer);
    AppendBool(o, "hudLiquidGlass", c.hudLiquidGlass);
    for (int e = 0; e < HudElemCount; ++e) {
        char k[64];
        std::snprintf(k, sizeof(k), "hudLayout_%s", kHudElementNames[e]);
        AppendOff2(o, k, c.hudLayout[e]);
    }
    return o;
}

namespace {

std::string Trim(std::string s) {
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool ParseFloatExact(const std::string& v, float& out) {
    char* end = nullptr;
    const char* s = v.c_str();
    errno = 0;
    const float f = std::strtof(s, &end);
    if (end == s) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0') return false;
    if (!std::isfinite(f)) return false;
    out = f;
    return true;
}

bool ParseIntExact(const std::string& v, int& out) {
    char* end = nullptr;
    const char* s = v.c_str();
    errno = 0;
    const long n = std::strtol(s, &end, 10);
    if (end == s) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0') return false;
    if (n < -2147483647L || n > 2147483647L) return false;
    out = static_cast<int>(n);
    return true;
}

bool ParseColExact(const std::string& v, float out[4]) {
    char* end = nullptr;
    const char* s = v.c_str();
    float a[4]{};
    for (int i = 0; i < 4; ++i) {
        a[i] = std::strtof(s, &end);
        if (end == s || !std::isfinite(a[i])) return false;
        s = end;
    }
    while (*s == ' ' || *s == '\t') ++s;
    if (*s != '\0') return false;
    for (int i = 0; i < 4; ++i) out[i] = a[i];
    return true;
}

bool ParseOffExact(const std::string& v, EspElementOffset& o) {
    char* end = nullptr;
    const char* s = v.c_str();
    float a[4]{};
    for (int i = 0; i < 4; ++i) {
        a[i] = std::strtof(s, &end);
        if (end == s || !std::isfinite(a[i])) return false;
        s = end;
    }
    while (*s == ' ' || *s == '\t') ++s;
    if (*s != '\0') return false;
    o.nx = a[0]; o.ny = a[1]; o.px = a[2]; o.py = a[3];
    return true;
}

bool ParseOff2Exact(const std::string& v, HudElementPos& p) {
    char* end = nullptr;
    const char* s = v.c_str();
    float a[2]{};
    for (int i = 0; i < 2; ++i) {
        a[i] = std::strtof(s, &end);
        if (end == s || !std::isfinite(a[i])) return false;
        s = end;
    }
    while (*s == ' ' || *s == '\t') ++s;
    if (*s != '\0') return false;
    p.nx = a[0]; p.ny = a[1];
    return true;
}

struct Reader {
    const std::map<std::string, std::string>& m;
    std::string error{};
    bool ok = true;

    bool Fail(const std::string& msg) {
        if (ok) { ok = false; error = msg; }
        return false;
    }
    bool Bool(const char* k, bool& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        if (it->second == "1") { dst = true; return true; }
        if (it->second == "0") { dst = false; return true; }
        return Fail(std::string("invalid boolean for '") + k + "'");
    }
    bool Int(const char* k, int& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        int v = 0;
        if (!ParseIntExact(it->second, v)) return Fail(std::string("invalid integer for '") + k + "'");
        dst = v;
        return true;
    }
    bool Float(const char* k, float& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        float v = 0.f;
        if (!ParseFloatExact(it->second, v)) return Fail(std::string("invalid number for '") + k + "'");
        dst = v;
        return true;
    }
    bool Col(const char* k, float dst[4]) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        if (!ParseColExact(it->second, dst)) return Fail(std::string("invalid color for '") + k + "'");
        return true;
    }
    bool Off(const char* k, EspElementOffset& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        if (!ParseOffExact(it->second, dst)) return Fail(std::string("invalid offset for '") + k + "'");
        return true;
    }
    bool Off2(const char* k, HudElementPos& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        if (!ParseOff2Exact(it->second, dst)) return Fail(std::string("invalid HUD position for '") + k + "'");
        return true;
    }
    bool Bind(const char* base, KeyBind& b, bool* sawVk = nullptr) {
        char k[96];
        std::snprintf(k, sizeof(k), "%sVk", base);
        auto it = m.find(k);
        if (it != m.end()) {
            int v = 0;
            if (!ParseIntExact(it->second, v)) return Fail(std::string("invalid key code for '") + base + "'");
            b.vk = v;
            if (sawVk) *sawVk = true;
        }
        std::snprintf(k, sizeof(k), "%sMode", base);
        auto im = m.find(k);
        if (im != m.end()) {
            int v = 0;
            if (!ParseIntExact(im->second, v) || (v != 0 && v != 1))
                return Fail(std::string("invalid bind mode for '") + base + "'");
            b.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold;
        }
        return true;
    }
};

} // namespace

bool ParseConfigText(const std::string& text, OverlayConfig& out, std::string* error) {
    std::map<std::string, std::string> m;
    {
        std::istringstream ss(text);
        std::string line;
        while (std::getline(ss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const std::string t = Trim(line);
            if (t.empty() || t[0] == '#') continue;
            std::size_t sp = 0;
            while (sp < t.size() && t[sp] != ' ' && t[sp] != '\t') ++sp;
            const std::string key = t.substr(0, sp);
            const std::string val = (sp < t.size()) ? Trim(t.substr(sp)) : std::string();
            m[key] = val;
        }
    }

    // cfgVersion is mandatory: an arbitrary text must not silently import as defaults.
    auto verIt = m.find("cfgVersion");
    if (verIt == m.end()) {
        if (error) *error = "missing cfgVersion line";
        return false;
    }
    int fileVersion = 0;
    if (!ParseIntExact(verIt->second, fileVersion) || fileVersion < 1) {
        if (error) *error = "invalid cfgVersion value";
        return false;
    }
    if (fileVersion > kConfigSchemaVersion) {
        if (error) *error = "unsupported config version (newer than this build)";
        return false;
    }

    OverlayConfig nc;
    Reader r{m};

    r.Int("cfgVersion", fileVersion);
    r.Bool("trustedMode", nc.trustedMode);
    r.Bool("darkTheme", nc.darkTheme);
    r.Float("guiScale", nc.guiScale);
    r.Int("lang", nc.lang);
    r.Int("colorPreset", nc.colorPreset);
    r.Col("accentColor", nc.accentColor);

    r.Bool("espEnabled", nc.espEnabled);
    r.Bool("espOnlyVisible", nc.espOnlyVisible);
    r.Bool("espBox", nc.espBox);
    r.Bool("espSkeleton", nc.espSkeleton);
    r.Bool("espHead", nc.espHead);
    r.Bool("espHealth", nc.espHealth);
    r.Bool("espName", nc.espName);
    r.Bool("espWeapon", nc.espWeapon);
    r.Bool("espDistance", nc.espDistance);
    r.Bool("espSnapline", nc.espSnapline);
    r.Col("espBoxColor", nc.espBoxColor);
    r.Col("espSkelColor", nc.espSkelColor);
    r.Col("espNameColor", nc.espNameColor);
    r.Col("espWeaponColor", nc.espWeaponColor);
    for (int e = 0; e < EspElemCount && r.ok; ++e) {
        char k[64];
        std::snprintf(k, sizeof(k), "espLayout_%s", kEspElementNames[e]);
        r.Off(k, nc.espLayout[e]);
    }
    r.Off("espWeaponLayout_box", nc.espWeaponLayout.box);
    r.Off("espWeaponLayout_name", nc.espWeaponLayout.name);
    r.Off("espWeaponLayout_distance", nc.espWeaponLayout.distance);

    r.Bool("espWeaponWorld", nc.espWeaponWorld);
    r.Bool("espWeaponBox", nc.espWeaponBox);
    r.Bool("espWeaponDist", nc.espWeaponDist);
    r.Bool("espWeaponName", nc.espWeaponName);
    r.Col("espWeaponWorldColor", nc.espWeaponWorldColor);

    r.Bool("chamsEnabled", nc.chamsEnabled);
    r.Col("chamsVisColor", nc.chamsVisColor);
    r.Col("chamsOccColor", nc.chamsOccColor);
    r.Int("chamsVisStyle", nc.chamsVisStyle);
    r.Int("chamsOccStyle", nc.chamsOccStyle);

    r.Bool("aimbotEnabled", nc.aimbotEnabled);
    {
        auto it = m.find("aimActivation");
        if (it != m.end()) {
            int v = 0;
            if (!ParseIntExact(it->second, v)) r.Fail("invalid integer for 'aimActivation'");
            else nc.aimActivation = static_cast<AimActivation>(v);
        }
    }
    r.Bind("aimBind", nc.aimBind);
    r.Bind("triggerBind", nc.triggerBind);
    r.Bool("aimbotDrawFov", nc.aimbotDrawFov);
    r.Bool("aimbotDrawTarget", nc.aimbotDrawTarget);
    r.Bool("aimbotFlashCheck", nc.aimbotFlashCheck);
    r.Bool("aimbotOnlyVisible", nc.aimbotOnlyVisible);
    r.Bool("triggerOnlyVisible", nc.triggerOnlyVisible);
    r.Float("aimbotFov", nc.aimbotFov);
    r.Float("aimbotSmooth", nc.aimbotSmooth);
    r.Int("aimbotBone", nc.aimbotBone);
    r.Int("aimbotHitboxMask", nc.aimbotHitboxMask);
    r.Float("aimbotTargetSwitchDelay", nc.aimbotTargetSwitchDelay);
    r.Float("hitHeadRadius", nc.hitHeadRadius);
    r.Float("hitBodyRadius", nc.hitBodyRadius);
    r.Float("hitLegsRadius", nc.hitLegsRadius);
    r.Float("hitArmsRadius", nc.hitArmsRadius);

    r.Bool("gateVisibility", nc.gateVisibility);
    r.Int("gateMemoryMs", nc.gateMemoryMs);
    r.Bool("gateSmoke", nc.gateSmoke);
    r.Float("smokeRadius", nc.smokeRadius);
    r.Bool("gateFailOpen", nc.gateFailOpen);
    r.Bool("nnRecoil", nc.nnRecoil);
    r.Float("nnRecoilStrength", nc.nnRecoilStrength);
    r.Bool("nnRecord", nc.nnRecord);
    r.Bool("nnRanker", nc.nnRanker);
    r.Float("nnRankerThreshold", nc.nnRankerThreshold);

    int legacyWeaponSelected = 0;
    bool sawWeaponSelected = false;
    {
        auto it = m.find("weaponSelected");
        if (it != m.end()) {
            if (!ParseIntExact(it->second, legacyWeaponSelected))
                r.Fail("invalid integer for 'weaponSelected'");
            else sawWeaponSelected = true;
        }
    }
    r.Bool("triggerMaster", nc.triggerMaster);
    r.Bool("rcsMaster", nc.rcsMaster);
    r.Int("triggerHitboxMask", nc.triggerHitboxMask);

    // Stable profile keys (schema v4+).
    struct ProfileKey { int id; const char* key; };
    std::vector<ProfileKey> pkeys;
    for (int p = 0; p < WeaponProfiles::kProfileCount; ++p)
        pkeys.push_back({ p, WeaponProfiles::kProfiles[p].key });

    for (const auto& pk : pkeys) {
        char k[96];
        std::snprintf(k, sizeof(k), "trig_%s_useAim", pk.key);      r.Bool(k, nc.triggerWeapons[pk.id].useAim);
        std::snprintf(k, sizeof(k), "trig_%s_sticky", pk.key);      r.Bool(k, nc.triggerWeapons[pk.id].sticky);
        std::snprintf(k, sizeof(k), "trig_%s_delayBefore", pk.key); r.Float(k, nc.triggerWeapons[pk.id].delayBeforeMs);
        std::snprintf(k, sizeof(k), "trig_%s_delayAfter", pk.key);  r.Float(k, nc.triggerWeapons[pk.id].delayAfterMs);
        std::snprintf(k, sizeof(k), "rcs_%s_strengthX", pk.key);    r.Float(k, nc.rcsWeapons[pk.id].strengthX);
        std::snprintf(k, sizeof(k), "rcs_%s_strengthY", pk.key);    r.Float(k, nc.rcsWeapons[pk.id].strengthY);
        std::snprintf(k, sizeof(k), "rcs_%s_startBullet", pk.key);  r.Int(k, nc.rcsWeapons[pk.id].startBullet);
        std::snprintf(k, sizeof(k), "rcs_%s_errorDeg", pk.key);     r.Float(k, nc.rcsWeapons[pk.id].errorDeg);
        std::snprintf(k, sizeof(k), "rcs_%s_errorHz", pk.key);      r.Float(k, nc.rcsWeapons[pk.id].errorHz);
        std::snprintf(k, sizeof(k), "rcs_%s_errorJitter", pk.key);  r.Float(k, nc.rcsWeapons[pk.id].errorJitter);
    }

    r.Bool("bhop", nc.bhop);
    r.Bool("autoStrafe", nc.autoStrafe);
    r.Bool("autoStop", nc.autoStop);
    r.Bool("radarHack", nc.radarHack);
    r.Bool("noFlash", nc.noFlash);
    r.Bool("obsBypass", nc.obsBypass);

    r.Bind("bindMenu", nc.bindMenu);
    r.Bind("bindEsp", nc.bindEsp);
    r.Bind("bindChams", nc.bindChams);
    r.Bind("bindBhop", nc.bindBhop);
    r.Bind("bindRadar", nc.bindRadar);
    r.Bind("bindNoFlash", nc.bindNoFlash);
    r.Bind("bindGrenadeTraj", nc.bindGrenadeTraj);
    r.Bind("bindSoundEsp", nc.bindSoundEsp);

    r.Bool("fxRain", nc.fxRain);
    r.Bool("fxSnow", nc.fxSnow);
    r.Bool("fxSparks", nc.fxSparks);
    r.Bool("fxKillAnim", nc.fxKillAnim);
    r.Float("fxIntensity", nc.fxIntensity);
    r.Col("fxRainColor", nc.fxRainColor);
    r.Col("fxSnowColor", nc.fxSnowColor);
    r.Col("fxSparksColor", nc.fxSparksColor);
    r.Col("fxKillColor", nc.fxKillColor);

    r.Bool("soundEsp", nc.soundEsp);
    r.Bool("soundEspChamsBurst", nc.soundEspChamsBurst);
    r.Col("soundEspColor", nc.soundEspColor);
    r.Float("soundEspMaxDist", nc.soundEspMaxDist);
    r.Float("soundEspMinSpeed", nc.soundEspMinSpeed);
    r.Float("soundEspRadius", nc.soundEspRadius);
    r.Float("soundEspDuration", nc.soundEspDuration);
    r.Float("soundEspThickness", nc.soundEspThickness);
    r.Int("soundEspRingCount", nc.soundEspRingCount);
    r.Bool("soundEspFill", nc.soundEspFill);

    r.Bool("hitmarker", nc.hitmarker);
    r.Bool("crosshairCustom", nc.crosshairCustom);
    r.Col("crosshairColor", nc.crosshairColor);
    r.Float("crosshairSize", nc.crosshairSize);
    r.Float("crosshairGap", nc.crosshairGap);
    r.Float("crosshairThick", nc.crosshairThick);
    r.Bool("spectatorList", nc.spectatorList);
    r.Bool("grenadeTrajectory", nc.grenadeTrajectory);

    r.Bool("showWatermark", nc.showWatermark);
    {
        auto it = m.find("watermarkNick");
        if (it != m.end()) {
            std::snprintf(nc.watermarkNick, sizeof(nc.watermarkNick), "%s", it->second.c_str());
        }
    }
    r.Bool("showBindsHud", nc.showBindsHud);
    r.Bool("showBombTimer", nc.showBombTimer);
    r.Bool("hudLiquidGlass", nc.hudLiquidGlass);
    for (int e = 0; e < HudElemCount && r.ok; ++e) {
        char k[64];
        std::snprintf(k, sizeof(k), "hudLayout_%s", kHudElementNames[e]);
        r.Off2(k, nc.hudLayout[e]);
    }

    // ---- legacy schema migrations (v1..v3) -----------------------------------------
    using TrigCfg = OverlayConfig::TriggerWeaponCfg;
    using RcsCfg  = OverlayConfig::RcsCfg;
    TrigCfg legacyTrig[14]{};
    RcsCfg  legacyRcs[14]{};
    bool legacyTrigSeen[14]{};
    bool legacyRcsSeen[14]{};

    if (fileVersion < 4) {
        for (const auto& kv : m) {
            int w = -1; char field[40]{};
            if (std::sscanf(kv.first.c_str(), "trig%d_%39s", &w, field) == 2 && w >= 0 && w < 14) {
                if (!std::strcmp(field, "enabled")) {
                    // Old per-weapon gate: ignored by design.
                } else if (!std::strcmp(field, "useAim")) {
                    int v = 0;
                    if (ParseIntExact(kv.second, v)) { legacyTrig[w].useAim = v != 0; legacyTrigSeen[w] = true; }
                } else if (!std::strcmp(field, "sticky")) {
                    int v = 0;
                    if (ParseIntExact(kv.second, v)) { legacyTrig[w].sticky = v != 0; legacyTrigSeen[w] = true; }
                } else if (!std::strcmp(field, "delayBefore")) {
                    float v = 0.f;
                    if (ParseFloatExact(kv.second, v)) { legacyTrig[w].delayBeforeMs = v; legacyTrigSeen[w] = true; }
                } else if (!std::strcmp(field, "delayAfter")) {
                    float v = 0.f;
                    if (ParseFloatExact(kv.second, v)) { legacyTrig[w].delayAfterMs = v; legacyTrigSeen[w] = true; }
                }
            } else if (std::sscanf(kv.first.c_str(), "rcs%d_%39s", &w, field) == 2 && w >= 0 && w < 14) {
                if (!std::strcmp(field, "enabled")) {
                    // Old per-weapon gate: ignored by design.
                } else {
                    auto setF = [&](float& dst) {
                        float v = 0.f;
                        if (ParseFloatExact(kv.second, v)) { dst = v; legacyRcsSeen[w] = true; }
                    };
                    auto setI = [&](int& dst) {
                        int v = 0;
                        if (ParseIntExact(kv.second, v)) { dst = v; legacyRcsSeen[w] = true; }
                    };
                    if (!std::strcmp(field, "strengthX")) setF(legacyRcs[w].strengthX);
                    else if (!std::strcmp(field, "strengthY")) setF(legacyRcs[w].strengthY);
                    else if (!std::strcmp(field, "startBullet")) setI(legacyRcs[w].startBullet);
                    else if (!std::strcmp(field, "errorDeg")) setF(legacyRcs[w].errorDeg);
                    else if (!std::strcmp(field, "errorHz")) setF(legacyRcs[w].errorHz);
                    else if (!std::strcmp(field, "errorJitter")) setF(legacyRcs[w].errorJitter);
                }
            }
        }
        for (int w = 0; w < 14; ++w) {
            const int id = WeaponProfiles::MigrateLegacySlot(w);
            if (id < 0) continue;
            if (legacyTrigSeen[w]) nc.triggerWeapons[id] = legacyTrig[w];
            if (legacyRcsSeen[w])  nc.rcsWeapons[id] = legacyRcs[w];
        }
    }

    if (fileVersion < 2) {
        // v2: RCS tracks the exact extrapolated PunchAt; reset stale saved values.
        for (int p = 0; p < OverlayConfig::kWeaponCount; ++p) nc.rcsWeapons[p] = RcsCfg{};
        nc.nnRecoil = false;
        nc.nnRecoilStrength = 0.f;
    }

    if (sawWeaponSelected) {
        if (fileVersion < 4)
            nc.weaponSelected = WeaponProfiles::MigrateLegacySlot(legacyWeaponSelected);
        else
            nc.weaponSelected = legacyWeaponSelected;
    }

    if (!r.ok) {
        if (error) *error = r.error;
        return false;
    }

    // ---- sanitize / clamp -----------------------------------------------------------
    auto clampRadius = [](float& rad) {
        if (!std::isfinite(rad)) rad = 4.f;
        rad = std::clamp(rad, 0.5f, 40.f);
    };
    clampRadius(nc.hitHeadRadius);
    clampRadius(nc.hitBodyRadius);
    clampRadius(nc.hitLegsRadius);
    clampRadius(nc.hitArmsRadius);
    ClampEspLayout(nc.espLayout);
    LockEspEnemyBox(nc.espLayout);
    ClampWeaponEspLayout(nc.espWeaponLayout);
    if (!std::isfinite(nc.guiScale)) nc.guiScale = 1.0f;
    nc.guiScale = std::clamp(nc.guiScale, 0.75f, 1.5f);
    {
        const int act = static_cast<int>(nc.aimActivation);
        if (act < static_cast<int>(AimActivation::Always) ||
            act > static_cast<int>(AimActivation::OnAttack))
            nc.aimActivation = AimActivation::OnKey;
    }
    if (!WeaponProfiles::IsValidProfile(nc.weaponSelected))
        nc.weaponSelected = WeaponProfiles::kAk47;
    auto sanitizeBind = [](KeyBind& bind, int fallbackVk) {
        if (bind.vk < 0 || bind.vk >= 256) bind.vk = fallbackVk;
        const int mode = static_cast<int>(bind.mode);
        if (mode != static_cast<int>(BindMode::Hold) &&
            mode != static_cast<int>(BindMode::Toggle))
            bind.mode = BindMode::Hold;
    };
    sanitizeBind(nc.aimBind, 0);
    sanitizeBind(nc.triggerBind, 0);
    sanitizeBind(nc.bindMenu, VK_DELETE);
    sanitizeBind(nc.bindEsp, 0);
    sanitizeBind(nc.bindChams, 0);
    sanitizeBind(nc.bindBhop, 0);
    sanitizeBind(nc.bindRadar, 0);
    sanitizeBind(nc.bindNoFlash, 0);
    sanitizeBind(nc.bindGrenadeTraj, 0);
    sanitizeBind(nc.bindSoundEsp, 0);
    if (nc.activeTab < 0 || nc.activeTab > 5) nc.activeTab = 0;
    if (nc.visualSubTab < 0 || nc.visualSubTab > 4) nc.visualSubTab = 0;
    ClampHudLayout(nc.hudLayout);
    nc.watermarkNick[sizeof(nc.watermarkNick) - 1] = '\0';

    out = nc;
    if (error) error->clear();
    return true;
}

// ---- SLZ1 share code ----------------------------------------------------------------

namespace {

std::string RleEncode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    std::size_t i = 0;
    while (i < in.size()) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        std::size_t run = 1;
        while (i + run < in.size() && run < 255 &&
               static_cast<unsigned char>(in[i + run]) == c) ++run;
        out.push_back(static_cast<char>(run));
        out.push_back(static_cast<char>(c));
        i += run;
    }
    return out;
}

bool RleDecode(const std::string& in, std::string& out, std::string& err) {
    out.clear();
    out.reserve(in.size());
    if (in.size() % 2 != 0) { err = "corrupted compressed payload"; return false; }
    for (std::size_t i = 0; i + 1 < in.size(); i += 2) {
        const unsigned char count = static_cast<unsigned char>(in[i]);
        if (count == 0) { err = "corrupted compressed payload (zero run)"; return false; }
        out.append(count, in[i + 1]);
        if (out.size() > 512 * 1024) { err = "corrupted compressed payload (too large)"; return false; }
    }
    return true;
}

uint32_t Fnv1a(const std::string& data) {
    uint32_t h = 2166136261u;
    for (unsigned char c : data) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

const char kBase32Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

std::string Base32Encode(const std::string& data) {
    std::string out;
    out.reserve((data.size() + 4) / 5 * 8);
    int bits = 0;
    uint32_t val = 0;
    for (unsigned char c : data) {
        val = (val << 8) | c;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out.push_back(kBase32Alphabet[(val >> bits) & 31]);
        }
    }
    if (bits > 0) out.push_back(kBase32Alphabet[(val << (5 - bits)) & 31]);
    return out;
}

int Base32Value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a';
    if (c >= '2' && c <= '7') return c - '2' + 26;
    return -1;
}

bool Base32Decode(const std::string& s, std::string& out) {
    out.clear();
    uint32_t val = 0;
    int bits = 0;
    for (char ch : s) {
        if (ch == ' ' || ch == '\r' || ch == '\n' || ch == '\t') continue;
        const int d = Base32Value(ch);
        if (d < 0) return false;
        val = (val << 5) | static_cast<uint32_t>(d);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((val >> bits) & 0xFF));
        }
    }
    if (bits > 0) {
        // Remaining bits must be padding zeros.
        if ((val & ((1u << bits) - 1u)) != 0) return false;
    }
    return true;
}

} // namespace

std::string ConfigChecksumHex(const std::string& text) {
    uint32_t h = Fnv1a(text);
    char b[16];
    std::snprintf(b, sizeof(b), "%08x", h);
    return b;
}

std::string EncodeConfigCode(const OverlayConfig& cfg) {
    const std::string raw = SerializeConfig(cfg);
    const std::string comp = RleEncode(raw);
    const uint32_t checksum = Fnv1a(comp);
    std::string payload;
    payload.reserve(5 + comp.size());
    payload.push_back(static_cast<char>(kConfigSchemaVersion));
    payload.push_back(static_cast<char>(checksum & 0xFF));
    payload.push_back(static_cast<char>((checksum >> 8) & 0xFF));
    payload.push_back(static_cast<char>((checksum >> 16) & 0xFF));
    payload.push_back(static_cast<char>((checksum >> 24) & 0xFF));
    payload += comp;
    return "SLZ1-" + Base32Encode(payload);
}

CodecStatus DecodeConfigCode(const std::string& code, OverlayConfig& out, std::string& error) {
    error.clear();
    std::string s = Trim(code);
    if (s.size() < 5 || s.compare(0, 5, "SLZ1-") != 0) {
        error = "unsupported or missing SLZ1- prefix";
        return CodecStatus::BadPrefix;
    }
    const std::string body = s.substr(5);
    std::string payload;
    if (!Base32Decode(body, payload) || payload.size() < 5) {
        error = "damaged code (base32 alphabet or length)";
        return CodecStatus::BadBase32;
    }
    const int version = static_cast<unsigned char>(payload[0]);
    if (version > kConfigSchemaVersion) {
        error = "unsupported config version " + std::to_string(version) +
                " (this build supports up to " + std::to_string(kConfigSchemaVersion) + ")";
        return CodecStatus::UnsupportedVersion;
    }
    if (version < 1) {
        error = "invalid config version in code";
        return CodecStatus::UnsupportedVersion;
    }
    const uint32_t stored = static_cast<unsigned char>(payload[1]) |
                            (static_cast<uint32_t>(static_cast<unsigned char>(payload[2])) << 8) |
                            (static_cast<uint32_t>(static_cast<unsigned char>(payload[3])) << 16) |
                            (static_cast<uint32_t>(static_cast<unsigned char>(payload[4])) << 24);
    const std::string comp = payload.substr(5);
    const uint32_t actual = Fnv1a(comp);
    if (stored != actual) {
        error = "checksum mismatch (code was damaged or truncated)";
        return CodecStatus::Checksum;
    }
    std::string raw;
    std::string rleErr;
    if (!RleDecode(comp, raw, rleErr)) {
        error = rleErr;
        return CodecStatus::CorruptPayload;
    }
    std::string parseErr;
    if (!ParseConfigText(raw, out, &parseErr)) {
        error = "corrupted config fields: " + parseErr;
        return CodecStatus::ParseError;
    }
    return CodecStatus::Ok;
}

const char* CodecStatusName(CodecStatus st) {
    switch (st) {
    case CodecStatus::Ok: return "ok";
    case CodecStatus::BadPrefix: return "bad_prefix";
    case CodecStatus::BadBase32: return "bad_base32";
    case CodecStatus::UnsupportedVersion: return "unsupported_version";
    case CodecStatus::Checksum: return "checksum_mismatch";
    case CodecStatus::CorruptPayload: return "corrupt_payload";
    case CodecStatus::ParseError: return "parse_error";
    }
    return "unknown";
}

bool EncodeConfigCodeFromText(const std::string& text, std::string& outCode) {
    OverlayConfig tmp{};
    std::string err;
    if (!ParseConfigText(text, tmp, &err)) return false;
    outCode = EncodeConfigCode(tmp);
    return true;
}

bool DecodeConfigCodeToText(const std::string& code, std::string& outText, std::string& error) {
    OverlayConfig tmp{};
    if (DecodeConfigCode(code, tmp, error) != CodecStatus::Ok) return false;
    outText = SerializeConfig(tmp);
    return true;
}

} // namespace Silenzio
