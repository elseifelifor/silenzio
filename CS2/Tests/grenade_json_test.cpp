// Checks for GrenadeData.h (the JSON reader). No game, no Windows.
//   g++ -std=c++17 -Wall -Wextra -I../Include/Silenzio/Misc grenade_json_test.cpp -o grenade_json_test && ./grenade_json_test
#include <cstdio>
#include "GrenadeData.h"

using namespace Silenzio::GrenadeHelper;

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

int main() {
    // Normal document, with unknown keys of every JSON type, including `true`, `null`
    // and braces inside strings (the old parser looped forever on `true`).
    const char* good = R"({
      "version": 3, "note": "has { and ] inside", "enabled": true, "none": null,
      "maps": [
        { "map": "De_Mirage", "extra": {"a":[1,2,{"b":false}]},
          "spots": [
            { "x": 100.5, "y": -200, "z": 12e0, "name": "A ramp", "flag": true,
              "aim_points": [
                { "label": "Smoke CT", "type": "smoke", "pitch": -42.5, "yaw": 91, "throw_type": "jump", "x": null },
                { "label": "Molly",    "type": "molotov", "pitch": -10, "yaw": 3 }
              ] },
            { "x": 1, "y": 2, "z": 3, "aim_points": [] }
          ] },
        { "map": "de_inferno", "spots": [] }
      ]
    })";
    std::vector<MapSpots> maps;
    CHECK(ParseDocument(good, maps));
    CHECK(maps.size() == 2);
    if (maps.size() == 2) {
        CHECK(maps[0].map == "de_mirage");                 // lower-cased
        CHECK(maps[0].spots.size() == 2);
        CHECK(maps[0].spots[0].x == 100.5f && maps[0].spots[0].y == -200.f && maps[0].spots[0].z == 12.f);
        CHECK(maps[0].spots[0].aims.size() == 2);
        CHECK(maps[0].spots[0].aims[0].label == "Smoke CT");
        CHECK(maps[0].spots[0].aims[0].type == Type::Smoke);
        CHECK(maps[0].spots[0].aims[0].pitch == -42.5f && maps[0].spots[0].aims[0].yaw == 91.f);
        CHECK(maps[0].spots[0].aims[0].throwType == "jump");
        CHECK(maps[0].spots[0].aims[1].type == Type::Molotov);
        CHECK(maps[1].map == "de_inferno" && maps[1].spots.empty());
    }

    // Malformed input must fail (and terminate), leaving the output untouched.
    const char* bad[] = {
        "", "{", "[]", R"({"maps": [ {"map": "x", "spots": [ {"x": } ] } ]})",
        R"({"maps": [ {"map": "unterminated)", R"({"maps": [ {"map": "x", "spots": [)",
        R"({"maps": tru})", R"({"maps": [ {"map": 5} ]})",
        R"({"a": [[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]})",
    };
    for (const char* b : bad) {
        std::vector<MapSpots> out(1);
        size_t at = 123;
        const bool ok = ParseDocument(b, out, &at);        // must return (no hang) either way
        if (!ok) CHECK(out.size() == 1);                   // untouched on failure
    }
    CHECK(!ParseDocument("", maps));
    CHECK(!ParseDocument(R"({"maps": [ {"map": "x", "spots": [ {"x": } ] } ]})", maps));
    CHECK(!ParseDocument(R"({"maps": tru})", maps));

    std::printf(g_fail ? "grenade_json_test: %d FAILED\n" : "grenade_json_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
