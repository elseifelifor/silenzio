// Checks for Config/ConfigCodec: canonical serialization, migrations, SLZ1 codes.
#include <cstdio>
#include <string>
#include "Silenzio/Config/ConfigCodec.h"
#include "Silenzio/Gui/Gui.h"

using namespace Silenzio;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    // Round trip + deterministic serialization; UI-only fields are excluded.
    OverlayConfig a;
    a.aimbotEnabled = true;
    a.aimbotSmooth = 7.5f;
    a.triggerMaster = true;
    a.triggerWeapons[WeaponProfiles::kAk47].sticky = true;
    a.triggerWeapons[WeaponProfiles::kAk47].delayBeforeMs = 25.f;
    a.rcsWeapons[WeaponProfiles::kAk47].strengthX = 55.f;
    a.trustedMode = true;
    a.showWatermark = true;
    a.hudLiquidGlass = true;
    a.hudLayout[0] = { 0.25f, 0.5f };
    const std::string text1 = SerializeConfig(a);
    CHECK(text1.find("cfgVersion 4") != std::string::npos);

    OverlayConfig b;
    b.aimbotEnabled = true;
    b.aimbotSmooth = 7.5f;
    b.triggerMaster = true;
    b.triggerWeapons[WeaponProfiles::kAk47].sticky = true;
    b.triggerWeapons[WeaponProfiles::kAk47].delayBeforeMs = 25.f;
    b.rcsWeapons[WeaponProfiles::kAk47].strengthX = 55.f;
    b.trustedMode = true;
    b.showWatermark = true;
    b.hudLiquidGlass = true;
    b.hudLayout[0] = { 0.25f, 0.5f };
    b.activeTab = 5;
    b.visualSubTab = 4;
    b.showMenu = false;
    const std::string text2 = SerializeConfig(b);
    CHECK(text1 == text2);
    CHECK(EncodeConfigCode(a) == EncodeConfigCode(b));

    OverlayConfig parsed;
    std::string err;
    CHECK(ParseConfigText(text1, parsed, &err));
    CHECK(parsed.aimbotEnabled && parsed.trustedMode && parsed.showWatermark && parsed.hudLiquidGlass);
    CHECK(parsed.triggerMaster);
    CHECK(parsed.triggerWeapons[WeaponProfiles::kAk47].sticky);
    CHECK(parsed.triggerWeapons[WeaponProfiles::kAk47].delayBeforeMs == 25.f);
    CHECK(parsed.rcsWeapons[WeaponProfiles::kAk47].strengthX == 55.f);
    CHECK(SerializeConfig(parsed) == text1);

    // Empty/garbage input is rejected instead of silently importing defaults.
    CHECK(!ParseConfigText("", parsed, &err));
    CHECK(!ParseConfigText("aimbotEnabled 1\n", parsed, &err));
    CHECK(!ParseConfigText("cfgVersion abc\n", parsed, &err));
    CHECK(!ParseConfigText("cfgVersion 4\naimbotSmooth notanumber\n", parsed, &err));
    CHECK(!ParseConfigText("cfgVersion 999\n", parsed, &err));

    // Share code round trip and deterministic output.
    const std::string code = EncodeConfigCode(a);
    CHECK(code.rfind("SLZ1-", 0) == 0);
    OverlayConfig decoded;
    std::string derr;
    CHECK(DecodeConfigCode(code, decoded, derr) == CodecStatus::Ok);
    CHECK(SerializeConfig(decoded) == text1);
    CHECK(EncodeConfigCode(decoded) == code);
    CHECK(decoded.hudLayout[0].nx == 0.25f && decoded.hudLayout[0].ny == 0.5f);
    CHECK(decoded.rcsWeapons[WeaponProfiles::kAk47].strengthX == 55.f);

    // A one-character change in the payload is detected by the checksum.
    {
        std::string bad = code;
        const std::size_t pos = bad.size() - 3;
        bad[pos] = (bad[pos] == 'A') ? 'B' : 'A';
        OverlayConfig out;
        const CodecStatus st = DecodeConfigCode(bad, out, derr);
        CHECK(st == CodecStatus::Checksum || st == CodecStatus::BadBase32);
        CHECK(!derr.empty());
    }
    // Bad prefix / bad characters / unsupported version.
    {
        OverlayConfig out;
        CHECK(DecodeConfigCode("NOPE-AAAA", out, derr) == CodecStatus::BadPrefix);
        CHECK(CodecStatusName(CodecStatus::BadPrefix) != nullptr);
        CHECK(DecodeConfigCode("SLZ1-!!!", out, derr) == CodecStatus::BadBase32);
        std::string v9 = code;
        v9[5] = 'Z'; // mutate schema byte
        const CodecStatus st = DecodeConfigCode(v9, out, derr);
        CHECK(st == CodecStatus::Checksum || st == CodecStatus::UnsupportedVersion ||
              st == CodecStatus::BadBase32 || st == CodecStatus::CorruptPayload);
        CHECK(CodecStatusName(CodecStatus::Checksum) != nullptr);
    }
    // EncodeConfigCodeFromText helper.
    {
        std::string c2;
        CHECK(EncodeConfigCodeFromText(text1, c2) && c2 == code);
        CHECK(!EncodeConfigCodeFromText("garbage", c2));
    }

    // ---- v3 legacy migration: indices 0..13 -> stable ids, boolean gates ignored ----
    {
        OverlayConfig v3;
        v3.aimbotEnabled = true;
        (void)v3;
        std::string legacy =
            "cfgVersion 3\n"
            "weaponSelected 10\n"      // legacy slot 10 = MP9
            "aimbotEnabled 1\n"
            "triggerMaster 1\n"
            "trig10_enabled 0\n"       // ignored gate
            "trig10_useAim 1\n"
            "trig10_sticky 1\n"
            "trig10_delayBefore 15\n"
            "trig10_delayAfter 60\n"
            "rcs10_enabled 0\n"        // ignored gate
            "rcs10_strengthX 42\n"
            "rcs10_strengthY 77\n"
            "rcs10_startBullet 3\n"
            "trig1_sticky 1\n";        // legacy slot 1 = AK-47
        OverlayConfig out;
        CHECK(ParseConfigText(legacy, out, &err));
        CHECK(out.weaponSelected == WeaponProfiles::kMp9);
        CHECK(out.triggerWeapons[WeaponProfiles::kMp9].useAim);
        CHECK(out.triggerWeapons[WeaponProfiles::kMp9].sticky);
        CHECK(out.triggerWeapons[WeaponProfiles::kMp9].delayBeforeMs == 15.f);
        CHECK(out.triggerWeapons[WeaponProfiles::kMp9].delayAfterMs == 60.f);
        CHECK(out.rcsWeapons[WeaponProfiles::kMp9].strengthX == 42.f);
        CHECK(out.rcsWeapons[WeaponProfiles::kMp9].strengthY == 77.f);
        CHECK(out.rcsWeapons[WeaponProfiles::kMp9].startBullet == 3);
        CHECK(out.triggerWeapons[WeaponProfiles::kAk47].sticky);
        // A profile not present in v3 keeps defaults.
        CHECK(!out.triggerWeapons[WeaponProfiles::kP90].sticky);
        // v3 saved slot 11 was the single shotgun slot; migrates to shared shotgun.
        std::string legacyShot = "cfgVersion 3\nweaponSelected 11\ntrig11_sticky 1\n";
        OverlayConfig so;
        CHECK(ParseConfigText(legacyShot, so, &err));
        CHECK(so.weaponSelected == WeaponProfiles::kShotgun);
        CHECK(so.triggerWeapons[WeaponProfiles::kShotgun].sticky);
        // v4 stores stable keys and preserves values.
        const std::string v4text = SerializeConfig(out);
        OverlayConfig again;
        CHECK(ParseConfigText(v4text, again, &err));
        CHECK(again.triggerWeapons[WeaponProfiles::kMp9].sticky);
        CHECK(again.rcsWeapons[WeaponProfiles::kMp9].strengthX == 42.f);
    }

    std::printf(g_fail ? "config_codec_test: %d FAILED\n" : "config_codec_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
