// Silenzio - Skins/SkinRuntime.cpp : real CS2 skin changer runtime (C++17).
//
// Adapted from the reference project (Keydak/cs2-external-esp) Skins.cpp:
//   * economics attributes: paint kit = 6, pattern seed = 7, wear = 8
//   * m_iItemIDHigh = 0xFFFFFFFF + m_iAccountID claim
//   * attach/detach of an external CUtlVector attribute buffer
//   * main-thread Rebuild: clearMaterials -> updateWeaponSkin -> viewmodel
//   * gloves (m_EconGloves, reapply, removal patch, preload flag)
//   * knives (OnSubclassIDChanged + SetModel + HUD model fix)
//   * optional agent model via SetModel
// All format calls are C++17 stdout/snprintf/stringstream (no std::format).

#include "Silenzio/Skins/SkinRuntime.h"

#include "Silenzio/Config/BuildOffsets.h"
#include "Silenzio/Skins/SkinGameThread.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <set>
#include <sstream>
#include <thread>
#include <utility>

namespace Silenzio {
namespace Skins {

using namespace std::chrono_literals;

namespace {

constexpr uint32_t INVALID_ITEM_ID = 0xFFFFFFFFu;
constexpr int QUALITY_UNUSUAL = 3;

constexpr auto RETRY_DELAY = 2s;
constexpr int MAX_ATTEMPTS = 5;
constexpr size_t MAX_REBUILDS = 32;
constexpr size_t CODE_SIZE = 0x2000;
constexpr auto AGENT_SPAWN_WINDOW = 3s;
constexpr auto KNIFE_REBUILD_DELAY = 500ms;
constexpr auto KNIFE_CHANGE_WINDOW = 3s;

// CEconItemAttribute
struct EconItemAttribute {
    uintptr_t vtable;
    uintptr_t owner;
    uint8_t pad_10[0x20];
    uint16_t definition_index;      // 0x30
    uint8_t pad_32[2];
    float value;                    // 0x34
    float initial_value;            // 0x38
    int32_t refundable_currency;    // 0x3C
    bool set_bonus;                 // 0x40
    uint8_t pad_41[7];
};
static_assert(sizeof(EconItemAttribute) == 0x48, "CEconItemAttribute layout");

enum Attribute : uint16_t {
    PAINT_KIT = 6,
    PATTERN_SEED = 7,
    WEAR = 8,
};
constexpr int ATTRIBUTE_COUNT = 3;

// CAttributeList::m_Attributes, a CUtlVector
struct AttributeVector {
    int32_t size;
    int32_t pad;
    uintptr_t memory;
    int32_t allocated;
    uint32_t flags;
};
static_assert(sizeof(AttributeVector) == 0x18, "CUtlVector layout");

// Marks memory as owned by someone else so the game never frees it.
constexpr uint32_t EXTERNAL_BUFFER = 0x40000000;

template <typename T>
T ReadValue(const Memory::Process& p, uintptr_t address) {
    T value{};
    if (!address) return value;
    p.Read(address, &value, sizeof(value));
    return value;
}

template <typename T>
bool WriteValue(const Memory::Process& p, uintptr_t address, const T& value) {
    return address && p.Write(address, &value, sizeof(value));
}

bool PlausiblePtr(uintptr_t p) {
    return p >= 0x10000 && p < 0x00007FFFFFFFFFFFull && (p & 7) == 0;
}

float ClampWear(float wear) {
    if (!std::isfinite(wear)) return 0.15f;
    if (wear < 0.0f) return 0.0f;
    if (wear > 1.0f) return 1.0f;
    return wear;
}

int ClampSeed(int seed) {
    if (seed < 0) return 0;
    if (seed > 1000) return 1000;
    return seed;
}

bool SameSkin(const ItemSkin& a, const ItemSkin& b) {
    return a.paintKit == b.paintKit && a.seed == b.seed && a.wear == b.wear;
}

uintptr_t AttributeVectorOf(uintptr_t item) {
    return item + so::m_AttributeList + so::m_Attributes;
}

void ClaimItem(const Memory::Process& p, uintptr_t item, uint32_t account_id) {
    if (ReadValue<uint32_t>(p, item + so::m_iItemIDHigh) != INVALID_ITEM_ID)
        WriteValue<uint32_t>(p, item + so::m_iItemIDHigh, INVALID_ITEM_ID);
    if (account_id && ReadValue<uint32_t>(p, item + so::m_iAccountID) != account_id)
        WriteValue<uint32_t>(p, item + so::m_iAccountID, account_id);
}

constexpr int KNIFE_DEFAULT_CT = 42;
constexpr int KNIFE_DEFAULT_T = 59;

const char* KnifeModelName(int index) {
    switch (index) {
    case KNIFE_DEFAULT_CT: return "knife_default_ct";
    case KNIFE_DEFAULT_T:  return "knife_default_t";
    case 500: return "knife_bayonet";
    case 503: return "knife_css";
    case 505: return "knife_flip";
    case 506: return "knife_gut";
    case 507: return "knife_karambit";
    case 508: return "knife_m9";
    case 509: return "knife_tactical";
    case 512: return "knife_falchion";
    case 514: return "knife_bowie";
    case 515: return "knife_butterfly";
    case 516: return "knife_push";
    case 517: return "knife_cord";
    case 518: return "knife_canis";
    case 519: return "knife_ursus";
    case 520: return "knife_navaja";
    case 521: return "knife_outdoor";
    case 522: return "knife_stiletto";
    case 523: return "knife_talon";
    case 525: return "knife_skeleton";
    case 526: return "knife_kukri";
    default: return nullptr;
    }
}

bool IsKnifeDefIndex(int index) {
    return KnifeModelName(index) != nullptr;
}

bool IsGloveDefIndex(int index) {
    return index == 4725 || (index >= 5027 && index <= 5035);
}

std::string KnifeModel(int index) {
    const char* name = KnifeModelName(index);
    if (!name) return std::string();
    char buffer[160]{};
    std::snprintf(buffer, sizeof(buffer), "weapons/models/knife/%s/weapon_%s.vmdl", name, name);
    return std::string(buffer);
}

// CUtlStringToken: MurmurHash2 of the lower-case string.
uint32_t StringToken(const std::string& text) {
    constexpr uint32_t seed = 0x31415926;
    constexpr uint32_t m = 0x5BD1E995;

    uint32_t length = static_cast<uint32_t>(text.size());
    uint32_t h = seed ^ length;
    size_t i = 0;

    auto byte = [&](size_t at) {
        return static_cast<uint32_t>(std::tolower(static_cast<unsigned char>(text[at])));
    };

    for (; length >= 4; i += 4, length -= 4) {
        uint32_t k = byte(i) | (byte(i + 1) << 8) | (byte(i + 2) << 16) | (byte(i + 3) << 24);
        k *= m;
        k ^= k >> 24;
        k *= m;
        h *= m;
        h ^= k;
    }

    switch (length) {
    case 3: h ^= byte(i + 2) << 16; [[fallthrough]];
    case 2: h ^= byte(i + 1) << 8;  [[fallthrough]];
    case 1: h ^= byte(i); h *= m;
    default: break;
    }

    h ^= h >> 13;
    h *= m;
    h ^= h >> 15;
    return h;
}

// ---------------------------------------------------------------------------
// Synthetic catalog id -> real CS2 paint kit / definition index.
// Values extracted from items_game.txt + csgo_english.txt.
// Knife finish paint kits are chosen for the canonical Bayonet (def 500, the
// catalog's knife defindex); generic old-knife ids apply to other models too.
// ---------------------------------------------------------------------------
const RuntimeMappingEntry kMapping[] = {
    // Knives (catalog "knife" def 500) -> Bayonet (500) + real knife paint kit
    { 900, 500, 418, "Doppler" },          // am_doppler_phase1
    { 901, 500, 38,  "Fade" },             // aa_fade
    { 902, 500, 409, "Tiger Tooth" },      // an_tiger_orange
    { 903, 500, 413, "Marble Fade" },      // am_marble_fade
    { 904, 500, 12,  "Crimson Web" },      // hy_webs
    { 905, 500, 59,  "Slaughter" },        // am_zebra
    { 906, 500, 44,  "Case Hardened" },    // aq_oiled
    { 907, 500, 42,  "Blue Steel" },       // aq_blued
    { 908, 500, 40,  "Night" },            // so_night
    { 909, 500, 98,  "Ultraviolet" },      // so_purple
    { 910, 500, 0,   "Vanilla" },          // no paint kit (default blade)
    { 911, 500, 414, "Rust Coat" },        // aq_steel_knife
    { 912, 500, 558, "Lore" },             // cu_bayonet_lore
    { 913, 500, 573, "Autotronic" },       // gs_bayonet_autotronic
    { 914, 500, 580, "Freehand" },         // am_marked_up
    { 915, 500, 569, "Gamma Doppler" },    // am_gamma_doppler_phase1
    { 916, 500, 578, "Bright Water" },     // hy_ocean_knife
    { 917, 500, 410, "Damascus Steel" },   // aq_damascus
    { 918, 500, 563, "Black Laminate" },   // cu_bayonet_stonewash
    { 919, 500, 77,  "Boreal Forest" },    // hy_forest_boreal

    // Gloves: Sport 5030, Specialist 5034, Driver/slick 5031,
    // Moto/motorcycle 5033, Hand Wraps 5032, Hydra 5035
    { 950, 5030, 10037, "Sport Gloves | Pandora's Box" },
    { 951, 5030, 10048, "Sport Gloves | Vice" },
    { 952, 5030, 10045, "Sport Gloves | Amphibious" },
    { 953, 5030, 10038, "Sport Gloves | Hedge Maze" },
    { 954, 5034, 10033, "Specialist Gloves | Crimson Kimono" },
    { 955, 5034, 10034, "Specialist Gloves | Emerald Web" },
    { 956, 5034, 10063, "Specialist Gloves | Fade" },
    { 957, 5031, 10041, "Driver Gloves | King Snake" },
    { 958, 5031, 10016, "Driver Gloves | Crimson Weave" },
    { 959, 5031, 10042, "Driver Gloves | Imperial Plaid" },
    { 960, 5033, 10026, "Moto Gloves | Spearmint" },
    { 961, 5033, 10049, "Moto Gloves | POW!" },
    { 962, 5033, 10078, "Moto Gloves | Smoke Out" },
    { 963, 5032, 10053, "Hand Wraps | Cobalt Skulls" },
    { 964, 5032, 10021, "Hand Wraps | Slaughter" },
    { 965, 5035, 10057, "Hydra Gloves | Emerald" },

    // Zeus x27 (def 31)
    { 970, 31, 0,    "Zeus x27" },              // default look, no paint kit
    { 971, 31, 1172, "Zeus x27 | Olympus" },    // zeus_thunder_god
    { 972, 31, 292,  "Zeus x27 | Dragon Snore" }, // cu_overpass_dragon_zeus
};

constexpr size_t kMappingCount = sizeof(kMapping) / sizeof(kMapping[0]);

const KnifeTypeInfo kKnifeTypes[] = {
    { 500, "bayonet",   "Bayonet",        "Штык-нож" },
    { 503, "classic",   "Classic Knife",  "Классический нож" },
    { 505, "flip",      "Flip Knife",     "Flip-нож" },
    { 506, "gut",       "Gut Knife",      "Нож Gut" },
    { 507, "karambit",  "Karambit",       "Керамбит" },
    { 508, "m9",        "M9 Bayonet",     "M9 Bayonet" },
    { 509, "huntsman",  "Huntsman Knife", "Нож охотника" },
    { 512, "falchion",  "Falchion Knife", "Фальшион" },
    { 514, "bowie",     "Bowie Knife",    "Нож Bowie" },
    { 515, "butterfly", "Butterfly Knife","Нож-бабочка" },
    { 516, "daggers",   "Shadow Daggers", "Кинжалы Shadow" },
    { 517, "paracord",  "Paracord Knife", "Паракорд" },
    { 518, "survival",  "Survival Knife", "Нож выживания" },
    { 519, "ursus",     "Ursus Knife",    "Нож Ursus" },
    { 520, "navaja",    "Navaja Knife",   "Нож Navaja" },
    { 521, "nomad",     "Nomad Knife",    "Нож Nomad" },
    { 522, "stiletto",  "Stiletto Knife", "Стилетто" },
    { 523, "talon",     "Talon Knife",    "Нож Talon" },
    { 525, "skeleton",  "Skeleton Knife", "Скелетный нож" },
    { 526, "kukri",     "Kukri Knife",    "Кукри" },
};
constexpr size_t kKnifeTypeCount = sizeof(kKnifeTypes) / sizeof(kKnifeTypes[0]);

const GloveTypeInfo kGloveTypes[] = {
    { 5030, "sport",      "Sport Gloves",       "Спортивные перчатки" },
    { 5034, "specialist", "Specialist Gloves",  "Перчатки специалиста" },
    { 5031, "driver",     "Driver Gloves",      "Перчатки водителя" },
    { 5033, "moto",       "Moto Gloves",        "Мото-перчатки" },
    { 5032, "handwrap",   "Hand Wraps",         "Обмотки рук" },
    { 5035, "hydra",      "Hydra Gloves",       "Перчатки Hydra" },
};
constexpr size_t kGloveTypeCount = sizeof(kGloveTypes) / sizeof(kGloveTypes[0]);

bool LookupSynthetic(int syntheticId, RuntimeMappingEntry& out) {
    for (const auto& e : kMapping) {
        if (e.syntheticId == syntheticId) { out = e; return true; }
    }
    return false;
}

bool LookupGloveEntry(int syntheticOrReal, RuntimeMappingEntry& out) {
    for (const auto& e : kMapping) {
        if (e.syntheticId < 950 || e.syntheticId > 965) continue;
        if (e.syntheticId == syntheticOrReal ||
            (syntheticOrReal > 0 && e.paintKit == syntheticOrReal)) {
            out = e;
            return true;
        }
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// Mapping / settings helpers
// ---------------------------------------------------------------------------

const RuntimeMappingEntry* RuntimeMappingTable(size_t* count) {
    if (count) *count = kMappingCount;
    return kMapping;
}

bool LookupRuntimeMapping(int syntheticId, RuntimeMappingEntry& out) {
    if (syntheticId <= 0) return false;
    if (LookupSynthetic(syntheticId, out)) return true;
    for (const auto& e : kMapping) {
        if (e.paintKit > 0 && e.paintKit == syntheticId) { out = e; return true; }
    }
    return false;
}

const KnifeTypeInfo* KnifeTypes(size_t* count) {
    if (count) *count = kKnifeTypeCount;
    return kKnifeTypes;
}

const GloveTypeInfo* GloveTypes(size_t* count) {
    if (count) *count = kGloveTypeCount;
    return kGloveTypes;
}

const char* KnifeModelNameByDefIndex(int index) {
    return KnifeModelName(index);
}

bool ResolveCatalogSkin(int defIndex, int paintKit, int& realDefIndex, int& realPaintKit) {
    realDefIndex = 0;
    realPaintKit = 0;
    if (paintKit <= 0) return false;

    if (defIndex <= 0) {
        RuntimeMappingEntry e;
        if ((paintKit >= 900 && paintKit <= 919) ||
            (paintKit >= 950 && paintKit <= 965) ||
            (paintKit >= 970 && paintKit <= 972)) {
            if (!LookupSynthetic(paintKit, e)) return false;
            realDefIndex = e.defIndex;
            realPaintKit = e.paintKit;
            return true;
        }
        return false;
    }

    // Zeus x27
    if (defIndex == 31) {
        RuntimeMappingEntry e;
        if (paintKit >= 970 && paintKit <= 972 && LookupSynthetic(paintKit, e)) {
            realDefIndex = e.defIndex;
            realPaintKit = e.paintKit;
            return true;
        }
        realDefIndex = 31;
        realPaintKit = paintKit;
        return true;
    }

    // Knives: catalog synthetic ids or already-real knife paint kits. An explicit
    // knife model defindex is preserved (the selector chooses the model first).
    if (defIndex == 500 || IsKnifeDefIndex(defIndex)) {
        RuntimeMappingEntry e;
        if (paintKit >= 900 && paintKit <= 919 && LookupSynthetic(paintKit, e)) {
            realDefIndex = defIndex;
            realPaintKit = e.paintKit;
            return true;
        }
        realDefIndex = defIndex;
        realPaintKit = paintKit;
        return true;
    }

    // Gloves: synthetic catalog id (950..965) or a real glove paint kit
    // (100xx). A glove finish only renders on its own family model, so an
    // explicit model defindex must match the finish's family; a mismatch is
    // rejected instead of writing a paint kit the model cannot resolve.
    if (defIndex == 5027 || IsGloveDefIndex(defIndex)) {
        const bool synthetic = (paintKit >= 950 && paintKit <= 965);
        RuntimeMappingEntry e;
        if (LookupGloveEntry(paintKit, e)) {
            if (IsGloveDefIndex(defIndex) && defIndex != 5027 && defIndex != e.defIndex)
                return false; // finish belongs to another glove family
            realDefIndex = (synthetic || defIndex == 5027) ? e.defIndex : defIndex;
            realPaintKit = synthetic ? e.paintKit : paintKit;
            return true;
        }
        if (synthetic) return false; // unknown synthetic id
        if (paintKit >= 10000) {
            realDefIndex = (defIndex == 5027) ? 5030 : defIndex;
            realPaintKit = paintKit;
            return true;
        }
        return false;
    }

    // Normal weapons: catalog paint kits are already real.
    realDefIndex = defIndex;
    realPaintKit = paintKit;
    return true;
}

Settings BuildSettingsFromCatalogSelections(const int* selections,
                                            int count,
                                            bool enabled,
                                            float wear,
                                            int seed) {
    Settings s;
    s.enabled = enabled;
    if (!selections || count <= 0) return s;

    const Catalog& cat = Shared();
    const int limit = std::min(count, kWeaponCount);
    for (int id = 0; id < limit; ++id) {
        const int pk = selections[id];
        if (pk <= 0) continue;
        const WeaponInfo* w = cat.WeaponById(id);
        if (!w) continue;
        if (!cat.IsValidSelection(w->id, pk)) continue;

        if (w->id == 34) { // knife
            s.knifePaintKit = pk;
            s.knifeWear = wear;
            s.knifeSeed = seed;
        } else if (w->id == 35) { // gloves
            s.glovePaintKit = pk;
            s.gloveWear = wear;
            s.gloveSeed = seed;
        } else {
            WeaponSelection ws;
            ws.defIndex = w->defindex;
            ws.paintKit = pk;
            ws.wear = wear;
            ws.seed = seed;
            s.weapons.push_back(ws);
        }
    }
    return s;
}

void RealRuntime::BuildResolved(const Settings& settings, Resolved& out) const {
    out = Resolved{};
    out.enabled = settings.enabled;
    if (!settings.enabled) return;

    auto addWeapon = [&](int defIndex, int paintKit, float wear, int seed) {
        if (defIndex <= 0 || paintKit <= 0) return;
        int realDef = 0, realPk = 0;
        if (!ResolveCatalogSkin(defIndex, paintKit, realDef, realPk)) return;

        ItemSkin skin;
        skin.paintKit = realPk;
        skin.wear = ClampWear(wear);
        skin.seed = ClampSeed(seed);

        if (IsGloveDefIndex(realDef)) {
            out.gloveDefIndex = realDef;
            if (realPk > 0) out.wanted[realDef] = skin;
            else out.wanted.erase(realDef);
            return;
        }
        if (IsKnifeDefIndex(realDef)) {
            out.knifeDefIndex = realDef;
            if (realPk > 0) out.wanted[realDef] = skin;
            else out.wanted.erase(realDef);
            return;
        }
        if (realPk > 0) out.wanted[realDef] = skin;
        else out.wanted.erase(realDef);
    };

    for (const auto& ws : settings.weapons)
        addWeapon(ws.defIndex, ws.paintKit, ws.wear, ws.seed);
    if (settings.defIndex > 0 && settings.paintKit > 0)
        addWeapon(settings.defIndex, settings.paintKit, settings.wear, settings.seed);

    // Knife resolver: turns (finish, model override, wear, seed) into a concrete
    // target model defindex + optional finish. Shared by CT and T selections.
    auto resolveKnife = [&](int paintKit, int defIndex, float wear, int seed) {
        ResolvedKnife rk;
        if (paintKit <= 0 && defIndex <= 0) return rk;
        int targetDef = defIndex;
        int realPk = 0;
        if (paintKit >= 900 && paintKit <= 919) {
            RuntimeMappingEntry e;
            if (LookupSynthetic(paintKit, e)) {
                realPk = e.paintKit;
                if (targetDef <= 0) targetDef = e.defIndex;
            }
        } else if (paintKit > 0) {
            realPk = paintKit;
            if (targetDef <= 0) {
                RuntimeMappingEntry e;
                if (LookupSynthetic(paintKit, e)) targetDef = e.defIndex;
                else if (LookupRuntimeMapping(paintKit, e)) targetDef = e.defIndex;
                else targetDef = 500;
            }
        }
        if (targetDef > 0) {
            rk.defIndex = targetDef;
            if (realPk > 0) {
                rk.hasSkin = true;
                rk.skin.paintKit = realPk;
                rk.skin.wear = ClampWear(wear);
                rk.skin.seed = ClampSeed(seed);
            }
        }
        return rk;
    };

    const bool hasKnifeCT = settings.knifePaintKitCT > 0 || settings.knifeDefIndexCT > 0;
    const bool hasKnifeT  = settings.knifePaintKitT > 0 || settings.knifeDefIndexT > 0;
    const bool hasLegacy  = settings.knifePaintKit > 0 || settings.knifeDefIndex > 0;
    if (hasKnifeCT) {
        out.knifeCT = resolveKnife(settings.knifePaintKitCT, settings.knifeDefIndexCT,
                                   settings.knifeWearCT, settings.knifeSeedCT);
    } else if (hasLegacy) {
        out.knifeCT = resolveKnife(settings.knifePaintKit, settings.knifeDefIndex,
                                   settings.knifeWear, settings.knifeSeed);
    }
    if (hasKnifeT) {
        out.knifeT = resolveKnife(settings.knifePaintKitT, settings.knifeDefIndexT,
                                  settings.knifeWearT, settings.knifeSeedT);
    } else if (hasLegacy && !hasKnifeCT) {
        out.knifeT = resolveKnife(settings.knifePaintKit, settings.knifeDefIndex,
                                  settings.knifeWear, settings.knifeSeed);
    }
    // Legacy global mirror: CT first, then T.
    out.knifeDefIndex = out.knifeCT.defIndex > 0 ? out.knifeCT.defIndex : out.knifeT.defIndex;
    if (out.knifeCT.defIndex > 0 && out.knifeCT.hasSkin)
        out.wanted[out.knifeCT.defIndex] = out.knifeCT.skin;
    if (out.knifeT.defIndex > 0 && out.knifeT.hasSkin)
        out.wanted[out.knifeT.defIndex] = out.knifeT.skin;

    // Explicit glove fields override. Resolve through the same family check as
    // catalog selections so a stale type/finish pair can never be applied.
    if (settings.glovePaintKit > 0) {
        int wantDef = (settings.gloveDefIndex > 0 && IsSupportedGloveType(settings.gloveDefIndex))
                          ? settings.gloveDefIndex
                          : 5027;
        int realDef = 0, realPk = 0;
        bool ok = ResolveCatalogSkin(wantDef, settings.glovePaintKit, realDef, realPk);
        if (!ok && wantDef != 5027)
            ok = ResolveCatalogSkin(5027, settings.glovePaintKit, realDef, realPk);
        if (ok && IsGloveDefIndex(realDef) && realPk > 0) {
            ItemSkin skin;
            skin.paintKit = realPk;
            skin.wear = ClampWear(settings.gloveWear);
            skin.seed = ClampSeed(settings.gloveSeed);
            out.gloveDefIndex = realDef;
            out.wanted[realDef] = skin;
        }
    }

    out.agentModel = settings.agentModel;
    out.hideThirdPersonGloves = settings.hideThirdPersonGloves;
}

// ---------------------------------------------------------------------------
// State / lifecycle
// ---------------------------------------------------------------------------

bool RealRuntime::Init(const Memory::Process& proc, uintptr_t clientBase) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (initialized_) ShutdownLocked();
    return InitLocked(proc, clientBase);
}

bool RealRuntime::InitLocked(const Memory::Process& proc, uintptr_t clientBase) {
    proc_ = &proc;
    procPid_ = static_cast<uint32_t>(proc.Pid());
    clientBase_ = clientBase;
    clientSize_ = proc.IsAttached() && clientBase ? proc.ModuleSize(L"client.dll") : 0;

    weapons_.clear();
    gloves_ = Applied{};
    gloves_pawn_ = 0;
    gloves_retries_ = 0;
    gloves_next_try_ = {};
    glove_preload_ = false;
    glove_patched_ = false;
    glove_hidden_ = 0;
    code_ = 0;
    strings_ = 0;
    knives_.clear();
    knife_seen_.clear();
    skins_started_ = {};
    knife_waiting_ = false;
    mask_fixed_.clear();
    agent_pawn_ = 0;
    agent_alive_ = false;
    agent_spawned_ = {};
    respawned_ = {};
    round_rules_ = 0;
    round_starts_ = 0;
    selection_spawn_ = {};
    spawn_selection_.clear();
    agent_waiting_ = false;
    agent_next_try_ = {};
    model_original_.clear();
    model_applied_.clear();
    agent_applied_.clear();
    last_pawn_ = 0;
    last_account_id_ = 0;
    last_team_ = 0;
    last_apply_ = {};
    settings_hash_ = 0;
    has_settings_hash_ = false;
    ticks_ = 0;
    rebuilds_ = 0;
    last_note_.clear();
    hook_ok_ = false;
    offsets_ = SkinOffsets{};

    initialized_ = true;
    available_ = false;

    if (!proc.IsAttached() || !clientBase_ || !clientSize_) {
        last_note_ = "client.dll not available";
        status_ = BuildStatusLocked();
        return false;
    }

    ResolveSkinOffsets(proc, clientBase_, clientSize_, offsets_);
    available_ = offsets_.coreOk;
    if (available_) {
        hook_ok_ = SkinGameThread::Ensure(proc, clientBase_, clientSize_, offsets_.dwCSGOInput);
        if (!hook_ok_) last_note_ = "main-thread hook unavailable, using remote-thread fallback";
    } else {
        last_note_ = "skin signatures/offsets unavailable";
    }

    status_ = BuildStatusLocked();
    return available_;
}

void RealRuntime::Shutdown() {
    std::lock_guard<std::mutex> lock(mtx_);
    ShutdownLocked();
}

void RealRuntime::ShutdownLocked() {
    // Only touch the process we initialized against. After a reattach the
    // Process object may point at a new cs2.exe; old pointers are meaningless.
    if (proc_ && proc_->IsAttached() && static_cast<uint32_t>(proc_->Pid()) == procPid_) {
        CleanupInstancesLocked(*proc_);
        SetGlovePreload(*proc_, false);
        PatchGloveRemoval(*proc_, false);
        // Pages are intentionally left in the game (the game might still be
        // inside a timed-out blob); the process closes them soon anyway.
        code_ = 0;
        strings_ = 0;
        SkinGameThread::Shutdown(*proc_);
    } else {
        SkinGameThread::Reset();
    }

    initialized_ = false;
    available_ = false;
    hook_ok_ = false;
    proc_ = nullptr;
    procPid_ = 0;
    clientBase_ = 0;
    clientSize_ = 0;
    offsets_ = SkinOffsets{};
    weapons_.clear();
    gloves_ = Applied{};
    gloves_pawn_ = 0;
    knives_.clear();
    knife_seen_.clear();
    mask_fixed_.clear();
    last_apply_ = {};
    settings_hash_ = 0;
    has_settings_hash_ = false;
    status_ = "stopped";
}

void RealRuntime::Tick(const Memory::Process& proc, uintptr_t clientBase, const Settings& settings) {
    std::lock_guard<std::mutex> lock(mtx_);

    const DWORD pid = proc.Pid();
    if (!initialized_ || !proc_ || proc_->Pid() != pid || clientBase_ != clientBase) {
        if (initialized_) ShutdownLocked();
        InitLocked(proc, clientBase);
    }

    if (!available_ || !proc_ || !proc_->IsAttached()) {
        status_ = BuildStatusLocked();
        return;
    }

    // Any change in the selected skins (weapon, knife, team, wear/seed, agent)
    // bypasses the 100 ms throttle so the new look is applied on the next frame.
    uint64_t h = 1469598103934665603ull;
    auto mixBytes = [&h](const void* data, std::size_t n) {
        const auto* b = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < n; ++i) {
            h ^= b[i];
            h *= 1099511628211ull;
        }
    };
    auto mixInt = [&h](int v) {
        h ^= static_cast<uint32_t>(v);
        h *= 1099511628211ull;
    };
    auto mixFloat = [&h](float v) {
        uint32_t u = 0;
        std::memcpy(&u, &v, sizeof(u));
        h ^= u;
        h *= 1099511628211ull;
    };
    mixBytes(&settings.enabled, sizeof(settings.enabled));
    mixInt(settings.defIndex); mixInt(settings.paintKit);
    mixFloat(settings.wear); mixInt(settings.seed);
    mixInt(settings.glovePaintKit); mixInt(settings.gloveDefIndex);
    mixFloat(settings.gloveWear); mixInt(settings.gloveSeed);
    mixInt(settings.knifePaintKit); mixInt(settings.knifeDefIndex);
    mixFloat(settings.knifeWear); mixInt(settings.knifeSeed);
    mixInt(settings.knifePaintKitCT); mixInt(settings.knifeDefIndexCT);
    mixFloat(settings.knifeWearCT); mixInt(settings.knifeSeedCT);
    mixInt(settings.knifePaintKitT); mixInt(settings.knifeDefIndexT);
    mixFloat(settings.knifeWearT); mixInt(settings.knifeSeedT);
    mixBytes(&settings.hideThirdPersonGloves, sizeof(settings.hideThirdPersonGloves));
    for (const auto& ws : settings.weapons) {
        mixInt(ws.defIndex); mixInt(ws.paintKit); mixFloat(ws.wear); mixInt(ws.seed);
    }
    mixBytes(settings.agentModel.data(), settings.agentModel.size());
    if (!has_settings_hash_ || h != settings_hash_) {
        has_settings_hash_ = true;
        settings_hash_ = h;
        last_apply_ = {};
    }

    const auto now = std::chrono::steady_clock::now();
    if (last_apply_ != std::chrono::steady_clock::time_point{} && now - last_apply_ < 100ms)
        return;
    last_apply_ = now;

    Resolved res;
    BuildResolved(settings, res);
    Apply(proc, res);
    ++ticks_;
    status_ = BuildStatusLocked();
}

bool RealRuntime::Available() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return available_;
}

std::string RealRuntime::Status() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return status_;
}

const SkinOffsets& RealRuntime::Offsets() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return offsets_;
}

std::string RealRuntime::BuildStatusLocked() const {
    std::ostringstream o;
    if (!initialized_) {
        o << "not initialized";
        return o.str();
    }
    o << (available_ ? "available" : "unavailable") << " | " << offsets_.Summary();
    o << " | hook=" << (SkinGameThread::IsAvailable() ? "main-thread" : "remote-fallback");
    o << " | ticks=" << ticks_ << " rebuilds=" << rebuilds_;
    if (!last_note_.empty()) o << " | " << last_note_;
    return o.str();
}

// ---------------------------------------------------------------------------
// Engine helpers
// ---------------------------------------------------------------------------

uintptr_t RealRuntime::GetEntityFromHandle(const Memory::Process& p, uint32_t handle) const {
    if (!handle || handle == INVALID_ITEM_ID || !offsets_.dwEntityList) return 0;
    const uintptr_t list = ReadValue<uintptr_t>(p, clientBase_ + offsets_.dwEntityList);
    if (!PlausiblePtr(list)) return 0;

    const uint32_t index = handle & 0x7FFF;
    const uintptr_t chunk = ReadValue<uintptr_t>(
        p, list + bo::entityList_listOffset + 8 * static_cast<uintptr_t>(index >> 9));
    if (!PlausiblePtr(chunk)) return 0;

    const uintptr_t entity = ReadValue<uintptr_t>(
        p, chunk + bo::entityList_entryStride * static_cast<uintptr_t>(index & 0x1FF));
    return PlausiblePtr(entity) ? entity : 0;
}

uintptr_t RealRuntime::GetLocalController(const Memory::Process& p) const {
    if (!offsets_.dwLocalPlayerController) return 0;
    const uintptr_t controller = ReadValue<uintptr_t>(p, clientBase_ + offsets_.dwLocalPlayerController);
    return PlausiblePtr(controller) ? controller : 0;
}

uintptr_t RealRuntime::GetLocalPawn(const Memory::Process& p) const {
    const uintptr_t controller = GetLocalController(p);
    if (!controller) return 0;
    const uint32_t handle = ReadValue<uint32_t>(p, controller + so::m_hPawn);
    return GetEntityFromHandle(p, handle);
}

std::string RealRuntime::GetModelName(const Memory::Process& p, uintptr_t entity) const {
    if (!PlausiblePtr(entity)) return std::string();
    const uintptr_t node = ReadValue<uintptr_t>(p, entity + bo::m_pGameSceneNode);
    if (!PlausiblePtr(node)) return std::string();
    const uintptr_t name = ReadValue<uintptr_t>(p, node + bo::m_modelState + so::m_ModelName);
    if (!name) return std::string();
    char buffer[260]{};
    p.Read(name, buffer, sizeof(buffer) - 1);
    return std::string(buffer);
}

// ---------------------------------------------------------------------------
// Attribute list attach / detach / write
// ---------------------------------------------------------------------------

bool RealRuntime::Attach(const Memory::Process& p, Applied& applied) {
    const uintptr_t vector = AttributeVectorOf(applied.item);
    const AttributeVector current = ReadValue<AttributeVector>(p, vector);

    // Memory from an earlier run of ours (external buffer never freed by game).
    if (current.memory && (current.flags & EXTERNAL_BUFFER) && current.size == ATTRIBUTE_COUNT &&
        ReadValue<uint16_t>(p, current.memory + offsetof(EconItemAttribute, definition_index)) == PAINT_KIT) {
        applied.block = current.memory;
        WriteAttributes(p, applied);
        return true;
    }

    // Only write into an empty list, the game owns the memory otherwise.
    if (current.size || current.memory) return false;

    applied.block = p.AllocateRemote(sizeof(EconItemAttribute) * ATTRIBUTE_COUNT);
    if (!applied.block) return false;

    WriteAttributes(p, applied);

    // Memory first, the size makes the game read it last.
    WriteValue<uintptr_t>(p, vector + offsetof(AttributeVector, memory), applied.block);
    WriteValue<int32_t>(p, vector + offsetof(AttributeVector, allocated), ATTRIBUTE_COUNT);
    WriteValue<uint32_t>(p, vector + offsetof(AttributeVector, flags), EXTERNAL_BUFFER);
    WriteValue<int32_t>(p, vector + offsetof(AttributeVector, size), ATTRIBUTE_COUNT);
    return true;
}

void RealRuntime::Detach(const Memory::Process& p, Applied& applied) {
    if (!IsAttached(p, applied)) return;
    const uintptr_t vector = AttributeVectorOf(applied.item);
    // Size first so the game stops reading before the memory goes.
    WriteValue<int32_t>(p, vector + offsetof(AttributeVector, size), 0);
    WriteValue<uintptr_t>(p, vector + offsetof(AttributeVector, memory), 0);
    WriteValue<int32_t>(p, vector + offsetof(AttributeVector, allocated), 0);
    WriteValue<uint32_t>(p, vector + offsetof(AttributeVector, flags), 0);
}

bool RealRuntime::IsAttached(const Memory::Process& p, const Applied& applied) const {
    if (!applied.block || !applied.item) return false;
    return ReadValue<uintptr_t>(p, AttributeVectorOf(applied.item) + offsetof(AttributeVector, memory)) ==
           applied.block;
}

void RealRuntime::WriteAttributes(const Memory::Process& p, const Applied& applied) const {
    auto make = [](uint16_t definition_index, float value) {
        EconItemAttribute attribute{};
        attribute.definition_index = definition_index;
        attribute.value = value;
        attribute.initial_value = value;
        return attribute;
    };

    const EconItemAttribute attributes[ATTRIBUTE_COUNT] = {
        make(PAINT_KIT, static_cast<float>(applied.skin.paintKit)),
        make(PATTERN_SEED, static_cast<float>(applied.skin.seed)),
        make(WEAR, applied.skin.wear),
    };

    for (int i = 0; i < ATTRIBUTE_COUNT; ++i)
        WriteValue<EconItemAttribute>(p, applied.block + i * sizeof(EconItemAttribute), attributes[i]);
}

int RealRuntime::CountMaterials(const Memory::Process& p, uintptr_t entity) const {
    const uintptr_t owner = entity + offsets_.compositeOwner;
    return ReadValue<int32_t>(p, owner + offsets_.compositeMaterials - 0x8) +
           ReadValue<int32_t>(p, owner + offsets_.compositePending);
}

// ---------------------------------------------------------------------------
// Main-thread game calls
// ---------------------------------------------------------------------------

bool RealRuntime::CallInGame(const Memory::Process& p, uintptr_t function, uintptr_t first, uintptr_t second) {
    if (!function || !first) return false;

    // CEntityInstance::m_pEntity -> CEntityIdentity; slot holds entity, handle at +0x10.
    constexpr std::ptrdiff_t ENTITY_IDENTITY = 0x10;
    constexpr std::ptrdiff_t IDENTITY_HANDLE = 0x10;
    constexpr std::ptrdiff_t SKIPPED = CODE_SIZE - 8;

    const uintptr_t identity = ReadValue<uintptr_t>(p, first + ENTITY_IDENTITY);
    if (!identity || ReadValue<uintptr_t>(p, identity) != first) return false;
    const uint32_t handle = ReadValue<uint32_t>(p, identity + IDENTITY_HANDLE);

    if (!code_)
        code_ = p.AllocateRemote(CODE_SIZE, PAGE_EXECUTE_READWRITE);
    if (!code_) return false;

    std::vector<uint8_t> code;
    auto emit = [&](std::initializer_list<uint8_t> bytes) { code.insert(code.end(), bytes); };
    auto emit32 = [&](uint32_t value) {
        for (int i = 0; i < 4; ++i) code.push_back(static_cast<uint8_t>(value >> (i * 8)));
    };
    auto emit64 = [&](uint64_t value) {
        for (int i = 0; i < 8; ++i) code.push_back(static_cast<uint8_t>(value >> (i * 8)));
    };

    emit({ 0x48, 0x83, 0xEC, 0x28 });           // sub rsp, 0x28
    emit({ 0x48, 0xB8 }); emit64(identity);     // mov rax, identity
    emit({ 0x48, 0xB9 }); emit64(first);        // mov rcx, first
    emit({ 0x48, 0x39, 0x08 });                 // cmp [rax], rcx
    emit({ 0x75, 0x00 }); size_t skip_entity = code.size() - 1;
    emit({ 0x81, 0x78, IDENTITY_HANDLE }); emit32(handle); // cmp dword ptr [rax+0x10], handle
    emit({ 0x75, 0x00 }); size_t skip_handle = code.size() - 1;

    emit({ 0x48, 0xBA }); emit64(second);       // mov rdx, second
    emit({ 0x49, 0xBB }); emit64(function);     // mov r11, function
    emit({ 0x41, 0xFF, 0xD3 });                 // call r11
    emit({ 0xEB, 0x00 }); size_t to_done = code.size() - 1;

    size_t skip = code.size();
    emit({ 0x48, 0xB8 }); emit64(code_ + SKIPPED);
    emit({ 0xC6, 0x00, 0x01 });

    size_t done = code.size();
    emit({ 0x48, 0x83, 0xC4, 0x28 });
    emit({ 0x33, 0xC0 });
    emit({ 0xC3 });

    code[skip_entity] = static_cast<uint8_t>(skip - (skip_entity + 1));
    code[skip_handle] = static_cast<uint8_t>(skip - (skip_handle + 1));
    code[to_done] = static_cast<uint8_t>(done - (to_done + 1));

    WriteValue<uint8_t>(p, code_ + SKIPPED, uint8_t{ 0 });
    if (!p.Write(code_, code.data(), code.size())) return false;
    FlushInstructionCache(p.Handle(), reinterpret_cast<void*>(code_), code.size());

    if (!SkinGameThread::Call(code_)) {
        last_note_ = "game call did not finish in time";
        code_ = 0; // never overwrite a blob the game might still be running
        return false;
    }

    if (ReadValue<uint8_t>(p, code_ + SKIPPED)) return false;
    return true;
}

bool RealRuntime::SetModel(const Memory::Process& p, uintptr_t entity, const std::string& model) {
    if (!offsets_.fnSetModel || model.empty()) return false;
    if (!strings_) strings_ = p.AllocateRemote(0x1000);
    if (!strings_ || model.size() >= 0x1000) return false;
    if (!p.Write(strings_, model.c_str(), model.size() + 1)) return false;
    return CallInGame(p, clientBase_ + offsets_.fnSetModel, entity, strings_);
}

// Mesh first: node->mask = 0; SetMeshGroupMask(node, mask); then clear materials,
// updateWeaponSkin, viewmodelSkinBuilt = false, updateViewmodelSkin.
void RealRuntime::Rebuild(const Memory::Process& p, const std::vector<uintptr_t>& entities,
                          const std::vector<MeshMask>& masks) {
    if (!offsets_.fnClearMaterials || !offsets_.fnUpdateWeaponSkin) return;
    if (!code_) code_ = p.AllocateRemote(CODE_SIZE, PAGE_EXECUTE_READWRITE);
    if (!code_) return;

    const size_t iterations = std::max<size_t>(entities.size(), 1);
    for (size_t start = 0; start < iterations; start += MAX_REBUILDS) {
        std::vector<uint8_t> code;
        auto emit = [&](std::initializer_list<uint8_t> bytes) { code.insert(code.end(), bytes); };
        auto emit32 = [&](uint32_t value) {
            for (int i = 0; i < 4; ++i) code.push_back(static_cast<uint8_t>(value >> (i * 8)));
        };
        auto emit64 = [&](uint64_t value) {
            for (int i = 0; i < 8; ++i) code.push_back(static_cast<uint8_t>(value >> (i * 8)));
        };

        emit({ 0x53 });                         // push rbx
        emit({ 0x48, 0x83, 0xEC, 0x20 });       // sub rsp, 0x20

        // The game skips the mask switch when it already matches, so clear first.
        if (offsets_.fnSetMeshGroupMask) {
            for (size_t i = 0; start == 0 && i < std::min(masks.size(), MAX_REBUILDS); ++i) {
                const uintptr_t address = masks[i].node + bo::m_modelState + so::m_MeshGroupMask;
                emit({ 0x48, 0xB8 }); emit64(address);
                emit({ 0x48, 0xC7, 0x00, 0x00, 0x00, 0x00, 0x00 });
                emit({ 0x48, 0xB9 }); emit64(masks[i].node);
                emit({ 0x48, 0xBA }); emit64(masks[i].mask);
                emit({ 0x49, 0xBB }); emit64(clientBase_ + offsets_.fnSetMeshGroupMask);
                emit({ 0x41, 0xFF, 0xD3 });
            }
        }

        for (size_t i = start; i < std::min(entities.size(), start + MAX_REBUILDS); ++i) {
            emit({ 0x48, 0xBB }); emit64(entities[i]); // mov rbx, weapon
            emit({ 0x48, 0x8D, 0x8B });
            emit32(static_cast<uint32_t>(offsets_.compositeOwner)); // lea rcx, [rbx+owner]
            emit({ 0xB2, 0x01 });                      // mov dl, 1
            emit({ 0x49, 0xBB }); emit64(clientBase_ + offsets_.fnClearMaterials);
            emit({ 0x41, 0xFF, 0xD3 });
            emit({ 0x33, 0xD2 });                      // xor edx, edx
            emit({ 0x48, 0x8B, 0xCB });                // mov rcx, rbx
            emit({ 0x49, 0xBB }); emit64(clientBase_ + offsets_.fnUpdateWeaponSkin);
            emit({ 0x41, 0xFF, 0xD3 });

            if (offsets_.fnUpdateViewmodelSkin) {
                emit({ 0xC6, 0x83 });
                emit32(static_cast<uint32_t>(offsets_.viewmodelSkinBuilt));
                emit({ 0x00 });                        // mov byte ptr [rbx+built], 0
                emit({ 0x48, 0x8B, 0xCB });
                emit({ 0x49, 0xBB }); emit64(clientBase_ + offsets_.fnUpdateViewmodelSkin);
                emit({ 0x41, 0xFF, 0xD3 });
            }
        }

        emit({ 0x48, 0x83, 0xC4, 0x20 });
        emit({ 0x5B });
        emit({ 0x33, 0xC0 });
        emit({ 0xC3 });

        if (!p.Write(code_, code.data(), code.size())) return;
        FlushInstructionCache(p.Handle(), reinterpret_cast<void*>(code_), code.size());

        if (!SkinGameThread::Call(code_)) {
            last_note_ = "skin rebuild did not finish in time";
            code_ = 0;
            return;
        }
        ++rebuilds_;
    }
}

void RealRuntime::CollectMeshMasks(const Memory::Process& p, uintptr_t pawn, uintptr_t weapon,
                                   uint64_t mask, bool force, std::vector<MeshMask>& out) {
    const auto now = std::chrono::steady_clock::now();

    auto write_mask = [&](uintptr_t entity) {
        const uintptr_t node = ReadValue<uintptr_t>(p, entity + bo::m_pGameSceneNode);
        if (!PlausiblePtr(node)) return;

        const uintptr_t address = node + bo::m_modelState + so::m_MeshGroupMask;
        if (!offsets_.fnSetMeshGroupMask) {
            if (ReadValue<uint64_t>(p, address) != mask)
                WriteValue<uint64_t>(p, address, mask);
            return;
        }
        if (!force && ReadValue<uint64_t>(p, address) == mask) return;

        constexpr int MAX_FIXES = 3;
        auto& fix = mask_fixed_[node];
        if (force || fix.mask != mask) fix.count = 0;
        else if (now - fix.last < 1s || fix.count >= MAX_FIXES) return;

        fix.last = now;
        fix.mask = mask;
        if (++fix.count == MAX_FIXES)
            last_note_ = "game keeps resetting the mesh mask, giving up";
        out.push_back({ node, mask });
    };

    write_mask(weapon);
    if (const uintptr_t hud = GetHudModel(p, pawn, weapon))
        write_mask(hud);
}

uintptr_t RealRuntime::GetHudModel(const Memory::Process& p, uintptr_t pawn, uintptr_t weapon) {
    const uint32_t armsHandle = ReadValue<uint32_t>(p, pawn + so::m_hHudModelArms);
    const uintptr_t arms = GetEntityFromHandle(p, armsHandle);
    if (!arms) return 0;

    const uintptr_t armsNode = ReadValue<uintptr_t>(p, arms + bo::m_pGameSceneNode);
    uintptr_t child = armsNode ? ReadValue<uintptr_t>(p, armsNode + so::m_pChild) : 0;
    for (int i = 0; child && i < 32; ++i, child = ReadValue<uintptr_t>(p, child + so::m_pNextSibling)) {
        const uintptr_t owner = ReadValue<uintptr_t>(p, child + so::m_pOwner);
        if (!PlausiblePtr(owner)) continue;
        const uint32_t ownerHandle = ReadValue<uint32_t>(p, owner + so::m_hOwnerEntity);
        if (GetEntityFromHandle(p, ownerHandle) == weapon) return owner;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Spawn tracking / agent
// ---------------------------------------------------------------------------

void RealRuntime::TrackSpawn(const Memory::Process& p, uintptr_t pawn, bool alive) {
    const auto now = std::chrono::steady_clock::now();

    const bool spawned = alive && agent_pawn_ && (pawn != agent_pawn_ || !agent_alive_);

    uintptr_t rules = 0;
    uint8_t round_starts = 0;
    if (offsets_.dwGameRules) {
        rules = ReadValue<uintptr_t>(p, clientBase_ + offsets_.dwGameRules);
        if (PlausiblePtr(rules))
            round_starts = ReadValue<uint8_t>(p, rules + so::m_nRoundStartCount);
        else
            rules = 0;
    }
    const bool new_round = rules && rules == round_rules_ && round_starts != round_starts_;
    round_rules_ = rules;
    round_starts_ = round_starts;

    if (spawned || (alive && agent_pawn_ == pawn && new_round)) {
        agent_spawned_ = now;
        agent_waiting_ = false;
        agent_next_try_ = {};
    }
    if (spawned) respawned_ = now;

    if (pawn) agent_pawn_ = pawn;
    agent_alive_ = alive;
}

void RealRuntime::ApplyAgent(const Memory::Process& p, uintptr_t pawn, const std::string& model) {
    if (!offsets_.fnSetModel) return;

    const auto now = std::chrono::steady_clock::now();

    const std::string current = GetModelName(p, pawn);
    if (current.empty()) return;

    std::string wanted;
    if (!model.empty()) {
        const bool on = current == model || (agent_applied_ == model && current == model_applied_);
        if (on) return;
        if (agent_applied_.empty() || current != model_applied_)
            model_original_ = current;
        wanted = model;
    } else {
        if (agent_applied_.empty()) return;
        if (current != model_applied_ || model_original_.empty()) {
            agent_applied_.clear();
            return;
        }
        wanted = model_original_;
    }

    if (now < agent_next_try_) return;

    // Only right after a spawn, like the game. Changing the model while alive
    // leaves the old skeleton with a dead owner and crashes the game later.
    if (now - agent_spawned_ > AGENT_SPAWN_WINDOW) {
        if (!agent_waiting_) last_note_ = "agent changes on next spawn";
        agent_waiting_ = true;
        return;
    }

    agent_next_try_ = now + 1s;
    if (!SetModel(p, pawn, wanted)) return;

    if (!model.empty()) {
        agent_applied_ = model;
        model_applied_ = GetModelName(p, pawn);
    } else {
        agent_applied_.clear();
    }
}

// ---------------------------------------------------------------------------
// Knife
// ---------------------------------------------------------------------------

bool RealRuntime::ApplyKnife(const Memory::Process& p, uintptr_t pawn, uintptr_t weapon, uintptr_t item,
                             int& index, int knife, bool& model_changed) {
    if (!offsets_.fnSubclassChanged || !offsets_.fnSetModel || !IsKnifeDefIndex(index))
        return false;

    const auto now = std::chrono::steady_clock::now();
    const auto seen = knife_seen_.try_emplace(weapon, now).first->second;
    auto it = knives_.find(weapon);

    // Knife from the game, new or the game put its own back.
    if (it == knives_.end() || index != it->second.applied_index) {
        if (!knife || knife == index) {
            if (it != knives_.end()) knives_.erase(it);
            return false;
        }
        Knife fresh;
        fresh.original_index = index;
        fresh.applied_index = index;
        it = knives_.insert_or_assign(weapon, fresh).first;
    }

    Knife& state = it->second;
    const int target = knife ? knife : state.original_index;
    const std::string model = KnifeModel(target);

    if (target != index) {
        if (now < state.next_try) return false;

        // Only a knife that just came (spawn or new knife). Changing later
        // leaves a dead skeleton owner and crashes with the next update.
        const bool new_knife = seen > skins_started_ + 1s && now - seen <= KNIFE_CHANGE_WINDOW;
        const bool spawned = now - respawned_ <= KNIFE_CHANGE_WINDOW;
        if (!new_knife && !spawned) {
            if (!knife_waiting_) last_note_ = "knife changes on next spawn";
            knife_waiting_ = true;
            return false;
        }
        knife_waiting_ = false;

        state.next_try = now + 1s;

        WriteValue<uint16_t>(p, item + bo::C_EconItemView_m_iItemDefinitionIndex,
                             static_cast<uint16_t>(target));
        WriteValue<uint32_t>(p, weapon + so::m_nSubclassID, StringToken(std::to_string(target)));

        // Loads weapon data & animations of the new knife.
        if (!CallInGame(p, clientBase_ + offsets_.fnSubclassChanged, weapon, 0))
            return false;

        SetModel(p, weapon, model);
        model_changed = true;

        index = target;
        state.applied_index = target;
        state.fixes = 0;
        state.rebuild_at = now + KNIFE_REBUILD_DELAY;

        if (!knife) {
            knives_.erase(it);
            return true;
        }
        return true;
    }

    // The game recreates the first person model, it might still show the old knife.
    constexpr int MAX_FIXES = 3;
    const uintptr_t hud = GetHudModel(p, pawn, weapon);
    if (hud && state.fixes < MAX_FIXES && now >= state.next_try) {
        const std::string hud_model = GetModelName(p, hud);
        if (!hud_model.empty() && hud_model != model) {
            state.next_try = now + 1s;
            ++state.fixes;
            SetModel(p, hud, model);
            model_changed = true;
            state.rebuild_at = now + KNIFE_REBUILD_DELAY;
        }
    }

    if (state.rebuild_at != std::chrono::steady_clock::time_point{} && now < state.rebuild_at)
        model_changed = true; // still loading, mesh waits too

    if (state.rebuild_at != std::chrono::steady_clock::time_point{} && now >= state.rebuild_at) {
        state.rebuild_at = {};
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Gloves
// ---------------------------------------------------------------------------

uintptr_t RealRuntime::GetGloveEntity(const Memory::Process& p, uintptr_t pawn) {
    const uint32_t handle = ReadValue<uint32_t>(p, pawn + offsets_.gloveHelper);
    return GetEntityFromHandle(p, handle);
}

void RealRuntime::SetGlovePreload(const Memory::Process& p, bool enabled) {
    if (!offsets_.precacheGlovesFlag || enabled == glove_preload_) return;
    const uintptr_t flag = clientBase_ + offsets_.precacheGlovesFlag;
    if (enabled && ReadValue<bool>(p, flag)) return;
    if (WriteValue<bool>(p, flag, enabled))
        glove_preload_ = enabled;
}

void RealRuntime::PatchGloveRemoval(const Memory::Process& p, bool patched) {
    if (!offsets_.gloveRemoveJump || patched == glove_patched_) return;

    const uintptr_t address = clientBase_ + offsets_.gloveRemoveJump;
    constexpr uint8_t JE = 0x74, JMP = 0xEB;
    const uint8_t current = ReadValue<uint8_t>(p, address);

    // Already like that, e.g. left patched by an earlier run closed by force.
    if (current == (patched ? JMP : JE)) {
        glove_patched_ = patched;
        return;
    }
    if (current != (patched ? JE : JMP)) return;

    const uint8_t opcode = patched ? JMP : JE;
    if (p.PatchCode(address, &opcode, sizeof(opcode)))
        glove_patched_ = patched;
}

void RealRuntime::ReapplyGloves(const Memory::Process& p, uintptr_t pawn) {
    if (!pawn) return;
    WriteValue<bool>(p, pawn + so::m_bNeedToReApplyGloves, true);
    // Handled on the next game frame.
    for (int i = 0; i < 100 && ReadValue<bool>(p, pawn + so::m_bNeedToReApplyGloves); ++i)
        std::this_thread::sleep_for(2ms);
}

void RealRuntime::ShowDefaultGloves(const Memory::Process& p, uintptr_t pawn, bool show) {
    if (offsets_.fnShowDefaultGloves && pawn)
        CallInGame(p, clientBase_ + offsets_.fnShowDefaultGloves, pawn, show ? 1 : 0);
}

void RealRuntime::HideThirdPersonGloves(const Memory::Process& p, uintptr_t pawn, bool hide) {
    constexpr uint32_t EF_NODRAW = 0x20;

    if (!hide) {
        const uintptr_t entity = glove_hidden_;
        if (entity && pawn && GetGloveEntity(p, pawn) == entity) {
            const uint32_t effects = ReadValue<uint32_t>(p, entity + so::m_fEffects);
            WriteValue<uint32_t>(p, entity + so::m_fEffects, effects & ~EF_NODRAW);
        }
        glove_hidden_ = 0;
        return;
    }

    if (!pawn) return;
    const uintptr_t entity = GetGloveEntity(p, pawn);
    if (!entity) return;

    const uint32_t effects = ReadValue<uint32_t>(p, entity + so::m_fEffects);
    if (!(effects & EF_NODRAW))
        WriteValue<uint32_t>(p, entity + so::m_fEffects, effects | EF_NODRAW);
    glove_hidden_ = entity;
}

void RealRuntime::ApplyGloves(const Memory::Process& p, uintptr_t pawn, uint32_t account_id, int glove,
                              const std::map<int, ItemSkin>& wanted) {
    const uintptr_t item = pawn + so::m_EconGloves;

    // New pawn after reconnect, old one is gone.
    if (gloves_.block && gloves_pawn_ != pawn) {
        gloves_ = Applied{};
        gloves_pawn_ = 0;
    }

    ItemSkin skin{};
    auto want = wanted.find(glove);
    if (want != wanted.end()) skin = want->second;

    if (!glove || !skin.paintKit) {
        if (!gloves_.block) return;

        // Back to the default gloves.
        Detach(p, gloves_);
        p.FreeRemote(gloves_.block);
        WriteValue<uint16_t>(p, item + bo::C_EconItemView_m_iItemDefinitionIndex,
                             static_cast<uint16_t>(gloves_.original_index));
        WriteValue<uint32_t>(p, item + so::m_iItemIDHigh, gloves_.original_id_high);
        ReapplyGloves(p, pawn);
        ShowDefaultGloves(p, pawn, true);
        SetGlovePreload(p, false);
        PatchGloveRemoval(p, false);
        gloves_retries_ = 0;
        gloves_ = Applied{};
        gloves_pawn_ = 0;
        return;
    }

    // The game resets the gloves on every spawn.
    const int index = ReadValue<uint16_t>(p, item + bo::C_EconItemView_m_iItemDefinitionIndex);
    const bool attached = gloves_.block && IsAttached(p, gloves_);

    if (attached && index == glove && SameSkin(gloves_.skin, skin)) {
        const auto now = std::chrono::steady_clock::now();
        if (gloves_retries_ > 0 && now >= gloves_next_try_) {
            if (GetGloveEntity(p, pawn)) {
                gloves_retries_ = 0;
                SetGlovePreload(p, false);
                // Some player models come with gloves, ours go over them.
                ShowDefaultGloves(p, pawn, false);
            } else if (--gloves_retries_ == 0) {
                SetGlovePreload(p, false);
                last_note_ = "gloves did not show up, model might not be loadable";
            } else {
                ReapplyGloves(p, pawn);
                gloves_next_try_ = now + 3s;
            }
        }
        return;
    }

    if (!attached) {
        if (gloves_.block) p.FreeRemote(gloves_.block);

        Applied applied{};
        applied.item = item;
        applied.skin = skin;
        applied.original_index = index;
        applied.original_id_high = ReadValue<uint32_t>(p, item + so::m_iItemIDHigh);
        if (!Attach(p, applied)) return;
        gloves_ = applied;
        gloves_pawn_ = pawn;
    } else {
        gloves_.skin = skin;
        WriteAttributes(p, gloves_);
    }

    WriteValue<bool>(p, item + so::m_bInitialized, false);
    WriteValue<uint16_t>(p, item + bo::C_EconItemView_m_iItemDefinitionIndex,
                         static_cast<uint16_t>(glove));
    WriteValue<uint32_t>(p, item + so::m_iItemIDHigh, INVALID_ITEM_ID);
    WriteValue<uint32_t>(p, item + so::m_iItemIDHigh + 0x4, INVALID_ITEM_ID); // low
    WriteValue<int32_t>(p, item + so::m_iEntityQuality, QUALITY_UNUSUAL);
    WriteValue<uint32_t>(p, item + so::m_iAccountID, account_id);
    WriteValue<bool>(p, item + so::m_bInitialized, true);

    PatchGloveRemoval(p, true);
    SetGlovePreload(p, true);
    ReapplyGloves(p, pawn);
    gloves_retries_ = 3;
    gloves_next_try_ = std::chrono::steady_clock::now() + 3s;
}

// ---------------------------------------------------------------------------
// Apply loop
// ---------------------------------------------------------------------------

void RealRuntime::Apply(const Memory::Process& p, const Resolved& res) {
    const uintptr_t pawn = GetLocalPawn(p);
    last_pawn_ = pawn;
    const bool alive = pawn && ReadValue<int32_t>(p, pawn + bo::m_iHealth) > 0;

    // Also while dead, so the next spawn is noticed.
    TrackSpawn(p, pawn, alive);
    if (!alive) return;

    if (skins_started_ == std::chrono::steady_clock::time_point{})
        skins_started_ = std::chrono::steady_clock::now();

    int glove = res.gloveDefIndex;
    int knife = res.knifeDefIndex;
    std::string agentModel = res.agentModel;
    bool hide_third_person = res.hideThirdPersonGloves;
    std::map<int, ItemSkin> wanted = res.wanted;

    // Turned off: everything goes back to default (reference cleanup path).
    if (!res.enabled) {
        if (weapons_.empty() && !gloves_.block && agent_applied_.empty() && knives_.empty())
            return;
        glove = 0;
        knife = 0;
        agentModel.clear();
        hide_third_person = false;
        wanted.clear();
    }

    const uintptr_t controller = GetLocalController(p);
    const uint32_t account_id =
        controller ? static_cast<uint32_t>(ReadValue<uint64_t>(p, controller + so::m_steamID)) : 0;
    last_account_id_ = account_id;
    last_team_ = static_cast<int>(ReadValue<uint8_t>(p, pawn + bo::m_iTeamNum));

    // Per-team knife: CS2 team 3 = CT, 2 = T. The CT/T selections are applied
    // independently, including different knife models and finishes.
    if (res.enabled) {
        const ResolvedKnife& rk = (last_team_ == 3) ? res.knifeCT : res.knifeT;
        knife = rk.defIndex;
        if (knife > 0) {
            if (rk.hasSkin) wanted[knife] = rk.skin;
            else wanted.erase(knife);
        }
    }

    const auto now = std::chrono::steady_clock::now();
    std::vector<uintptr_t> live, rebuild;
    std::vector<MeshMask> masks;

    const uintptr_t weapon_services = ReadValue<uintptr_t>(p, pawn + bo::C_BasePlayerPawn_m_pWeaponServices);
    int count = 0;
    uintptr_t handles = 0;
    if (PlausiblePtr(weapon_services)) {
        count = ReadValue<int32_t>(p, weapon_services + so::m_hMyWeapons);
        handles = ReadValue<uintptr_t>(p, weapon_services + so::m_hMyWeapons + 0x8);
    }
    int limit = std::min(count, 64);
    if (limit < 0) limit = 0;

    for (int i = 0; handles && i < limit; ++i) {
        const uint32_t handle = ReadValue<uint32_t>(p, handles + static_cast<uintptr_t>(i) * sizeof(uint32_t));
        const uintptr_t weapon = GetEntityFromHandle(p, handle);
        if (!weapon) continue;

        live.push_back(weapon);

        const uintptr_t item = weapon + bo::C_EconEntity_m_AttributeManager + bo::C_AttributeContainer_m_Item;
        int index = ReadValue<uint16_t>(p, item + bo::C_EconItemView_m_iItemDefinitionIndex);

        bool model_changed = false;
        const bool knife_changed = ApplyKnife(p, pawn, weapon, item, index, knife, model_changed);

        auto want = wanted.find(index);
        const bool has_skin = want != wanted.end() && want->second.paintKit > 0;

        auto it = weapons_.find(weapon);

        // Same address but another entity, or the game replaced the attributes.
        if (it != weapons_.end() && (it->second.item != item || !IsAttached(p, it->second))) {
            p.FreeRemote(it->second.block);
            it = weapons_.erase(it);
        }

        // Knife changed again: old attributes only gave the second change no material.
        std::optional<uint32_t> original_id_high;
        if (knife_changed && it != weapons_.end()) {
            original_id_high = it->second.original_id_high;
            Detach(p, it->second);
            p.FreeRemote(it->second.block);
            weapons_.erase(it);
            it = weapons_.end();
        }

        if (has_skin) {
            if (it == weapons_.end()) {
                Applied applied{};
                applied.item = item;
                applied.skin = want->second;
                if (!Attach(p, applied)) continue;

                applied.original_id_high =
                    original_id_high.value_or(ReadValue<uint32_t>(p, item + so::m_iItemIDHigh));
                ClaimItem(p, item, account_id);
                it = weapons_.emplace(weapon, applied).first;
                rebuild.push_back(weapon);
            } else if (knife_changed || !SameSkin(it->second.skin, want->second)) {
                it->second.skin = want->second;
                it->second.built = false;
                it->second.attempts = 0;
                ClaimItem(p, item, account_id);
                WriteAttributes(p, it->second);
                rebuild.push_back(weapon);
            } else if (!it->second.built && it->second.attempts < MAX_ATTEMPTS &&
                       now >= it->second.next_try) {
                if (CountMaterials(p, weapon) > 0)
                    it->second.built = true;
                else {
                    ClaimItem(p, item, account_id);
                    rebuild.push_back(weapon);
                }
            }

            // Legacy old-model mesh not tracked by our local catalog: default mask 1.
            const bool rebuilding = std::find(rebuild.begin(), rebuild.end(), weapon) != rebuild.end();
            if (!model_changed)
                CollectMeshMasks(p, pawn, weapon, 1, rebuilding, masks);
        } else if (it != weapons_.end()) {
            // Skin removed, back to default look.
            Detach(p, it->second);
            WriteValue<uint32_t>(p, item + so::m_iItemIDHigh, it->second.original_id_high);
            p.FreeRemote(it->second.block);
            weapons_.erase(it);
            if (!model_changed)
                CollectMeshMasks(p, pawn, weapon, 1, true, masks);
            rebuild.push_back(weapon);
        }
    }

    // Knives of weapons that are gone.
    for (auto it = knives_.begin(); it != knives_.end();) {
        if (std::find(live.begin(), live.end(), it->first) == live.end())
            it = knives_.erase(it);
        else
            ++it;
    }
    for (auto it = knife_seen_.begin(); it != knife_seen_.end();) {
        if (std::find(live.begin(), live.end(), it->first) == live.end())
            it = knife_seen_.erase(it);
        else
            ++it;
    }

    // Dropped weapons keep their skin until the game let go of our attributes.
    for (auto it = weapons_.begin(); it != weapons_.end();) {
        if (std::find(live.begin(), live.end(), it->first) == live.end() && !IsAttached(p, it->second)) {
            p.FreeRemote(it->second.block);
            it = weapons_.erase(it);
        } else {
            ++it;
        }
    }

    if (!rebuild.empty() || !masks.empty()) {
        Rebuild(p, rebuild, masks);

        for (auto weapon : rebuild) {
            auto it = weapons_.find(weapon);
            if (it == weapons_.end()) continue;
            it->second.built = CountMaterials(p, weapon) > 0;
            ++it->second.attempts;
            it->second.next_try = now + RETRY_DELAY;
        }
    }

    // Gloves + optional third-person hide.
    ApplyGloves(p, pawn, account_id, glove, wanted);
    HideThirdPersonGloves(p, pawn, gloves_.block && hide_third_person);

    // Agent (only changes right after a spawn; a changed pick waits for next spawn).
    const std::string selection = agentModel.empty() ? std::string("agent 0") : agentModel;
    if (selection_spawn_ != agent_spawned_) {
        selection_spawn_ = agent_spawned_;
        spawn_selection_ = selection;
    }
    if (selection == spawn_selection_) {
        ApplyAgent(p, pawn, agentModel);
    } else if (!agent_waiting_) {
        agent_waiting_ = true;
        last_note_ = "agent changes on next spawn";
    }
}

void RealRuntime::CleanupInstancesLocked(const Memory::Process& p) {
    std::vector<uintptr_t> restored;
    for (auto& kv : weapons_) {
        Applied& a = kv.second;
        Detach(p, a);
        WriteValue<uint32_t>(p, a.item + so::m_iItemIDHigh, a.original_id_high);
        p.FreeRemote(a.block);
        restored.push_back(kv.first);
    }
    weapons_.clear();

    // Rebuild the restored weapons so the default look comes back immediately.
    // Only entities whose identity slot still points back to them (same check
    // CallInGame uses); stale dropped-weapon pointers are skipped.
    if (!restored.empty() && offsets_.fnClearMaterials && offsets_.fnUpdateWeaponSkin) {
        std::vector<uintptr_t> valid;
        for (uintptr_t entity : restored) {
            const uintptr_t identity = ReadValue<uintptr_t>(p, entity + 0x10);
            if (identity && ReadValue<uintptr_t>(p, identity) == entity)
                valid.push_back(entity);
        }
        if (!valid.empty()) Rebuild(p, valid, {});
    }

    if (gloves_.block) {
        const uintptr_t pawn = gloves_pawn_ ? gloves_pawn_ : last_pawn_;
        const Applied old = gloves_;
        Detach(p, gloves_);
        p.FreeRemote(gloves_.block);
        if (pawn) {
            const uintptr_t item = pawn + so::m_EconGloves;
            WriteValue<uint16_t>(p, item + bo::C_EconItemView_m_iItemDefinitionIndex,
                                 static_cast<uint16_t>(old.original_index));
            WriteValue<uint32_t>(p, item + so::m_iItemIDHigh, old.original_id_high);
            ReapplyGloves(p, pawn);
            ShowDefaultGloves(p, pawn, true);
        }
        gloves_ = Applied{};
        gloves_pawn_ = 0;
        gloves_retries_ = 0;
    }

    if (last_pawn_)
        HideThirdPersonGloves(p, last_pawn_, false);

    // Best-effort agent restore only inside the safe spawn window.
    if (offsets_.fnSetModel && !agent_applied_.empty() && last_pawn_ && !model_original_.empty()) {
        const auto now = std::chrono::steady_clock::now();
        if (agent_spawned_ != std::chrono::steady_clock::time_point{} &&
            now - agent_spawned_ <= AGENT_SPAWN_WINDOW) {
            SetModel(p, last_pawn_, model_original_);
        }
    }
    agent_applied_.clear();
    model_applied_.clear();
    model_original_.clear();
    knives_.clear();
    knife_seen_.clear();
    mask_fixed_.clear();

    SetGlovePreload(p, false);
    PatchGloveRemoval(p, false);
}

} // namespace Skins
} // namespace Silenzio
