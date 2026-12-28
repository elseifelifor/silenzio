// Checks for Studio/FeatureCatalog: every feature page is described for the
// list, both localizations, a valid actor and sane camera/loop values.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "Silenzio/Studio/FeatureCatalog.h"

using namespace Silenzio::Studio;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    CHECK(FeatureCount() == static_cast<int>(FeatureIdCount));
    CHECK(FeatureCount() >= 14);
    CHECK(Features() != nullptr);

    for (int i = 0; i < FeatureCount(); ++i) {
        const FeatureInfo* f = FeatureAt(i);
        CHECK(f != nullptr);
        if (!f) continue;
        CHECK(static_cast<int>(f->id) == i);
        CHECK(f->group >= GroupCombat && f->group < GroupCount);
        CHECK(f->titleRU && f->titleRU[0]);
        CHECK(f->titleEN && f->titleEN[0]);
        CHECK(f->descRU && f->descRU[0]);
        CHECK(f->descEN && f->descEN[0]);
        CHECK(f->actor >= ActorObj && f->actor <= ActorMannequinT);
        CHECK(std::isfinite(f->camYaw) && std::isfinite(f->camPitch));
        CHECK(f->camDist >= 2.f && f->camDist <= 12.f);
        CHECK(f->camTargetY > 0.f && f->camTargetY < 2.f);
        CHECK(f->loopSeconds >= 0.5f && f->loopSeconds <= 10.f);
        CHECK(Feature(f->id).id == f->id);
        for (int j = i + 1; j < FeatureCount(); ++j) {
            const FeatureInfo* o = FeatureAt(j);
            CHECK(o && std::strcmp(f->titleEN, o->titleEN) != 0);
        }
    }
    CHECK(FeatureAt(-1) == nullptr);
    CHECK(FeatureAt(FeatureCount()) == nullptr);

    // Mandatory flagship pages exist with their master toggles.
    CHECK(Feature(FeatureAim).enabled != nullptr);
    CHECK(Feature(FeatureSoundEsp).enabled != nullptr);
    CHECK(Feature(FeatureGrenade).enabled != nullptr);
    CHECK(Feature(FeatureEsp).enabled != nullptr);
    CHECK(Feature(FeatureChams).enabled != nullptr);

    // Every group has a non-empty localized name.
    for (int g = 0; g < GroupCount; ++g) {
        CHECK(GroupNameRU(static_cast<FeatureGroup>(g))[0] != '\0');
        CHECK(GroupNameEN(static_cast<FeatureGroup>(g))[0] != '\0');
    }

    std::printf(g_fail ? "studio_catalog_test: %d FAILED\n" : "studio_catalog_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
