// Silenzio - Skins/SkinOffsets.cpp : signature resolution for the real skin runtime.

#include "Silenzio/Skins/SkinOffsets.h"

#include "Silenzio/Config/BuildOffsets.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <sstream>
#include <vector>

namespace Silenzio {
namespace Skins {

namespace {

struct Pattern {
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;
};

Pattern MakePattern(const char* text) {
    Pattern p;
    if (!text) return p;
    std::istringstream in(text);
    std::string tok;
    while (in >> tok) {
        if (tok == "?" || tok == "??") {
            p.bytes.push_back(0);
            p.mask.push_back(0);
            continue;
        }
        uint32_t value = 0;
        bool ok = !tok.empty();
        for (char c : tok) {
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<uint32_t>(c - 'A' + 10);
            else { ok = false; break; }
        }
        if (!ok) return Pattern{};
        p.bytes.push_back(static_cast<uint8_t>(value & 0xFF));
        p.mask.push_back(1);
    }
    return p;
}

// Returns absolute addresses of matches, up to maxMatches. Uses the already
// loaded module image; first literal byte is located with memchr.
std::vector<uintptr_t> FindAll(const std::vector<uint8_t>& image,
                               uintptr_t base,
                               const Pattern& pattern,
                               size_t maxMatches) {
    std::vector<uintptr_t> out;
    const size_t plen = pattern.bytes.size();
    if (plen == 0 || image.size() < plen) return out;

    size_t first = 0;
    while (first < plen && pattern.mask[first] == 0) ++first;
    const bool hasLiteral = first < plen;
    const size_t limit = image.size() - plen;

    size_t pos = 0;
    while (pos <= limit && out.size() < maxMatches) {
        size_t at = pos;
        if (hasLiteral) {
            const uint8_t* hit = static_cast<const uint8_t*>(std::memchr(
                image.data() + pos + first, pattern.bytes[first],
                (limit - pos) + 1));
            if (!hit) break;
            at = static_cast<size_t>(hit - image.data()) - first;
        }
        if (at > limit) break;

        bool ok = true;
        for (size_t j = 0; j < plen; ++j) {
            if (pattern.mask[j] && image[at + j] != pattern.bytes[j]) {
                ok = false;
                break;
            }
        }
        if (ok) out.push_back(base + at);
        pos = at + 1;
    }
    return out;
}

bool UniqueMatch(const std::vector<uint8_t>& image, uintptr_t base,
                 const char* sig, uintptr_t& outOff) {
    Pattern p = MakePattern(sig);
    if (p.bytes.empty()) return false;
    auto hits = FindAll(image, base, p, 2);
    if (hits.size() != 1) return false;
    outOff = hits[0] - base;
    return true;
}

bool AnyMatch(const std::vector<uint8_t>& image, uintptr_t base,
              const char* sig, uintptr_t& outOff) {
    Pattern p = MakePattern(sig);
    if (p.bytes.empty()) return false;
    auto hits = FindAll(image, base, p, 1);
    if (hits.empty()) return false;
    outOff = hits[0] - base;
    return true;
}

bool ReadBytes(const Memory::Process& proc, uintptr_t clientBase,
               const std::vector<uint8_t>& image,
               uintptr_t address, void* buffer, size_t size) {
    if (!buffer || size == 0) return false;
    if (proc.Read(address, buffer, size)) return true;
    if (address >= clientBase) {
        const size_t off = static_cast<size_t>(address - clientBase);
        if (off <= image.size() && size <= image.size() - off) {
            std::memcpy(buffer, image.data() + off, size);
            return true;
        }
    }
    return false;
}

template <typename T>
bool ReadValue(const Memory::Process& proc, uintptr_t clientBase,
               const std::vector<uint8_t>& image, uintptr_t address, T& out) {
    return ReadBytes(proc, clientBase, image, address, &out, sizeof(out));
}

bool CheckBytes(const uint8_t* code, size_t at, std::initializer_list<uint8_t> want) {
    size_t i = 0;
    for (uint8_t b : want) {
        if (code[at + i] != b) return false;
        ++i;
    }
    return true;
}

} // namespace

std::string SkinOffsets::Summary() const {
    std::ostringstream o;
    o << "weapon=" << (fnUpdateWeaponSkin && fnClearMaterials ? "yes" : "no")
      << " entityList=" << (dwEntityList ? "yes" : "no")
      << " controller=" << (dwLocalPlayerController ? "yes" : "no")
      << " viewmodel=" << (fnUpdateViewmodelSkin ? "yes" : "no")
      << " mesh=" << (fnSetMeshGroupMask ? "yes" : "no")
      << " knife=" << (HasKnives() ? "yes" : "no")
      << " gloves=" << (fnShowDefaultGloves || HasGloveLoading() ? "yes" : "no")
      << " agent=" << (HasAgents() ? "yes" : "no")
      << " input=" << (dwCSGOInput ? "yes" : "no");
    return o.str();
}

bool ResolveSkinOffsets(const Memory::Process& proc,
                        uintptr_t clientBase,
                        size_t clientSize,
                        SkinOffsets& out) {
    out = SkinOffsets{};
    if (!proc.IsAttached() || !clientBase || clientSize == 0) return false;

    // The reference scans the first 64 MB of client.dll for these signatures.
    const size_t scanSize = std::min<size_t>(clientSize, 0x4000000);
    std::vector<uint8_t> image(scanSize);
    if (!proc.Read(clientBase, image.data(), image.size())) return false;

    auto readRel32 = [&](size_t at) -> int32_t {
        int32_t v = 0;
        if (at + sizeof(v) <= image.size()) std::memcpy(&v, image.data() + at, sizeof(v));
        return v;
    };

    // ---- entity list global ---------------------------------------------------
    {
        uintptr_t off = 0;
        if (AnyMatch(image, clientBase,
                     "48 8B 0D ?? ?? ?? ?? 48 89 7C 24 ?? 8B FA C1 EB", off)) {
            const int64_t rva = static_cast<int64_t>(off) + 7 + readRel32(static_cast<size_t>(off) + 3);
            if (rva > 0 && static_cast<uint64_t>(rva) < clientSize)
                out.dwEntityList = static_cast<uintptr_t>(rva);
        }
        if (!out.dwEntityList) {
            for (uintptr_t candidate : bo::dwEntityListCandidates) {
                if (!candidate || candidate >= clientSize) continue;
                uintptr_t list = 0;
                if (proc.Read(clientBase + candidate, list) &&
                    list >= 0x10000 && (list & 7) == 0) {
                    out.dwEntityList = candidate;
                    break;
                }
            }
        }
    }

    // ---- local player controller global --------------------------------------
    {
        uintptr_t off = 0;
        if (AnyMatch(image, clientBase, "48 8B 05 ?? ?? ?? ?? 41 89 BE", off)) {
            const int64_t rva = static_cast<int64_t>(off) + 7 + readRel32(static_cast<size_t>(off) + 3);
            if (rva > 0 && static_cast<uint64_t>(rva) < clientSize)
                out.dwLocalPlayerController = static_cast<uintptr_t>(rva);
        }
    }

    // ---- game rules global ----------------------------------------------------
    {
        uintptr_t off = 0;
        if (AnyMatch(image, clientBase,
                     "48 89 1D ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 84 C0", off)) {
            const int64_t rva = static_cast<int64_t>(off) + 7 + readRel32(static_cast<size_t>(off) + 3);
            if (rva > 0 && static_cast<uint64_t>(rva) < clientSize)
                out.dwGameRules = static_cast<uintptr_t>(rva);
        }
        if (!out.dwGameRules) out.dwGameRules = so::kFallbackGameRulesRva;
    }

    // ---- CCSGOInput global (from the thirdperson command callback) ------------
    {
        Pattern p = MakePattern(
            "4C 8B 05 ?? ?? ?? ?? 41 8B 80 ?? ?? ?? ?? 85 C0 74 ?? FF C8 48 63 C8 49 8B 80 ?? ?? ?? ?? "
            "48 69 D1 ?? ?? ?? ?? 48 05 ?? ?? ?? ?? 48 03 C2 EB ?? 49 8D 80 ?? ?? ?? ?? 41 80 B8 ?? ?? ?? ?? 00");
        auto hits = FindAll(image, clientBase, p, 1);
        if (!hits.empty()) {
            const uintptr_t off = hits[0] - clientBase;
            if (off + 128 <= image.size()) {
                const uint8_t* code = image.data() + off;
                bool ok = CheckBytes(code, 0, { 0x4C, 0x8B, 0x05 }) &&
                          CheckBytes(code, 48, { 0x49, 0x8D, 0x80 }) &&
                          CheckBytes(code, 55, { 0x41, 0x80, 0xB8 }) &&
                          CheckBytes(code, 104, { 0xF3, 0x41, 0x0F, 0x11, 0x88 });
                if (ok) {
                    int32_t disp = 0;
                    std::memcpy(&disp, code + 3, sizeof(disp));
                    const int64_t rva = static_cast<int64_t>(off) + 7 + disp;
                    if (rva > 0 && static_cast<uint64_t>(rva) < clientSize)
                        out.dwCSGOInput = static_cast<uintptr_t>(rva);
                }
            }
        }
    }

    // ---- RegenerateWeaponSkins => clearMaterials / updateWeaponSkin -----------
    {
        uintptr_t fnOff = 0;
        if (UniqueMatch(image, clientBase,
                        "48 83 EC ?? E8 ?? ?? ?? ?? 48 85 C0 0F 84 ?? ?? ?? ?? 48 8B 10", fnOff)) {
            const uintptr_t fn = clientBase + fnOff;
            out.fnRegenerateWeaponSkins = fnOff;

            uint8_t code[24]{};
            if (ReadBytes(proc, clientBase, image, fn + 0x72, code, sizeof(code)) &&
                CheckBytes(code, 0, { 0x48, 0x8D, 0x8B }) && code[7] == 0xB2 &&
                code[9] == 0xE8 && CheckBytes(code, 14, { 0x33, 0xD2, 0x48, 0x8B, 0xCB, 0xE8 })) {
                int32_t owner = 0, clearRel = 0, updateRel = 0;
                std::memcpy(&owner, code + 3, sizeof(owner));
                std::memcpy(&clearRel, code + 10, sizeof(clearRel));
                std::memcpy(&updateRel, code + 20, sizeof(updateRel));
                const uintptr_t clearAbs = fn + 0x72 + 14 + clearRel;
                const uintptr_t updateAbs = fn + 0x72 + 24 + updateRel;

                uint8_t clearCode[0x100]{};
                std::ptrdiff_t materials = 0, pending = 0;
                if (ReadBytes(proc, clientBase, image, clearAbs, clearCode, sizeof(clearCode))) {
                    for (size_t i = 0; i + 7 <= sizeof(clearCode); ++i) {
                        if (!materials && clearCode[i] == 0x48 && clearCode[i + 1] == 0x8B &&
                            clearCode[i + 2] == 0xB7) {
                            int32_t v = 0;
                            std::memcpy(&v, clearCode + i + 3, sizeof(v));
                            materials = v;
                        }
                        if (!pending && clearCode[i] == 0x4C && clearCode[i + 1] == 0x63 &&
                            clearCode[i + 2] == 0x87) {
                            int32_t v = 0;
                            std::memcpy(&v, clearCode + i + 3, sizeof(v));
                            pending = v;
                        }
                    }
                }

                if (owner && materials && pending) {
                    out.compositeOwner = static_cast<uintptr_t>(owner);
                    out.compositeMaterials = static_cast<uintptr_t>(materials);
                    out.compositePending = static_cast<uintptr_t>(pending);
                    if (clearAbs >= clientBase && clearAbs < clientBase + clientSize)
                        out.fnClearMaterials = clearAbs - clientBase;
                    if (updateAbs >= clientBase && updateAbs < clientBase + clientSize)
                        out.fnUpdateWeaponSkin = updateAbs - clientBase;
                }
            }
        }
    }

    // ---- first-person skin update (optional) ----------------------------------
    {
        uintptr_t off = 0;
        if (UniqueMatch(image, clientBase,
                        "48 89 5C 24 20 55 48 8D 6C 24 ?? 48 81 EC ?? ?? ?? ?? 80 B9 ?? ?? ?? ?? 00 "
                        "48 8B D9 0F 85 ?? ?? ?? ?? 48 8D 55 ?? 48 89 B4 24 ?? ?? ?? ?? C6 81",
                        off)) {
            out.fnUpdateViewmodelSkin = off;
            int32_t built = 0;
            if (proc.Read(clientBase + off + 20, built))
                out.viewmodelSkinBuilt = static_cast<uintptr_t>(built);
            else
                out.viewmodelSkinBuilt = so::kFallbackViewmodelBuilt;
        }
    }

    // ---- mesh group mask (optional) -------------------------------------------
    {
        uintptr_t off = 0;
        if (UniqueMatch(image, clientBase,
                        "48 89 5C 24 ?? 48 89 74 24 ?? 57 48 83 EC ?? 48 8D 99 ?? ?? ?? ?? 48 8B 71",
                        off)) {
            out.fnSetMeshGroupMask = off;
        }
    }

    // ---- SetModel (agents + knife model; optional) ----------------------------
    {
        uintptr_t off = 0;
        if (UniqueMatch(image, clientBase,
                        "40 53 48 83 EC ?? 48 8B D9 4C 8B C2 48 8B 0D ?? ?? ?? ?? 48 8D 54 24",
                        off)) {
            out.fnSetModel = off;
        }
    }

    // ---- OnSubclassIDChanged (knives; optional) -------------------------------
    {
        uintptr_t off = 0;
        if (UniqueMatch(image, clientBase,
                        "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 83 BB ?? ?? ?? ?? 00 74 ?? "
                        "48 8B 03 BA 01 00 00 00",
                        off)) {
            out.fnSubclassChanged = off;
        }
    }

    // ---- glove code: helper offset, removal patch, ShowDefaultGloves, preload -
    {
        uintptr_t off = 0;
        if (UniqueMatch(image, clientBase,
                        "48 8D 8B ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8B B3",
                        off)) {
            uint8_t call[12]{};
            if (ReadBytes(proc, clientBase, image, clientBase + off, call, sizeof(call))) {
                int32_t helper = 0, applyRel = 0;
                std::memcpy(&helper, call + 3, sizeof(helper));
                std::memcpy(&applyRel, call + 8, sizeof(applyRel));
                if (helper) out.gloveHelper = static_cast<uintptr_t>(helper);

                const uintptr_t applyAbs = clientBase + off + 12 + applyRel;
                if (applyAbs >= clientBase && applyAbs < clientBase + clientSize) {
                    std::vector<uint8_t> code(0x1000);
                    if (ReadBytes(proc, clientBase, image, applyAbs, code.data(), code.size())) {
                        for (size_t i = 0; i + 13 < code.size(); ++i) {
                            const uint8_t* c = code.data() + i;
                            if (c[0] != 0xE8 || c[5] != 0x84 || c[6] != 0xC0 || c[7] != 0x74)
                                continue;
                            const uint8_t* cmp = c[9] == 0x41 ? c + 10 : c + 9;
                            const bool compares = (cmp[0] == 0x80 || cmp[0] == 0x38) &&
                                                  (cmp[1] & 0xC0) == 0x80;
                            if (!compares) continue;
                            out.gloveRemoveJump = applyAbs + i + 7 - clientBase;
                            break;
                        }

                        for (size_t i = 0; i + 10 <= code.size(); ++i) {
                            const uint8_t* c = code.data() + i;
                            if (c[0] != 0xB2 || c[1] != 0x01 ||
                                (c[2] != 0x48 && c[2] != 0x49) || c[3] != 0x8B ||
                                (c[4] & 0xF8) != 0xC8 || c[5] != 0xE8)
                                continue;
                            int32_t rel = 0;
                            std::memcpy(&rel, c + 6, sizeof(rel));
                            const uintptr_t target = applyAbs + i + 10 + rel;
                            if (target >= clientBase && target < clientBase + clientSize)
                                out.fnShowDefaultGloves = target - clientBase;
                            break;
                        }

                        for (size_t i = 0; i + 14 <= code.size(); ++i) {
                            const uint8_t* c = code.data() + i;
                            const bool compares = (c[0] == 0x80 && c[1] == 0x38 && c[2] == 0x00) ||
                                                  (c[0] == 0x44 && c[1] == 0x38 && c[2] == 0x28);
                            if (!compares || c[3] != 0x0F || c[4] != 0x84 || c[9] != 0xE8)
                                continue;
                            int32_t rel = 0;
                            std::memcpy(&rel, c + 10, sizeof(rel));
                            const uintptr_t shouldPrecache = applyAbs + i + 14 + rel;
                            uint8_t flag[8]{};
                            if (!ReadBytes(proc, clientBase, image, shouldPrecache, flag, sizeof(flag)))
                                continue;
                            if (flag[0] == 0x0F && flag[1] == 0xB6 && flag[2] == 0x05 && flag[7] == 0xC3) {
                                int32_t disp = 0;
                                std::memcpy(&disp, flag + 3, sizeof(disp));
                                const uintptr_t flagAbs = shouldPrecache + 7 + disp;
                                if (flagAbs >= clientBase && flagAbs < clientBase + clientSize)
                                    out.precacheGlovesFlag = flagAbs - clientBase;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }

    out.coreOk = out.fnUpdateWeaponSkin != 0 && out.fnClearMaterials != 0 &&
                 out.compositeMaterials != 0 && out.compositePending != 0 &&
                 out.dwEntityList != 0 && out.dwLocalPlayerController != 0;
    return out.coreOk;
}

} // namespace Skins
} // namespace Silenzio
