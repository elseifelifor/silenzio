// Checks Skins/SkinRuntime catalog resolution for gloves: synthetic finishes
// map to real items, an explicit glove model must match the finish family, and
// config selections become glove settings without losing the chosen family.
#include <cstdio>
#include <cstring>

#include "Silenzio/Skins/SkinCatalog.h"
#include "Silenzio/Skins/SkinRuntime.h"

using namespace Silenzio::Skins;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    int def = 0, pk = 0;

    // Synthetic glove finish + matching/auto model.
    CHECK(ResolveCatalogSkin(5027, 950, def, pk));
    CHECK(def == 5030 && pk == 10037); // Sport Pandora's Box
    CHECK(ResolveCatalogSkin(5030, 950, def, pk));
    CHECK(def == 5030 && pk == 10037);
    CHECK(ResolveCatalogSkin(5027, 954, def, pk));
    CHECK(def == 5034 && pk == 10033); // Specialist Crimson Kimono
    CHECK(ResolveCatalogSkin(5035, 965, def, pk));
    CHECK(def == 5035 && pk == 10057); // Hydra Emerald

    // Explicit model from another family must be rejected, not silently applied.
    CHECK(!ResolveCatalogSkin(5034, 950, def, pk));
    CHECK(!ResolveCatalogSkin(5031, 965, def, pk));
    CHECK(!ResolveCatalogSkin(5030, 999, def, pk));

    // Real glove paint kits go through the same family check.
    CHECK(ResolveCatalogSkin(5030, 10037, def, pk));
    CHECK(def == 5030 && pk == 10037);
    CHECK(ResolveCatalogSkin(5027, 10037, def, pk));
    CHECK(def == 5030 && pk == 10037);
    CHECK(!ResolveCatalogSkin(5034, 10037, def, pk));

    // Normal weapons still pass through unchanged.
    CHECK(ResolveCatalogSkin(7, 180, def, pk));
    CHECK(def == 7 && pk == 180);

    // Catalog selections place the glove finish in the dedicated field and keep
    // the finish id intact so the runtime can resolve its family.
    const Catalog& cat = Shared();
    CHECK(cat.Loaded());
    if (cat.Loaded()) {
        const WeaponInfo* gloves = cat.WeaponByKey("gloves");
        CHECK(gloves != nullptr && gloves->id == 35);
        if (gloves) {
            int sel[kWeaponCount]{};
            sel[gloves->id] = 954;
            Settings s = BuildSettingsFromCatalogSelections(sel, kWeaponCount, true, 0.2f, 321);
            CHECK(s.enabled);
            CHECK(s.glovePaintKit == 954);
            CHECK(GloveTypeForSynthetic(s.glovePaintKit) == 5034);
            CHECK(s.gloveSeed == 321);
            CHECK(s.weapons.empty());
        }
    }

    std::printf(g_fail ? "skins_gloves_test: %d FAILED\n" : "skins_gloves_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
