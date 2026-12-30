// Checks for Config/WeaponProfiles.h: stable ids, defindex table and legacy slot migration.
#include <cstdio>
#include <cstring>
#include "Silenzio/Config/WeaponProfiles.h"
#include "Silenzio/Combat/MeleeBot.h"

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
    for (int p = 0; p < kProfileCount; ++p)
        if (IsSelectableProfile(p)) CHECK(seenProfile[p]);
    CHECK(IsSelectableProfile(kPistols));
    CHECK(!IsSelectableProfile(kShotgun));

    // Display groups are ordered as specified and every selectable profile has
    // a unique non-empty icon.
    CHECK(kGrpPistols < kGrpSmgs && kGrpSmgs < kGrpMachineGuns &&
          kGrpMachineGuns < kGrpRifles && kGrpRifles < kGrpSnipers &&
          kGrpSnipers < kGrpShotguns);
    CHECK(std::strcmp(GroupName(kGrpRifles, true), "Винтовки") == 0);
    for (int p = 0; p < kProfileCount; ++p) {
        if (!IsSelectableProfile(p)) continue;
        CHECK(Icon(p) && Icon(p)[0]);
        CHECK(GroupOf(p) >= 0 && GroupOf(p) < kGrpCount);
        for (int q = p + 1; q < kProfileCount; ++q) {
            if (!IsSelectableProfile(q)) continue;
            CHECK(std::strcmp(Icon(p), Icon(q)) != 0);
        }
    }

    // Horizontal selector: every selectable profile appears exactly once, the
    // reference categories use representative icons, and R8 precedes Deagle.
    CHECK(kSelectorCount == 10);
    CHECK(kSelector[0].iconProfile == kPistols);
    CHECK(kSelector[1].primaryProfile == kR8);
    CHECK(kSelector[2].primaryProfile == kDeagle);
    CHECK(kSelector[3].iconProfile == kMac10);
    CHECK(kSelector[4].iconProfile == kMag7);
    CHECK(kSelector[5].iconProfile == kAk47);
    CHECK(kSelector[6].iconProfile == kSsg08);
    CHECK(kSelector[7].iconProfile == kScar20);
    CHECK(kSelector[8].iconProfile == kAwp);
    CHECK(kSelector[9].iconProfile == kM249);
    CHECK(SelectorIndexOfProfile(kR8) >= 0 &&
          SelectorIndexOfProfile(kR8) < SelectorIndexOfProfile(kDeagle));
    {
        int seenSel[kProfileCount]{};
        for (int i = 0; i < kSelectorCount; ++i) {
            const SelectorEntry& e = kSelector[i];
            CHECK(e.tooltipRU && e.tooltipRU[0]);
            CHECK(e.tooltipEN && e.tooltipEN[0]);
            CHECK(IsSelectableProfile(e.iconProfile));
            CHECK(IsSelectableProfile(e.primaryProfile));
            CHECK(SelectorEntryContains(e, e.primaryProfile));
            CHECK(e.profileCount >= 1 && e.profileCount <= 8);
            CHECK(SelectorEntryIsCategory(e) == (e.profileCount > 1));
            for (int j = 0; j < e.profileCount; ++j) {
                const int pid = e.profiles[j];
                CHECK(IsSelectableProfile(pid));
                CHECK(pid >= 0 && pid < kProfileCount);
                if (pid >= 0 && pid < kProfileCount) {
                    CHECK(seenSel[pid] == 0);
                    ++seenSel[pid];
                }
            }
        }
        for (int p = 0; p < kProfileCount; ++p) {
            if (IsSelectableProfile(p)) CHECK(seenSel[p] == 1);
            else CHECK(seenSel[p] == 0);
        }
    }
    CHECK(std::strcmp(kSelector[6].tooltipEN, "Scout") == 0);
    CHECK(SelectorEntryContains(kSelector[3], kMac10) &&
          SelectorEntryContains(kSelector[3], kP90));
    CHECK(SelectorEntryContains(kSelector[4], kSawedOff));
    CHECK(SelectorEntryContains(kSelector[5], kM4A1S));
    CHECK(SelectorEntryContains(kSelector[7], kG3sg1));
    CHECK(SelectorEntryContains(kSelector[9], kNegev));

    // Real CS2 defindexes.
    CHECK(ProfileForDefIndex(1) == kDeagle);
    CHECK(ProfileForDefIndex(64) == kR8);
    // Generic pistols have their own profile; Deagle / R8 stay separate.
    CHECK(ProfileForDefIndex(2) == kPistols);
    CHECK(ProfileForDefIndex(4) == kPistols);   // Glock
    CHECK(ProfileForDefIndex(32) == kPistols);  // P2000
    CHECK(ProfileForDefIndex(36) == kPistols);  // P250
    CHECK(ProfileForDefIndex(61) == kPistols);  // USP-S
    CHECK(ProfileForDefIndex(63) == kPistols);  // CZ75
    // Shotguns each have their own profile now.
    CHECK(ProfileForDefIndex(35) == kNova);
    CHECK(ProfileForDefIndex(25) == kXm1014);
    CHECK(ProfileForDefIndex(27) == kMag7);
    CHECK(ProfileForDefIndex(29) == kSawedOff);
    CHECK(ProfileForDefIndex(35) != ProfileForDefIndex(25));
    CHECK(ProfileForDefIndex(27) != ProfileForDefIndex(29));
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

    // Snipers and SMGs have individual profiles.
    CHECK(ProfileForDefIndex(9) != ProfileForDefIndex(40));
    CHECK(ProfileForDefIndex(33) != ProfileForDefIndex(34));

    // Legacy / hidden selections sanitize to visible profiles.
    CHECK(SanitizeSelectedProfile(kShotgun) == kNova);
    CHECK(SanitizeSelectedProfile(kPistols) == kPistols);
    CHECK(GroupOf(kPistols) == kGrpPistols && GroupOf(kDeagle) == kGrpPistols && GroupOf(kR8) == kGrpPistols);
    CHECK(SanitizeSelectedProfile(kAk47) == kAk47);

    // AUG/SG553 intentionally have no profile and must never fall into a rifle.
    CHECK(ProfileForDefIndex(8) == -1);
    CHECK(ProfileForDefIndex(39) == -1);
    // Unknown / invalid defindexes never map to a profile.
    CHECK(ProfileForDefIndex(0) == -1);
    CHECK(ProfileForDefIndex(-5) == -1);
    CHECK(ProfileForDefIndex(999) == -1);

    // Aimbot exclusion: default CT/T knives and every knife-skin defindex.
    CHECK(Silenzio::Melee::IsKnifeDef(42));
    CHECK(Silenzio::Melee::IsKnifeDef(59));
    CHECK(Silenzio::Melee::IsKnifeDef(500));
    CHECK(Silenzio::Melee::IsKnifeDef(526));
    CHECK(!Silenzio::Melee::IsKnifeDef(7));
    CHECK(!Silenzio::Melee::IsKnifeDef(31));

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
