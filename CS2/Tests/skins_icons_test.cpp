// Verifies every Skins weapon button has a real icon file on disk.
#include <cstdio>
#include <string>

#include "Silenzio/Skins/SkinCatalog.h"

using namespace Silenzio::Skins;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static bool FileNonEmpty(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    long size = 0;
    if (std::fseek(f, 0, SEEK_END) == 0) size = std::ftell(f);
    std::fclose(f);
    return size > 100;
}

int main() {
    std::string root;
#ifdef SILENZIO_SOURCE_DIR
    root = std::string(SILENZIO_SOURCE_DIR) + "/CS2/Resources/weapons/";
#else
    root = "../CS2/Resources/weapons/";
#endif
    const Catalog& cat = Shared();
    CHECK(cat.Loaded());
    if (!cat.Loaded()) {
        std::printf("skins_icons_test: catalog not loaded: %s\n", cat.Error().c_str());
        return 1;
    }
    int checked = 0;
    for (const WeaponInfo& w : cat.Weapons()) {
        CHECK(!w.icon.empty());
        if (w.icon.empty()) continue;
        const std::string path = root + w.icon + ".png";
        CHECK(FileNonEmpty(path));
        if (!FileNonEmpty(path))
            std::printf("missing icon for %s: %s\n", w.key.c_str(), path.c_str());
        ++checked;
    }
    CHECK(checked == kWeaponCount);

    // Weapon 3D models referenced by the catalog exist; CT and T preview
    // character models are both present and are distinct assets.
    std::string resRoot;
#ifdef SILENZIO_SOURCE_DIR
    resRoot = std::string(SILENZIO_SOURCE_DIR) + "/CS2/Resources/";
#else
    resRoot = "../CS2/Resources/";
#endif
    for (const WeaponInfo& w : cat.Weapons()) {
        if (w.model.empty()) continue;
        CHECK(FileNonEmpty(resRoot + w.model));
        if (!FileNonEmpty(resRoot + w.model))
            std::printf("missing weapon model for %s: %s\n", w.key.c_str(), w.model.c_str());
    }
    CHECK(FileNonEmpty(resRoot + "cs2_standard.obj"));
    CHECK(FileNonEmpty(resRoot + "t_character.obj"));
    {
        auto readAll = [](const std::string& path) {
            std::string out;
            FILE* f = std::fopen(path.c_str(), "rb");
            if (!f) return out;
            char buf[4096];
            size_t n = 0;
            while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
            std::fclose(f);
            return out;
        };
        const std::string ct = readAll(resRoot + "cs2_standard.obj");
        const std::string t = readAll(resRoot + "t_character.obj");
        CHECK(!ct.empty() && !t.empty());
        CHECK(ct != t); // switching team switches the actual displayed model
        const std::string ak = cat.WeaponByKey("ak47") ? cat.WeaponByKey("ak47")->model : "";
        CHECK(!ak.empty());
        if (!ak.empty()) CHECK(FileNonEmpty(resRoot + ak));
    }

    std::printf(g_fail ? "skins_icons_test: %d FAILED\n" : "skins_icons_test: all passed (%d icons)\n",
                g_fail ? g_fail : checked);
    return g_fail ? 1 : 0;
}
