// Checks for Config/ConfigManager.h: local library operations, persistence,
// import validation, legacy text, duplicate/rename/delete and active config.
#include <cstdio>
#include <filesystem>
#include <string>
#include "Silenzio/Config/ConfigManager.h"
#include "Silenzio/Gui/Gui.h"

using namespace Silenzio;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "silenzio_config_store_test";
    std::error_code ec;
    fs::remove_all(root, ec);

    std::string err;
    {
        ConfigManager m;
        CHECK(m.Init(root.string()));
        CHECK(m.Entries().empty());
        CHECK(m.ActiveId().empty());

        OverlayConfig a;
        a.aimbotEnabled = true;
        a.aimbotSmooth = 4.5f;
        a.trustedMode = true;
        a.hudLayout[0] = { 0.33f, 0.44f };
        std::string id1;
        CHECK(m.Create("Main", a, &id1, &err));
        CHECK(!id1.empty());
        CHECK(m.Entries().size() == 1);
        CHECK(m.ActiveId() == id1);
        CHECK(m.CodeFor(id1).rfind("SLZ1-", 0) == 0);
        CHECK(m.Find(id1) && m.Find(id1)->name == "Main");

        // Active save updates text + code.
        const std::string codeBefore = m.CodeFor(id1);
        a.aimbotEnabled = false;
        a.aimbotSmooth = 9.f;
        CHECK(m.SaveActive(a, &err));
        const std::string codeAfter = m.CodeFor(id1);
        CHECK(codeBefore != codeAfter);

        // Apply restores the saved values.
        OverlayConfig loaded;
        loaded.aimbotEnabled = true;
        CHECK(m.Apply(id1, loaded, &err));
        CHECK(!loaded.aimbotEnabled);
        CHECK(loaded.aimbotSmooth == 9.f);
        CHECK(loaded.trustedMode);
        CHECK(loaded.hudLayout[0].nx == 0.33f && loaded.hudLayout[0].ny == 0.44f);

        // SaveAsNew with identical settings yields the same share code (name/id excluded).
        std::string id2;
        CHECK(m.Create("Copy of main", loaded, &id2, &err));
        CHECK(id2 != id1);
        CHECK(m.CodeFor(id2) == m.CodeFor(id1));
        CHECK(m.Entries().size() == 2);

        // Duplicate copies raw text under a new name.
        std::string id3;
        CHECK(m.Duplicate(id1, "Dup", &id3, &err));
        CHECK(m.Entries().size() == 3);
        OverlayConfig dupOut;
        CHECK(m.Apply(id3, dupOut, &err));
        CHECK(dupOut.aimbotSmooth == 9.f);
        CHECK(!dupOut.aimbotEnabled);

        // Rename.
        CHECK(m.Rename(id3, "Renamed", &err));
        CHECK(m.Find(id3) && m.Find(id3)->name == "Renamed");

        // Import a valid code.
        OverlayConfig imp;
        imp.aimbotSmooth = 12.25f;
        imp.espBox = true;
        const std::string impCode = EncodeConfigCode(imp);
        std::string id4;
        OverlayConfig impOut;
        CHECK(m.ImportCode(impCode, "Imported", impOut, &id4, &err));
        CHECK(impOut.aimbotSmooth == 12.25f && impOut.espBox);
        CHECK(m.ActiveId() == id4);

        // Import rejects damaged/bad codes with descriptive errors.
        std::string bad = impCode;
        const std::size_t p = bad.size() - 4;
        bad[p] = (bad[p] == 'A') ? 'B' : 'A';
        std::string errChecksum;
        const bool badOk = m.ImportCode(bad, "Bad", impOut, nullptr, &errChecksum);
        CHECK(!badOk);
        CHECK(!errChecksum.empty());
        std::string errPrefix;
        CHECK(!m.ImportCode("XXXX-1234", "Bad", impOut, nullptr, &errPrefix));
        CHECK(!errPrefix.empty());
        CHECK(!m.ImportCode("", "Empty", impOut, nullptr, &errPrefix));
        CHECK(!m.ImportCode("XXXXXXXX", "Empty", impOut, nullptr, &errPrefix));
        CHECK(m.Entries().size() == 4);

        // 8-character deterministic code: same for identical settings, different
        // after a change, and accepted by ImportCode on this library.
        CHECK(m.ShortCodeFor(id1).size() == 8);
        CHECK(m.ShortCodeFor(id1) == m.ShortCodeFor(id2));
        {
            const std::string shortImp = m.ShortCodeFor(id4);
            CHECK(shortImp.size() == 8);
            std::string id5;
            OverlayConfig shortOut;
            CHECK(m.ImportCode(shortImp, "Short import", shortOut, &id5, &err));
            CHECK(id5 != id4);
            CHECK(shortOut.aimbotSmooth == 12.25f && shortOut.espBox);
            CHECK(m.ShortCodeFor(id5) == shortImp);
            CHECK(m.Entries().size() == 5);
        }

        // Apply with corrupted stored text fails cleanly; code fallback or error.
        CHECK(m.CreateFromText("Broken", "not a config", nullptr, &err));
        std::string idBad = m.Entries().back().id;
        if (m.Find(idBad)->name != "Broken") {
            for (const auto& e : m.Entries()) if (e.name == "Broken") idBad = e.id;
        }
        OverlayConfig outBroken;
        std::string errBroken;
        CHECK(!m.Apply(idBad, outBroken, &errBroken));
        CHECK(!errBroken.empty());
        CHECK(m.Delete(idBad, &err));

        // Sanitized names.
        CHECK(ConfigManager::SanitizeName("  a\nb  ") == "a b");
        CHECK(ConfigManager::SanitizeName("   ") == "silenzio");
    }

    // A fresh manager loads the same library from disk and remembers the active entry.
    {
        ConfigManager m;
        CHECK(m.Init(root.string()));
        CHECK(m.Entries().size() == 5);
        const std::string active = m.ActiveId();
        CHECK(!active.empty());
        CHECK(m.Find(active) != nullptr);
        OverlayConfig out;
        CHECK(m.Apply(active, out, &err));
        // HUD layout persists across a full manager restart.
        {
            std::string mainId;
            for (const auto& e : m.Entries())
                if (e.name == "Main") mainId = e.id;
            CHECK(!mainId.empty());
            OverlayConfig mainOut;
            CHECK(m.Apply(mainId, mainOut, &err));
            CHECK(mainOut.hudLayout[0].nx == 0.33f && mainOut.hudLayout[0].ny == 0.44f);
        }
        // Stored code is refreshed and valid for every entry.
        for (const auto& e : m.Entries()) {
            if (e.name == "Broken") continue;
            CHECK(e.code.rfind("SLZ1-", 0) == 0);
            CHECK(e.updatedAt > 0);
        }
        // Delete an entry.
        const std::size_t before = m.Entries().size();
        CHECK(m.Delete(active, &err));
        CHECK(m.Entries().size() == before - 1);
        if (!m.Entries().empty()) CHECK(m.ActiveId() != active);
    }

    // Legacy text import (CreateFromText) produces a valid code.
    {
        ConfigManager m;
        CHECK(m.Init(root.string()));
        OverlayConfig c; c.espEnabled = true; c.aimbotEnabled = true;
        const std::string legacy = "cfgVersion 3\nespEnabled 1\naimw1 1\naimbotEnabled 1\ntriggerMaster 1\n";
        std::string id;
        CHECK(m.CreateFromText("Legacy", legacy, &id, &err));
        CHECK(m.CodeFor(id).rfind("SLZ1-", 0) == 0);
        OverlayConfig out;
        CHECK(m.Apply(id, out, &err));
        CHECK(out.espEnabled && out.aimbotEnabled && out.triggerMaster);
    }

    fs::remove_all(root, ec);
    std::printf(g_fail ? "config_store_test: %d FAILED\n" : "config_store_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
