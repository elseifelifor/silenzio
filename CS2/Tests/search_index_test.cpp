// Checks for Gui/SearchIndex.h: normalization, RU/EN matching, typo tolerance and routing.
#include <cstdio>
#include <cstring>
#include "Silenzio/Gui/SearchIndex.h"

using namespace Silenzio::Search;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static const Entry* Top(const char* q) {
    auto r = Query(q, 5);
    if (r.empty()) return nullptr;
    return &kEntries[r[0].entry];
}

int main() {
    // Normalization: case, ё/е, whitespace, punctuation.
    CHECK(detail::Normalize("  ЁЖИК   Ёлка  ") == detail::Normalize("ежик елка"));
    CHECK(detail::Normalize("AK-47") == "ak 47");
    CHECK(detail::Normalize("Прицел") == "прицел");
    CHECK(detail::Normalize("") == "");

    // Required routing cases.
    const Entry* sticky = Top("липкий");
    CHECK(sticky != nullptr);
    if (sticky) {
        CHECK(std::strcmp(sticky->id, "trig_sticky") == 0);
        CHECK(sticky->tab == 0);
    }
    const Entry* stickyEn = Top("sticky");
    CHECK(stickyEn && std::strcmp(stickyEn->id, "trig_sticky") == 0);

    for (const char* q : { "прицел", "crosshair", "хитмаркер", "hitmarker" }) {
        auto r = Query(q, 8);
        bool found = false;
        for (const auto& x : r) {
            const Entry& e = kEntries[x.entry];
            if ((std::strcmp(e.id, "world_crosshair") == 0 || std::strcmp(e.id, "world_hitmarker") == 0) &&
                e.tab == 1 && e.subTab == 3)
                found = true;
        }
        CHECK(found);
    }
    // Crosshair and hitmarker must not route to HUD anymore.
    for (const auto& x : Query("прицел", 12)) {
        const Entry& e = kEntries[x.entry];
        CHECK(!(e.subTab == 4));
    }

    // Typo tolerance: one missing/swapped char.
    const Entry* typo = Top("тригер"); // триггер with one missing letter
    CHECK(typo != nullptr);
    if (typo) CHECK(std::strstr(typo->id, "trig") != nullptr);
    const Entry* typoEn = Top("aimbott");
    CHECK(typoEn != nullptr);

    // English and Russian both resolve to the same section.
    const Entry* spectRu = Top("наблюдатели");
    const Entry* spectEn = Top("spectators");
    CHECK(spectRu && spectEn);
    if (spectRu && spectEn) {
        CHECK(std::strcmp(spectRu->id, "hud_spectators") == 0);
        CHECK(std::strcmp(spectEn->id, "hud_spectators") == 0);
        CHECK(spectRu->tab == 1 && spectRu->subTab == 4);
    }
    const Entry* bomb = Top("таймер бомбы");
    CHECK(bomb && std::strcmp(bomb->id, "hud_bomb") == 0 && bomb->subTab == 4);

    // Configs / Recoil / Misc / Settings entries exist and route correctly.
    CHECK(Top("конфиги") && Top("конфиги")->tab == 4);
    CHECK(Top("импорт") && Top("импорт")->tab == 4);
    CHECK(Top("отдача") && Top("отдача")->tab == 2);
    CHECK(Top("банихоп") && Top("банихоп")->tab == 3);
    CHECK(Top("trusted mode") && Top("trusted mode")->tab == 5);
    CHECK(Top("масштаб") && Top("масштаб")->tab == 5);

    // Empty / nonsense queries return nothing.
    CHECK(Query("", 5).empty());
    CHECK(Query("   ", 5).empty());
    CHECK(Query("zzzzqqqq", 5).empty());

    // Every entry has valid routing and non-empty strings; ids are unique.
    for (int i = 0; i < kEntryCount; ++i) {
        const Entry& e = kEntries[i];
        CHECK(e.tab >= 0 && e.tab <= 5);
        CHECK(e.subTab >= -1 && e.subTab <= 4);
        if (e.tab != 1) CHECK(e.subTab == -1);
        CHECK(e.id && e.id[0] && e.titleRU && e.titleEN);
        CHECK(EntryById(e.id) == &e);
        for (int j = i + 1; j < kEntryCount; ++j)
            CHECK(std::strcmp(e.id, kEntries[j].id) != 0);
    }

    // Results are sorted by descending score.
    auto res = Query("оружие", 10);
    for (std::size_t i = 1; i < res.size(); ++i)
        CHECK(res[i - 1].score >= res[i].score);

    std::printf(g_fail ? "search_index_test: %d FAILED\n" : "search_index_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
