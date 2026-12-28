#pragma once
// Silenzio - Skins/AgentCatalog.h : local agent (character skin) catalog for
// the Skins tab. Pure header; each entry carries a team and a suit/accent/skin
// palette used by the procedural colored 3D character preview.

#include <cstddef>
#include <cstring>

namespace Silenzio {
namespace Skins {

struct AgentSkin {
    const char* key;
    const char* nameRu;
    const char* nameEn;
    int team;             // kTeamCT (1) or kTeamT (2)
    float suit[3];        // main uniform color 0..1
    float accent[3];      // vest/headwear accent
    float skin[3];        // exposed skin / gloves base
};

inline constexpr AgentSkin kAgents[] = {
    // ---- CT ----
    { "seal", "SEAL Team 6", "SEAL Team 6", 1, { 0.16f, 0.23f, 0.33f }, { 0.20f, 0.55f, 0.90f }, { 0.86f, 0.72f, 0.62f } },
    { "fbi", "FBI HRT", "FBI HRT", 1, { 0.13f, 0.16f, 0.21f }, { 0.78f, 0.72f, 0.35f }, { 0.84f, 0.70f, 0.60f } },
    { "sas", "SAS", "SAS", 1, { 0.14f, 0.16f, 0.17f }, { 0.20f, 0.45f, 0.70f }, { 0.82f, 0.69f, 0.60f } },
    { "gign", "GIGN", "GIGN", 1, { 0.18f, 0.22f, 0.28f }, { 0.15f, 0.55f, 0.55f }, { 0.85f, 0.72f, 0.62f } },
    { "idf", "IDF", "IDF", 1, { 0.22f, 0.26f, 0.20f }, { 0.42f, 0.58f, 0.85f }, { 0.80f, 0.65f, 0.52f } },
    { "swat", "SWAT", "SWAT", 1, { 0.11f, 0.13f, 0.18f }, { 0.90f, 0.72f, 0.20f }, { 0.83f, 0.70f, 0.60f } },
    { "gsg9", "GSG-9", "GSG-9", 1, { 0.17f, 0.20f, 0.24f }, { 0.30f, 0.70f, 0.35f }, { 0.86f, 0.74f, 0.64f } },
    { "sas_sniper", "SAS Sniper", "SAS Sniper", 1, { 0.12f, 0.19f, 0.22f }, { 0.25f, 0.65f, 0.80f }, { 0.84f, 0.70f, 0.60f } },
    { "fbi_sniper", "FBI Sniper", "FBI Sniper", 1, { 0.16f, 0.17f, 0.20f }, { 0.84f, 0.55f, 0.20f }, { 0.82f, 0.68f, 0.58f } },
    { "seal_frog", "SEAL Frogman", "SEAL Frogman", 1, { 0.12f, 0.26f, 0.30f }, { 0.20f, 0.74f, 0.68f }, { 0.80f, 0.66f, 0.54f } },
    { "gign_veteran", "GIGN Veteran", "GIGN Veteran", 1, { 0.21f, 0.20f, 0.25f }, { 0.72f, 0.35f, 0.30f }, { 0.85f, 0.71f, 0.61f } },
    { "ct_urban", "Urban Responder", "Urban Responder", 1, { 0.22f, 0.25f, 0.30f }, { 0.45f, 0.50f, 0.58f }, { 0.83f, 0.70f, 0.60f } },
    { "ct_desert", "Desert Ops", "Desert Ops", 1, { 0.42f, 0.36f, 0.26f }, { 0.28f, 0.58f, 0.72f }, { 0.84f, 0.70f, 0.58f } },
    { "ct_arctic", "Arctic Ops", "Arctic Ops", 1, { 0.68f, 0.73f, 0.78f }, { 0.22f, 0.46f, 0.78f }, { 0.86f, 0.74f, 0.64f } },
    { "ct_chem", "Chem-Haz", "Chem-Haz", 1, { 0.28f, 0.30f, 0.16f }, { 0.82f, 0.76f, 0.18f }, { 0.82f, 0.70f, 0.60f } },
    { "ct_tech", "Tech Ops", "Tech Ops", 1, { 0.16f, 0.18f, 0.28f }, { 0.38f, 0.44f, 0.95f }, { 0.82f, 0.69f, 0.58f } },

    // ---- T ----
    { "phoenix", "Phoenix Connexion", "Phoenix Connexion", 2, { 0.46f, 0.25f, 0.20f }, { 0.95f, 0.38f, 0.18f }, { 0.82f, 0.66f, 0.54f } },
    { "elite_crew", "Elite Crew", "Elite Crew", 2, { 0.26f, 0.28f, 0.18f }, { 0.88f, 0.42f, 0.20f }, { 0.80f, 0.64f, 0.50f } },
    { "guerrilla", "Guerrilla Warfare", "Guerrilla Warfare", 2, { 0.32f, 0.30f, 0.20f }, { 0.72f, 0.56f, 0.22f }, { 0.78f, 0.61f, 0.48f } },
    { "anarchist", "Anarchist", "Anarchist", 2, { 0.20f, 0.20f, 0.22f }, { 0.95f, 0.25f, 0.25f }, { 0.83f, 0.67f, 0.55f } },
    { "balkan", "Balkan", "Balkan", 2, { 0.33f, 0.26f, 0.20f }, { 0.80f, 0.20f, 0.20f }, { 0.80f, 0.64f, 0.52f } },
    { "pirate", "Pirate", "Pirate", 2, { 0.22f, 0.24f, 0.26f }, { 0.85f, 0.78f, 0.72f }, { 0.76f, 0.60f, 0.48f } },
    { "professional", "The Professionals", "The Professionals", 2, { 0.18f, 0.18f, 0.20f }, { 0.90f, 0.68f, 0.20f }, { 0.84f, 0.69f, 0.57f } },
    { "separatist", "Separatist", "Separatist", 2, { 0.30f, 0.32f, 0.22f }, { 0.92f, 0.55f, 0.22f }, { 0.80f, 0.64f, 0.50f } },
    { "sabre", "Sabre", "Sabre", 2, { 0.34f, 0.25f, 0.19f }, { 0.72f, 0.32f, 0.22f }, { 0.78f, 0.62f, 0.49f } },
    { "phoenix_vet", "Phoenix Veteran", "Phoenix Veteran", 2, { 0.40f, 0.20f, 0.16f }, { 0.95f, 0.55f, 0.18f }, { 0.81f, 0.65f, 0.53f } },
    { "t_urban", "Street Gang", "Street Gang", 2, { 0.26f, 0.28f, 0.32f }, { 0.85f, 0.30f, 0.42f }, { 0.78f, 0.62f, 0.50f } },
    { "t_desert", "Desert Raiders", "Desert Raiders", 2, { 0.45f, 0.37f, 0.25f }, { 0.80f, 0.50f, 0.20f }, { 0.76f, 0.60f, 0.47f } },
    { "t_arctic", "Winter Crew", "Winter Crew", 2, { 0.48f, 0.50f, 0.48f }, { 0.85f, 0.30f, 0.20f }, { 0.80f, 0.65f, 0.53f } },
    { "t_jungle", "Jungle Rebels", "Jungle Rebels", 2, { 0.25f, 0.34f, 0.22f }, { 0.70f, 0.58f, 0.25f }, { 0.76f, 0.60f, 0.47f } },
    { "t_chem", "Hazmat Crew", "Hazmat Crew", 2, { 0.38f, 0.33f, 0.16f }, { 0.90f, 0.78f, 0.20f }, { 0.78f, 0.63f, 0.50f } },
    { "t_elite", "Elite Veteran", "Elite Veteran", 2, { 0.24f, 0.24f, 0.20f }, { 0.95f, 0.42f, 0.16f }, { 0.79f, 0.63f, 0.50f } },
};

inline constexpr int kAgentCount = static_cast<int>(sizeof(kAgents) / sizeof(kAgents[0]));

inline int AgentIndexForTeam(int globalIndex, int team) {
    if (globalIndex < 0 || globalIndex >= kAgentCount) globalIndex = 0;
    // The CT/T lists are stored in contiguous runs; sanitize to the selected team.
    int count = 0;
    for (int i = 0; i < kAgentCount; ++i) if (kAgents[i].team == team) ++count;
    if (count == 0) return 0;
    if (kAgents[globalIndex].team == team) {
        int local = 0;
        for (int i = 0; i < globalIndex; ++i) if (kAgents[i].team == team) ++local;
        return local;
    }
    return 0;
}

inline int AgentGlobalIndex(int localIndex, int team) {
    int local = 0;
    for (int i = 0; i < kAgentCount; ++i) {
        if (kAgents[i].team != team) continue;
        if (local == localIndex) return i;
        ++local;
    }
    // Fallback to first agent of the team.
    for (int i = 0; i < kAgentCount; ++i) if (kAgents[i].team == team) return i;
    return 0;
}

inline int AgentsForTeamCount(int team) {
    int n = 0;
    for (int i = 0; i < kAgentCount; ++i) if (kAgents[i].team == team) ++n;
    return n;
}

} // namespace Skins
} // namespace Silenzio
