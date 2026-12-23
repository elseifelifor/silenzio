// Checks for Config/WeaponProfiles.h: stable ids, defindex table and legacy slot migration.
#include <cstdio>
#include <cstring>
#include "Silenzio/Config/WeaponProfiles.h"

using namespace Silenzio::WeaponProfiles;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    // Every profile id is present, unique and indexed by its own id.
    for (int i = 0; i < kProfileCount; ++i) {
        CHECK(kProfiles[i].id == i);
        CHECK(IsValidProfile(kProfiles[i].id));
        CHECK(kProfiles[i].key && kProfiles[i].key[0]);
        CHECK(ProfileById(i) == &kProfiles[i]);
    }
    CHECK(!IsValidProfile(-1) && !IsValidProfile(kProfileCount));
    CHECK(std::strcmp(Name(kAk47, true), "AK-47") == 0);

    // Defindex table has unique entries and every profile appears.
    bool seenProfile[kProfileCount]{};
    for (int i = 0; i < kDefIndexCount; ++i) {
        for (int j = i + 1; j < kDefIndexCount; ++j)
            CHECK(kDefIndexTable[i].defindex != kDefIndexTable[j].defindex);
        if (kDefIndexTable[i].profile >= 0) seenProfile[kDefIndexTable[i].profile] = true;
    }
    for (int p = 0; p < kProfileCount; ++p) CHECK(seenProfile[p]);

    // Real CS2 defindexes.
    CHECK(ProfileForDefIndex(1) == kDeagle);
    CHECK(ProfileForDefIndex(2) == kPistols);
    CHECK(ProfileForDefIndex(4) == kPistols);   // Glock
    CHECK(ProfileForDefIndex(32) == kPistols);  // P2000
    CHECK(ProfileForDefIndex(35) == kShotgun);  // Nova
    CHECK(ProfileForDefIndex(36) == kPistols);  // P250
    CHECK(ProfileForDefIndex(61) == kPistols);  // USP-S
    CHECK(ProfileForDefIndex(63) == kPistols);  // CZ75
    CHECK(ProfileForDefIndex(64) == kR8);
    CHECK(ProfileForDefIndex(7) == kAk47);
    CHECK(ProfileForDefIndex(16) == kM4A4);
    CHECK(ProfileForDefIndex(60) == kM4A1S);
    CHECK(ProfileForDefIndex(9) == kAwp);
    CHECK(ProfileForDefIndex(40) == kSsg08);
    CHECK(ProfileForDefIndex(38) == kScar20);
    CHECK(ProfileForDefIndex(11) == kG3sg1);
    CHECK(ProfileForDefIndex(17) == kMac10);
    CHECK(ProfileForDefIndex(19) == kP90);
    CHECK(ProfileForDefIndex(23) == kMp5sd);
    CHECK(ProfileForDefIndex(24) == kUmp45);
    CHECK(ProfileForDefIndex(26) == kPpbizon);
    CHECK(ProfileForDefIndex(33) == kMp7);
    CHECK(ProfileForDefIndex(34) == kMp9);
    CHECK(ProfileForDefIndex(25) == kShotgun);
    CHECK(ProfileForDefIndex(27) == kShotgun);
    CHECK(ProfileForDefIndex(29) == kShotgun);

    // Shotguns share one profile, snipers and SMGs do not.
    CHECK(ProfileForDefIndex(9) != ProfileForDefIndex(40));
    CHECK(ProfileForDefIndex(33) != ProfileForDefIndex(34));

    // AUG/SG553 intentionally have no profile and must never fall into a rifle.
    CHECK(ProfileForDefIndex(8) == -1);
    CHECK(ProfileForDefIndex(39) == -1);
    // Unknown / invalid defindexes never map to a profile.
    CHECK(ProfileForDefIndex(0) == -1);
    CHECK(ProfileForDefIndex(-5) == -1);
    CHECK(ProfileForDefIndex(999) == -1);

    // Legacy v3 slots 0..13.
    CHECK(MigrateLegacySlot(0) == kPistols);
    CHECK(MigrateLegacySlot(1) == kAk47);
    CHECK(MigrateLegacySlot(5) == kM4A4);
    CHECK(MigrateLegacySlot(10) == kMp9);
    CHECK(MigrateLegacySlot(11) == kShotgun);
    CHECK(MigrateLegacySlot(12) == kDeagle);
    CHECK(MigrateLegacySlot(13) == kR8);
    CHECK(MigrateLegacySlot(14) == -1);
    CHECK(MigrateLegacySlot(-1) == -1);

    std::printf(g_fail ? "weapon_profiles_test: %d FAILED\n" : "weapon_profiles_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
