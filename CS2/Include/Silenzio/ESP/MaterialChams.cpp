// Silenzio - ESP/MaterialChams.cpp : external CS2 material chams (DrawArray hook).
//
// Self-contained port of Keydak/cs2-external-esp's MaterialChams adapted to the
// public Silenzio::MatChams API. Only Silenzio::Memory::Process is used for
// process access; every signature / field offset is resolved at Init time.

#include "Silenzio/ESP/MaterialChams.h"
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Config/BuildOffsets.h"
#include "Silenzio/Misc/GameState.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <tlhelp32.h>

namespace Silenzio {
namespace MatChams {
namespace {

constexpr std::chrono::milliseconds POLL(20);
constexpr std::chrono::milliseconds MATERIAL_SETTLE(250);
constexpr std::chrono::milliseconds STALE_UPDATE(1500);
constexpr std::chrono::seconds CALIBRATE_TELL(15);
constexpr int MAX_FAILURES = 3;

// Page of the DrawArray hook: our data, the table of scene objects, the stub.
constexpr size_t PAGE_SIZE = 0x2000;
constexpr uintptr_t PAGE_MAGIC = 0x00;      // uint64
constexpr uintptr_t PAGE_ORIGINAL = 0x08;   // uint64, DrawArray of the game
constexpr uintptr_t DATA_OWNER = 0x10;      // int32, mesh field holding its scene object, -1 unknown
constexpr uintptr_t DATA_ENABLED = 0x14;    // uint32
constexpr uintptr_t DATA_COUNT = 0x18;      // uint32 entries of the table
constexpr uintptr_t DATA_GLOW = 0x20;       // CMaterial2* the glow of the game draws models in
constexpr uintptr_t DATA_MATERIALS = 0x80;  // CMaterial2*[14] by slot, 0 leaves the mesh's own material
constexpr uintptr_t DATA_VOTES = 0x40;      // uint32[8], fields whose pointer is in the table
constexpr uintptr_t TABLE = 0x200;          // { scene object, class } each
constexpr size_t TABLE_ENTRY = 0x10;
constexpr size_t MAX_ENTRIES = 192;
constexpr uintptr_t STUB = 0x1000;
constexpr uint64_t MAGIC = 0x534D4148435441ADull;
constexpr int OWNER_FIELDS = 8;
constexpr int SLOT_COUNT = 15;
constexpr int BURST_SLOT = 14;
constexpr int MAX_MAKE = 4;
constexpr uint32_t NO_HIDDEN = 0x100;
constexpr uint32_t SKIP = 0x200;
constexpr uint32_t SOUND_BURST = 0x400;

// Stack layout of the DrawArray stub.
constexpr int32_t ARGS = 0xC0;
constexpr uint8_t SAVED = 0x40;

// Mesh array layout of DrawArray (reference offsets::materials).
constexpr int32_t kMeshStride = 0x70;     // one mesh of the array
constexpr uint8_t kMeshMaterial = 0x20;   // CMaterial2* it is drawn with

// Page of one material making: code, texts, names, results, KeyValues3 contexts.
constexpr size_t MAKE_SIZE = 0x8000;
constexpr uintptr_t MAKE_TEXTS = 0x800;
constexpr size_t TEXT_SIZE = 0x600;
constexpr uintptr_t MAKE_NAMES = 0x2000;
constexpr uintptr_t MAKE_EMPTY = 0x2100;
constexpr uintptr_t MAKE_OUT = 0x2140;
constexpr uintptr_t MAKE_ERRORS = 0x2180;
constexpr uintptr_t MAKE_CONTEXTS = 0x3000;
constexpr size_t CONTEXT_SIZE = 0x1400;
static_assert(MAKE_CONTEXTS + 4 * CONTEXT_SIZE <= MAKE_SIZE, "material page overflow");
static_assert(CONTEXT_SIZE >= 0x1220, "KV3 context does not fit");

constexpr const char* LOAD_KV3 =
    "?LoadKV3@@YA_NPEAVKeyValues3@@PEAVCUtlString@@PEBDAEBUKV3ID_t@@2I@Z";

// Reference patterns (spaces, '??' wildcards).
constexpr const char* SIG_DRAW_ARRAY =
    "48 8B C4 48 89 50 10 48 89 48 08 53 56 41 57 48 81 EC ?? ?? ?? ?? 49 63 F1 49 8B D8 4C 8B FA 83 FE 01";
constexpr const char* SIG_CREATE_MATERIAL =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 81 EC ?? ?? ?? ?? "
    "48 8B 05 ?? ?? ?? ?? 48 8B F2 BA ?? ?? ?? ?? 4D 8B F1 49 8B E8";
constexpr const char* SIG_KV3_LOAD =
    "48 8D 8D ?? ?? ?? ?? 45 33 F6 33 D2 4C 89 B5 ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8D 8D ?? ?? ?? ?? E8 ?? ?? ?? ?? 44 89 74 24 28 4C 8D 0D";
constexpr const char* SIG_CHAMS_SCENE_NODE =
    "48 89 5C 24 08 57 48 83 EC 40 48 8B B9 ?? ?? ?? ?? 48 8B D9 48 85 FF 0F 84";
constexpr const char* SIG_CHAMS_SCENE_LIST =
    "3B 51 ?? 7C 03 33 C0 C3 48 8B 41 ?? 48 8B 0D ?? ?? ?? ?? 48 63 D2 48 8B 14 D0 E9";
constexpr const char* SIG_CHAMS_SCENE_OBJECT =
    "48 85 D2 75 03 33 C0 C3 48 8B 42 ?? C3";
constexpr const char* SIG_GLOW_MATERIAL =
    "48 8B 05 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B 30 48 8B 83";
constexpr const char* SIG_THIRD_PERSON =
    "4C 8B 05 ?? ?? ?? ?? 41 8B 80 ?? ?? ?? ?? 85 C0 74 ?? FF C8 48 63 C8 49 8B 80 ?? ?? ?? ?? "
    "48 69 D1 ?? ?? ?? ?? 48 05 ?? ?? ?? ?? 48 03 C2 EB ?? 49 8D 80 ?? ?? ?? ?? 41 80 B8 ?? ?? ?? ?? 00";

// Reference field offsets used by target / weapon / first-person expansion.
constexpr uintptr_t kOffMyWeapons = 0x48;        // CPlayer_WeaponServices (count) + 8 = handle pointer
constexpr uintptr_t kOffHudModelArms = 0x1DA8;   // C_CSPlayerPawn
constexpr uintptr_t kOffNodeChild = 0x40;        // CGameSceneNode
constexpr uintptr_t kOffNodeNextSibling = 0x48;  // CGameSceneNode
constexpr uintptr_t kOffNodeOwner = 0x30;        // CGameSceneNode -> CEntityInstance*
constexpr uintptr_t kOffOwnerEntity = 0x520;     // C_BaseEntity

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::vector<uint8_t> ParsePattern(const char* text) {
    std::vector<uint8_t> out;
    if (!text) return out;
    const char* p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
        if (!*p) break;
        const char* start = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') ++p;
        const size_t len = static_cast<size_t>(p - start);
        if (len == 1 && start[0] == '?') {
            out.push_back(0);
            continue;
        }
        if (len == 2 && start[0] == '?' && start[1] == '?') {
            out.push_back(0);
            continue;
        }
        if (len != 2) return {};
        const int hi = HexDigit(start[0]);
        const int lo = HexDigit(start[1]);
        if (hi < 0 || lo < 0) return {};
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return out;
}

// Finds all matches of a reference pattern inside [base, base + size). Byte 0 in
// the parsed pattern is a wildcard, matching Process::FindSignature's convention.
std::vector<uintptr_t> ScanPattern(const Memory::Process& proc, uintptr_t base, size_t size, const char* text) {
    std::vector<uintptr_t> matches;
    const std::vector<uint8_t> pattern = ParsePattern(text);
    const size_t plen = pattern.size();
    if (!base || !size || plen == 0 || size < plen) return matches;

    constexpr size_t CHUNK = 1u << 20;
    const size_t overlap = plen - 1;
    std::vector<uint8_t> buffer(CHUNK + overlap);

    size_t anchor = 0;
    while (anchor < plen && pattern[anchor] == 0) ++anchor;
    if (anchor >= plen) anchor = 0;

    for (size_t offset = 0; offset < size; offset += CHUNK) {
        const size_t remaining = size - offset;
        const size_t want = std::min(CHUNK + overlap, remaining);
        if (!proc.Read(base + offset, buffer.data(), want)) continue;
        if (remaining < plen) continue;

        const size_t limit = std::min(CHUNK, remaining - plen + 1);
        for (size_t i = 0; i < limit; ++i) {
            if (pattern[anchor] != 0 && buffer[i + anchor] != pattern[anchor]) continue;
            bool ok = true;
            for (size_t j = 0; j < plen; ++j) {
                if (pattern[j] != 0 && buffer[i + j] != pattern[j]) {
                    ok = false;
                    break;
                }
            }
            if (ok) matches.push_back(base + offset + i);
        }
    }
    return matches;
}

// The unique pointer to DrawArray inside the scenesystem module is its vtable entry.
// If it points at our stub (left by an earlier run), find that stale entry too.
bool FindDrawArrayEntry(const Memory::Process& proc, uintptr_t sceneBase, size_t sceneSize,
                        uintptr_t fnDrawArray, uintptr_t& outEntry) {
    constexpr size_t CHUNK = 1u << 20;
    std::vector<uint8_t> buffer(CHUNK);
    std::vector<uintptr_t> found;

    for (size_t offset = 0; offset < sceneSize; offset += CHUNK) {
        const size_t want = std::min(CHUNK, sceneSize - offset);
        if (!proc.Read(sceneBase + offset, buffer.data(), want)) continue;
        for (size_t i = 0; i + sizeof(uintptr_t) <= want; i += sizeof(uintptr_t)) {
            uintptr_t value = 0;
            std::memcpy(&value, &buffer[i], sizeof(value));
            if (value == fnDrawArray) found.push_back(sceneBase + offset + i);
        }
    }

    if (found.size() == 1) {
        outEntry = found[0];
        return true;
    }
    if (!found.empty()) return false; // ambiguous

    for (size_t offset = 0; offset < sceneSize; offset += CHUNK) {
        const size_t want = std::min(CHUNK, sceneSize - offset);
        if (!proc.Read(sceneBase + offset, buffer.data(), want)) continue;
        for (size_t i = 0; i + sizeof(uintptr_t) <= want; i += sizeof(uintptr_t)) {
            uintptr_t value = 0;
            std::memcpy(&value, &buffer[i], sizeof(value));
            if ((value & 0xFFF) != (STUB & 0xFFF)) continue;
            if (value < 0x10000) continue;
            if (value >= sceneBase && value < sceneBase + sceneSize) continue;

            const uintptr_t page = value - STUB;
            uint64_t magic = 0;
            uintptr_t original = 0;
            if (proc.Read(page + PAGE_MAGIC, magic) && magic == MAGIC &&
                proc.Read(page + PAGE_ORIGINAL, original) && original == fnDrawArray) {
                outEntry = sceneBase + offset + i;
                return true;
            }
        }
    }
    return false;
}

bool LooksLikeEntityList(const Memory::Process& proc, uintptr_t entityList) {
    if (!entityList || (entityList & 7u) != 0 || entityList < 0x10000) return false;
    for (uint32_t i = 1; i < 64; ++i) {
        uintptr_t chunk = 0;
        if (!proc.Read(entityList + bo::entityList_listOffset +
                          8 * static_cast<uintptr_t>(i >> 9), chunk) ||
            !chunk || (chunk & 7u) != 0 || chunk < 0x10000)
            continue;

        uintptr_t controller = 0;
        if (!proc.Read(chunk + bo::entityList_entryStride *
                                   static_cast<uintptr_t>(i & 0x1FF), controller) ||
            !controller)
            continue;

        uint32_t handle = 0;
        if (!proc.Read(controller + bo::m_hPlayerPawn, handle) || !handle || handle == 0xFFFFFFFFu)
            continue;

        uintptr_t pawnChunk = 0;
        if (!proc.Read(entityList + bo::entityList_listOffset +
                           8 * static_cast<uintptr_t>((handle & 0x7FFF) >> 9), pawnChunk) ||
            !pawnChunk)
            continue;

        uintptr_t pawn = 0;
        if (!proc.Read(pawnChunk + bo::entityList_entryStride *
                                      static_cast<uintptr_t>(handle & 0x1FF), pawn) ||
            !pawn)
            continue;

        int32_t health = -1;
        if (proc.Read(pawn + bo::m_iHealth, health) && health >= 0 && health <= 100)
            return true;
    }
    return false;
}

std::string Format(const char* fmt, ...) {
    char stackBuffer[4096];
    va_list ap;
    va_start(ap, fmt);
    const int needed = std::vsnprintf(stackBuffer, sizeof(stackBuffer), fmt, ap);
    va_end(ap);
    if (needed <= 0) return {};
    if (static_cast<size_t>(needed) < sizeof(stackBuffer))
        return std::string(stackBuffer, static_cast<size_t>(needed));

    const size_t total = static_cast<size_t>(needed);
    std::vector<char> heap(total + 1);
    va_start(ap, fmt);
    std::vsnprintf(heap.data(), heap.size(), fmt, ap);
    va_end(ap);
    return std::string(heap.data(), total);
}

// Small x64 assembler for the stubs.
struct Code {
    std::vector<uint8_t> bytes;

    void put(std::initializer_list<uint8_t> list) { bytes.insert(bytes.end(), list); }
    void put32(int32_t value) {
        const uint32_t v = static_cast<uint32_t>(value);
        for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<uint8_t>(v >> (i * 8)));
    }
    void put64(uint64_t value) {
        for (int i = 0; i < 8; ++i) bytes.push_back(static_cast<uint8_t>(value >> (i * 8)));
    }
    size_t size() const { return bytes.size(); }

    size_t jump(std::initializer_list<uint8_t> opcode) {
        put(opcode);
        put32(0);
        return size();
    }
    void land(size_t jumpEnd) {
        const int32_t rel = static_cast<int32_t>(size() - jumpEnd);
        std::memcpy(&bytes[jumpEnd - 4], &rel, 4);
    }
    void back(std::initializer_list<uint8_t> opcode, size_t label) {
        put(opcode);
        const int64_t rel = static_cast<int64_t>(label) - static_cast<int64_t>(size() + 4);
        put32(static_cast<int32_t>(rel));
    }
};

// Main-thread job runner through the CCSGOInput vtable copy hook (with a remote
// thread fallback when the hook is unavailable).
namespace gt {
enum JobState : uint32_t {
    JOB_IDLE = 0,
    JOB_QUEUED = 1,
    JOB_RUNNING = 2,
    JOB_DONE = 3,
};
constexpr uintptr_t JOB_STATE = 0x00;
constexpr uintptr_t JOB_FUNCTION = 0x08;
constexpr uintptr_t PAGE_VTABLE = 0x10;
constexpr uintptr_t PAGE_MAGIC = 0x18;
constexpr uint64_t MAGIC = 0x4854474D41474543ull; // "CEGAMGTH"
constexpr uintptr_t JOB_THREAD = 0x20;
constexpr uintptr_t JOB_NOTHING = 0x30;
constexpr uintptr_t COMMON_STUB = 0x40;
constexpr uintptr_t ENTRY_STUBS = 0x100;
constexpr size_t ENTRY_STUB_SIZE = 16;
constexpr size_t MAX_ENTRIES = 512;
constexpr size_t PAGE_SIZE = 0x4000;
} // namespace gt

class MainThread {
public:
    MainThread() = default;
    MainThread(const MainThread&) = delete;
    MainThread& operator=(const MainThread&) = delete;

    bool Ensure(const Memory::Process& proc, uintptr_t clientBase, size_t clientSize, uintptr_t inputGlobal) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!proc.IsAttached() || !clientBase || !clientSize) return false;
        const DWORD pid = proc.Pid();
        if (pid != procPid_ || clientBase != clientBase_ || inputGlobal != inputGlobal_)
            ResetLocked();
        procPid_ = pid;
        clientBase_ = clientBase;
        clientSize_ = clientSize;
        inputGlobal_ = inputGlobal;
        RetryInstallLocked(proc);
        return installed_;
    }

    bool Call(const Memory::Process& proc, uintptr_t function, DWORD timeoutMs) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!function || !proc.IsAttached()) return false;

        if (installed_ || (proc.Pid() == procPid_ && inputGlobal_ != 0))
            RetryInstallLocked(proc);

        // Without the hook run the function on a thread of its own.
        if (!installed_)
            return proc.CallRemote(function, 0, timeoutMs);

        uintptr_t currentVtable = 0;
        if (!proc.Read(object_, currentVtable) || currentVtable != copy_) {
            // The game put its own vtable back: allow a later retry, do not call.
            ResetHookFieldsLocked();
            nextInstall_ = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            return false;
        }

        if (!WaitIdleLocked(proc, timeoutMs))
            return false;

        const uintptr_t fn = function;
        const uint32_t queued = gt::JOB_QUEUED;
        if (!proc.Write(page_ + gt::JOB_FUNCTION, &fn, sizeof(fn)) ||
            !proc.Write(page_ + gt::JOB_STATE, &queued, sizeof(queued)))
            return false;

        if (!WaitIdleLocked(proc, timeoutMs)) {
            const uintptr_t nothing = page_ + gt::JOB_NOTHING;
            proc.Write(page_ + gt::JOB_FUNCTION, &nothing, sizeof(nothing));
            return false;
        }
        return true;
    }

    void Shutdown(const Memory::Process& proc) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (installed_ && proc.IsAttached() && proc.Pid() == procPid_) {
            WaitIdleLocked(proc, 500);
            uintptr_t current = 0;
            if (object_ && proc.Read(object_, current) && current == copy_)
                proc.Write(object_, &vtable_, sizeof(vtable_));
        }
        ResetLocked();
    }

    void Reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        ResetLocked();
    }

private:
    void ResetHookFieldsLocked() {
        installed_ = false;
        page_ = 0;
        object_ = 0;
        vtable_ = 0;
        copy_ = 0;
        entries_.clear();
    }

    void ResetLocked() {
        ResetHookFieldsLocked();
        procPid_ = 0;
        clientBase_ = 0;
        clientSize_ = 0;
        inputGlobal_ = 0;
        nextInstall_ = {};
    }

    void RetryInstallLocked(const Memory::Process& proc) {
        if (installed_ || !proc.IsAttached() || !clientBase_ || !clientSize_ || !inputGlobal_)
            return;
        const auto now = std::chrono::steady_clock::now();
        if (now < nextInstall_)
            return;
        nextInstall_ = now + std::chrono::seconds(5);
        InitLocked(proc);
    }

    bool WaitIdleLocked(const Memory::Process& proc, DWORD timeoutMs) {
        if (!page_) return true;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (true) {
            uint32_t state = gt::JOB_IDLE;
            if (!proc.Read(page_ + gt::JOB_STATE, state)) return false;
            if (state == gt::JOB_DONE) {
                const uint32_t idle = gt::JOB_IDLE;
                proc.Write(page_ + gt::JOB_STATE, &idle, sizeof(idle));
                return true;
            }
            if (state == gt::JOB_IDLE) return true;
            if (std::chrono::steady_clock::now() >= deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    uint32_t FindMainThreadLocked(const Memory::Process& proc) const {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return 0;

        THREADENTRY32 entry{};
        entry.dwSize = sizeof(entry);
        const DWORD pid = proc.Pid();
        uint32_t result = 0;
        ULONGLONG earliest = std::numeric_limits<ULONGLONG>::max();

        if (Thread32First(snapshot, &entry)) {
            do {
                if (entry.th32OwnerProcessID != pid) continue;
                HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
                if (!thread) continue;
                FILETIME created{}, exited{}, kernel{}, user{};
                if (GetThreadTimes(thread, &created, &exited, &kernel, &user)) {
                    const ULONGLONG time =
                        (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
                    if (time < earliest) {
                        earliest = time;
                        result = entry.th32ThreadID;
                    }
                }
                CloseHandle(thread);
            } while (Thread32Next(snapshot, &entry));
        }
        CloseHandle(snapshot);
        return result;
    }

    uintptr_t FindLeftoverVtableLocked(const Memory::Process& proc, uintptr_t copy,
                                       uintptr_t client, size_t imageSize) const {
        constexpr size_t TABLE = gt::ENTRY_STUBS + gt::MAX_ENTRIES * gt::ENTRY_STUB_SIZE + sizeof(uintptr_t);
        if (copy < TABLE) return 0;
        const uintptr_t page = copy - TABLE;

        uint64_t magic = 0;
        if (proc.Read(page + gt::PAGE_MAGIC, magic) && magic == gt::MAGIC) {
            uintptr_t real = 0;
            if (proc.Read(page + gt::PAGE_VTABLE, real)) return real;
            return 0;
        }

        uint8_t stub[10]{};
        uintptr_t firstEntry = 0;
        if (!proc.Read(copy, firstEntry)) return 0;
        if (!proc.Read(firstEntry, stub, sizeof(stub))) return 0;
        if (stub[0] != 0x48 || stub[1] != 0xB8) return 0;

        uintptr_t first = 0;
        std::memcpy(&first, &stub[2], sizeof(first));
        uintptr_t rtti = 0;
        if (!proc.Read(copy - sizeof(uintptr_t), rtti)) return 0;

        constexpr size_t CHUNK = 1u << 20;
        std::vector<uint8_t> buffer(CHUNK + sizeof(uintptr_t) * 2);
        for (size_t offset = 0; offset < imageSize; offset += CHUNK) {
            const size_t size = std::min(buffer.size(), imageSize - offset);
            if (!proc.Read(client + offset, buffer.data(), size)) continue;
            for (size_t i = 0; i + sizeof(uintptr_t) * 2 <= size; i += sizeof(uintptr_t)) {
                uintptr_t a = 0;
                uintptr_t b = 0;
                std::memcpy(&a, &buffer[i], sizeof(a));
                std::memcpy(&b, &buffer[i + sizeof(uintptr_t)], sizeof(b));
                if (a == rtti && b == first)
                    return client + offset + i + sizeof(uintptr_t);
            }
        }
        return 0;
    }

    void InitLocked(const Memory::Process& proc) {
        if (installed_ || !proc.IsAttached() || !clientBase_ || !clientSize_ || !inputGlobal_)
            return;

        uintptr_t object = 0;
        if (!proc.Read(inputGlobal_, object) || !object) return;
        uintptr_t vtable = 0;
        if (!proc.Read(object, vtable) || !vtable) return;

        const auto inClient = [&](uintptr_t address) {
            return address >= clientBase_ && address < clientBase_ + clientSize_;
        };

        if (!inClient(vtable)) {
            const uintptr_t real = FindLeftoverVtableLocked(proc, vtable, clientBase_, clientSize_);
            if (!real) return;
            vtable = real;
        }
        if (!vtable || !inClient(vtable)) return;

        std::vector<uintptr_t> entries;
        for (size_t i = 0; i < gt::MAX_ENTRIES; ++i) {
            uintptr_t entry = 0;
            if (!proc.Read(vtable + i * sizeof(uintptr_t), entry) || !inClient(entry)) break;
            entries.push_back(entry);
        }

        const uint32_t mainThread = FindMainThreadLocked(proc);
        if (entries.empty() || !mainThread) return;

        const uintptr_t page = proc.AllocateRemote(gt::PAGE_SIZE, PAGE_EXECUTE_READWRITE);
        if (!page) return;

        std::vector<uint8_t> code(gt::PAGE_SIZE, 0xCC);
        auto put = [&](size_t& at, std::initializer_list<uint8_t> bytes) {
            for (const uint8_t b : bytes) code[at++] = b;
        };
        auto put32 = [&](size_t& at, uint32_t value) {
            for (int i = 0; i < 4; ++i) code[at++] = static_cast<uint8_t>(value >> (i * 8));
        };
        auto put64 = [&](size_t& at, uint64_t value) {
            for (int i = 0; i < 8; ++i) code[at++] = static_cast<uint8_t>(value >> (i * 8));
        };

        // Job header
        size_t at = gt::JOB_STATE;
        put32(at, gt::JOB_IDLE);
        at = gt::JOB_THREAD;
        put32(at, mainThread);
        at = gt::PAGE_VTABLE;
        put64(at, static_cast<uint64_t>(vtable));
        at = gt::PAGE_MAGIC;
        put64(at, gt::MAGIC);
        at = gt::JOB_NOTHING;
        put(at, { 0x31, 0xC0, 0xC3 });

        // Common stub: rax holds the real function. Keeps argument registers/XMM.
        at = gt::COMMON_STUB;
        put(at, { 0x50 });
        put(at, { 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53 });
        put(at, { 0x48, 0x83, 0xEC, 0x60 });
        put(at, { 0xF3, 0x0F, 0x7F, 0x44, 0x24, 0x20 });
        put(at, { 0xF3, 0x0F, 0x7F, 0x4C, 0x24, 0x30 });
        put(at, { 0xF3, 0x0F, 0x7F, 0x54, 0x24, 0x40 });
        put(at, { 0xF3, 0x0F, 0x7F, 0x5C, 0x24, 0x50 });
        put(at, { 0x49, 0xBB }); put64(at, static_cast<uint64_t>(page));
        put(at, { 0x65, 0x8B, 0x04, 0x25, 0x48, 0x00, 0x00, 0x00 });
        put(at, { 0x41, 0x3B, 0x43, static_cast<uint8_t>(gt::JOB_THREAD) });
        put(at, { 0x75 }); const size_t skipThread = at++;
        put(at, { 0xB8 }); put32(at, gt::JOB_QUEUED);
        put(at, { 0xB9 }); put32(at, gt::JOB_RUNNING);
        put(at, { 0xF0, 0x41, 0x0F, 0xB1, 0x0B });
        put(at, { 0x75 }); const size_t skipJob = at++;
        put(at, { 0x49, 0x8B, 0x43, static_cast<uint8_t>(gt::JOB_FUNCTION) });
        put(at, { 0xFF, 0xD0 });
        put(at, { 0x49, 0xBB }); put64(at, static_cast<uint64_t>(page));
        put(at, { 0x41, 0xC7, 0x03 }); put32(at, gt::JOB_DONE);

        const size_t done = at;
        code[skipThread] = static_cast<uint8_t>(done - (skipThread + 1));
        code[skipJob] = static_cast<uint8_t>(done - (skipJob + 1));

        put(at, { 0xF3, 0x0F, 0x6F, 0x44, 0x24, 0x20 });
        put(at, { 0xF3, 0x0F, 0x6F, 0x4C, 0x24, 0x30 });
        put(at, { 0xF3, 0x0F, 0x6F, 0x54, 0x24, 0x40 });
        put(at, { 0xF3, 0x0F, 0x6F, 0x5C, 0x24, 0x50 });
        put(at, { 0x48, 0x83, 0xC4, 0x60 });
        put(at, { 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59 });
        put(at, { 0xC3 });

        if (at > gt::ENTRY_STUBS) {
            proc.FreeRemote(page);
            return;
        }

        for (size_t i = 0; i < entries.size(); ++i) {
            at = gt::ENTRY_STUBS + i * gt::ENTRY_STUB_SIZE;
            put(at, { 0x48, 0xB8 });
            put64(at, static_cast<uint64_t>(entries[i]));
            put(at, { 0xE9 });
            put32(at, static_cast<uint32_t>(static_cast<int32_t>(
                            gt::COMMON_STUB - static_cast<int64_t>(at + 4))));
        }

        const size_t table = gt::ENTRY_STUBS + gt::MAX_ENTRIES * gt::ENTRY_STUB_SIZE;
        at = table;
        uintptr_t rtti = 0;
        if (!proc.Read(vtable - sizeof(uintptr_t), rtti)) rtti = 0;
        put64(at, static_cast<uint64_t>(rtti));
        const size_t first = at;
        for (size_t i = 0; i < entries.size(); ++i)
            put64(at, static_cast<uint64_t>(page + gt::ENTRY_STUBS + i * gt::ENTRY_STUB_SIZE));

        if (at > gt::PAGE_SIZE) {
            proc.FreeRemote(page);
            return;
        }

        if (!proc.Write(page, code.data(), code.size())) {
            proc.FreeRemote(page);
            return;
        }
        FlushInstructionCache(proc.Handle(), reinterpret_cast<void*>(page), code.size());

        const uintptr_t copy = page + first;
        if (!proc.Write(object, &copy, sizeof(copy))) {
            proc.FreeRemote(page);
            return;
        }

        page_ = page;
        object_ = object;
        vtable_ = vtable;
        copy_ = copy;
        entries_ = entries;
        installed_ = true;
    }

    std::mutex mutex_;
    DWORD procPid_ = 0;
    uintptr_t clientBase_ = 0;
    size_t clientSize_ = 0;
    uintptr_t inputGlobal_ = 0;
    uintptr_t page_ = 0;
    uintptr_t object_ = 0;
    uintptr_t vtable_ = 0;
    uintptr_t copy_ = 0;
    std::vector<uintptr_t> entries_;
    bool installed_ = false;
    std::chrono::steady_clock::time_point nextInstall_{};
};

const Group& GroupOf(const Config& cfg, int kind) {
    switch (kind) {
    case kClassEnemy: return cfg.enemy;
    case kClassTeam: return cfg.team;
    case kClassBomb: return cfg.bomb;
    case kClassItems: return cfg.items;
    case kClassLocal: return cfg.local;
    case kClassHands: return cfg.local;
    case kClassWeapon: return cfg.weapon;
    default: return cfg.enemy;
    }
}

// Only classes 1..4 have a behind-walls layer (player/team/bomb/items); local
// hands and the first-person weapon are never behind a wall from our view.
bool HasHiddenClass(int kind, const Group& group) {
    if (kind < kClassEnemy || kind > kClassItems) return false;
    return group.hidden.enabled && HasBehindWalls(group.hiddenMaterial);
}

bool LayeredClass(int kind, const Group& group) {
    return HasHiddenClass(kind, group);
}

bool WantedClass(int kind, const Group& group) {
    return group.visible.enabled || HasHiddenClass(kind, group);
}

bool SoundBurstWanted(const Config& cfg) {
    return cfg.soundBurst && HasBehindWalls(cfg.soundBurstMaterial);
}

bool AnyGroupWanted(const Config& cfg) {
    for (int kind = kClassEnemy; kind <= kClassHands; ++kind) {
        const Group& group = GroupOf(cfg, kind);
        if (WantedClass(kind, group)) return true;
    }
    return false;
}

class Impl {
public:
    bool Init(const Memory::Process& proc, uintptr_t clientBase);
    void Update(const Memory::Process& proc, uintptr_t clientBase,
                const std::vector<Target>& targets, const Config& cfg);
    bool Available() const;
    bool Active() const;
    std::string Status();
    void SetHiddenBodies(const std::vector<uintptr_t>& pawns);
    void SetEntityList(uintptr_t entityList);
    void Shutdown();

private:
    struct Snapshot {
        Config cfg{};
        std::vector<Target> targets;
        std::vector<uintptr_t> hiddenBodies;
        uintptr_t entityList = 0;
        std::chrono::steady_clock::time_point updatedAt{};
    };

    static bool SameLayer(const Layer& a, const Layer& b) {
        if (a.enabled != b.enabled) return false;
        for (int i = 0; i < 4; ++i)
            if (a.color[i] != b.color[i]) return false;
        return true;
    }

    static bool SameGroup(const Group& a, const Group& b) {
        return a.visibleMaterial == b.visibleMaterial &&
               a.hiddenMaterial == b.hiddenMaterial &&
               SameLayer(a.visible, b.visible) &&
               SameLayer(a.hidden, b.hidden);
    }

    static bool SameConfig(const Config& a, const Config& b) {
        if (a.master != b.master || a.soundBurst != b.soundBurst ||
            a.soundBurstMaterial != b.soundBurstMaterial)
            return false;
        for (int i = 0; i < 4; ++i)
            if (a.soundBurstColor[i] != b.soundBurstColor[i]) return false;
        return SameGroup(a.enemy, b.enemy) &&
               SameGroup(a.team, b.team) &&
               SameGroup(a.bomb, b.bomb) &&
               SameGroup(a.items, b.items) &&
               SameGroup(a.local, b.local) &&
               SameGroup(a.weapon, b.weapon);
    }

    static bool SameSnapshot(const Snapshot& a, const Snapshot& b) {
        if (a.entityList != b.entityList || !SameConfig(a.cfg, b.cfg)) return false;
        if (a.hiddenBodies != b.hiddenBodies) return false;
        if (a.targets.size() != b.targets.size()) return false;
        for (size_t i = 0; i < a.targets.size(); ++i) {
            const Target& x = a.targets[i];
            const Target& y = b.targets[i];
            if (x.entity != y.entity || x.groupClass != y.groupClass ||
                x.visible != y.visible || x.soundBurst != y.soundBurst)
                return false;
        }
        return true;
    }

    void ResetForInit();
    void StopWorkerAndRestore();
    void WorkerLoop();
    void Tick(const Snapshot& snap);
    bool Install();
    bool UpdateMaterials(const Snapshot& snap);
    void WriteTargets(const Snapshot& snap, uintptr_t entityList);
    void Calibrate();
    uintptr_t ResolveEffectiveEntityList(const Snapshot& snap);
    uintptr_t FindFallbackEntityList();
    void SetStatus(const std::string& text);

    static std::string MaterialText(int material, bool hidden, bool layered,
                                    float r, float g, float b, float a, bool firstPerson);

    // Lifecycle / process access.
    std::mutex lifecycleMutex_;
    std::thread worker_;
    std::atomic<bool> initialized_{false};
    std::atomic<bool> stopping_{false};
    std::atomic<bool> hookInstalled_{false};
    std::atomic<bool> active_{false};
    const Memory::Process* proc_ = nullptr;
    std::atomic<const Memory::Process*> procAtomic_{nullptr};
    DWORD pid_ = 0;
    uintptr_t clientBase_ = 0;
    size_t clientSize_ = 0;

    // Resolved in Init (read-only afterwards).
    uintptr_t fnDrawArray_ = 0;
    uintptr_t entryAddr_ = 0;
    uintptr_t createMaterialAddr_ = 0;
    uintptr_t kv3ContextAddr_ = 0;
    uintptr_t kv3RootAddr_ = 0;
    uintptr_t kv3IdGenericAddr_ = 0;
    uintptr_t materialSystem_ = 0;
    uintptr_t loadKv3_ = 0;
    uintptr_t glowMaterialGlobal_ = 0;
    uintptr_t inputGlobal_ = 0;
    int32_t sceneNodeOffset_ = 0;
    int32_t sceneNodeCount_ = 0;
    int32_t sceneNodeList_ = 0;
    int32_t sceneHandleObject_ = 0;

    std::mutex statusMutex_;
    std::string status_;

    std::mutex snapshotMutex_;
    std::condition_variable snapshotCv_;
    Snapshot snapshot_{};
    uint64_t snapshotSequence_ = 0;

    std::mutex dataMutex_;
    std::vector<uintptr_t> hiddenBodies_;
    uintptr_t explicitEntityList_ = 0;
    uintptr_t fallbackEntityList_ = 0;
    bool entityListTried_ = false;

    // Worker-only state (safe after Shutdown joined the worker).
    uintptr_t page_ = 0;
    uintptr_t glowMaterial_ = 0;
    std::array<std::string, SLOT_COUNT> made_{};
    std::array<std::string, SLOT_COUNT> wantedLast_{};
    std::chrono::steady_clock::time_point wantedSince_{};
    int generation_ = 0;
    int failures_ = 0;
    std::chrono::steady_clock::time_point calibrateSince_{};
    std::chrono::steady_clock::time_point nextMaterialTry_{};
    bool calibrateTold_ = false;
    MainThread mainThread_;
};

std::string Impl::MaterialText(int material, bool hidden, bool layered,
                               float r, float g, float b, float a, bool firstPerson) {
    constexpr const char* WHITE = "resource:\"materials/dev/primary_white_color_tga_21186c76.vtex\"";
    constexpr const char* NORMAL = "resource:\"materials/default/default_normal_tga_7652cb.vtex\"";
    constexpr const char* MASK = "resource:\"materials/default/default_mask_tga_fde710a5.vtex\"";

    std::string body;
    switch (material) {
    case kMaterialGlow:
        body = Format(
            "\tshader = \"csgo_effects.vfx\"\n"
            "\tF_ADDITIVE_BLEND = 1\n"
            "\tF_DISABLE_Z_BUFFERING = %d\n"
            "\tg_vColorTint = [%.3f, %.3f, %.3f, %.3f]\n"
            "\tg_flColorBoost = 3.0\n"
            "\tg_flOpacityScale = %.3f\n"
            "\tg_flFresnelExponent = 7.0\n"
            "\tg_flFresnelFalloff = 10.0\n"
            "\tg_flFresnelMax = 0.1\n"
            "\tg_flFresnelMin = 1.0\n"
            "\tg_bFogEnabled = 0\n"
            "\tg_tColor = %s\n"
            "\tg_tMask1 = %s\n"
            "\tg_tMask2 = %s\n"
            "\tg_tMask3 = %s\n",
            hidden ? 1 : 0, static_cast<double>(r), static_cast<double>(g),
            static_cast<double>(b), static_cast<double>(a), static_cast<double>(a),
            WHITE, MASK, MASK, MASK);
        break;

    case kMaterialHologram:
        if (firstPerson) {
            body = Format(
                "\tshader = \"csgo_effects.vfx\"\n"
                "\tF_ADDITIVE_BLEND = 1\n"
                "\tF_DISABLE_Z_BUFFERING = 0\n"
                "\tg_vColorTint = [%.3f, %.3f, %.3f, %.3f]\n"
                "\tg_flColorBoost = 2.0\n"
                "\tg_flOpacityScale = %.3f\n"
                "\tg_flFresnelExponent = 2.5\n"
                "\tg_flFresnelFalloff = 4.0\n"
                "\tg_flFresnelMax = 0.3\n"
                "\tg_flFresnelMin = 1.0\n"
                "\tg_bFogEnabled = 0\n"
                "\tg_tColor = %s\n"
                "\tg_tMask1 = %s\n"
                "\tg_tMask2 = %s\n"
                "\tg_tMask3 = %s\n",
                static_cast<double>(r), static_cast<double>(g), static_cast<double>(b),
                static_cast<double>(a), static_cast<double>(a), WHITE, MASK, MASK, MASK);
            break;
        }
        body = Format(
            "\tshader = \"csgo_unlitgeneric.vfx\"\n"
            "\tF_DISABLE_Z_BUFFERING = %d\n"
            "\tF_BLEND_MODE = 4\n"
            "\tF_TRANSLUCENT = 1\n"
            "\tF_RENDER_BACKFACES = 1\n"
            "\tg_vColorTint = [%.3f, %.3f, %.3f, %.3f]\n"
            "\tg_flOpacityScale = %.3f\n"
            "\tg_bFogEnabled = 0\n"
            "\tg_tColor = %s\n"
            "\tg_tNormal = %s\n"
            "\tg_tAmbientOcclusion = %s\n",
            hidden ? 1 : 0, static_cast<double>(r), static_cast<double>(g),
            static_cast<double>(b), static_cast<double>(a), static_cast<double>(a * 0.5f),
            WHITE, NORMAL, MASK);
        break;

    case kMaterialCeramic:
    case kMaterialGlass:
    case kMaterialMetallic: {
        const bool glass = material == kMaterialGlass;
        const bool metal = material == kMaterialMetallic;
        const float opacity = glass ? a * 0.42f : a;
        body = Format(
            "\tshader = \"csgo_complex.vfx\"\n"
            "\tF_DISABLE_Z_BUFFERING = %d\n"
            "\tF_TRANSLUCENT = %d\n"
            "\tF_SELF_ILLUM = 1\n"
            "\tg_vColorTint = [%.3f, %.3f, %.3f, %.3f]\n"
            "\tg_flOpacityScale = %.3f\n"
            "\tg_flMetalness = %.3f\n"
            "\tg_flRoughness = %.3f\n"
            "\tg_flModelTintAmount = 1.0\n"
            "\tg_vSelfIllumTint = [%.3f, %.3f, %.3f, 1.000]\n"
            "\tg_flSelfIllumScale = %.3f\n"
            "\tg_flSelfIllumBrightness = 0.0\n"
            "\tg_flSelfIllumAlbedoFactor = 0.0\n"
            "\tg_tSelfIllumMask = %s\n"
            "\tg_tColor = %s\n"
            "\tg_tNormal = %s\n"
            "\tg_tAmbientOcclusion = %s\n",
            hidden ? 1 : 0, opacity < 0.999f || layered ? 1 : 0,
            static_cast<double>(r), static_cast<double>(g), static_cast<double>(b),
            static_cast<double>(opacity), static_cast<double>(opacity),
            metal ? 1.0 : 0.0, glass ? 0.08 : metal ? 0.35 : 0.75,
            static_cast<double>(r), static_cast<double>(g), static_cast<double>(b),
            metal ? 0.35 : glass ? 0.12 : 0.05,
            WHITE, WHITE, NORMAL, MASK);
        break;
    }

    default:
        body = Format(
            "\tshader = \"csgo_unlitgeneric.vfx\"\n"
            "\tF_DISABLE_Z_BUFFERING = %d\n"
            "\tF_BLEND_MODE = %d\n"
            "\tF_TRANSLUCENT = %d\n"
            "\tg_vColorTint = [%.3f, %.3f, %.3f, %.3f]\n"
            "\tg_flOpacityScale = %.3f\n"
            "\tg_bFogEnabled = 0\n"
            "\tg_tColor = %s\n"
            "\tg_tNormal = %s\n"
            "\tg_tAmbientOcclusion = %s\n",
            hidden ? 1 : 0, a < 0.999f || layered ? 1 : 0,
            a < 0.999f || layered ? 1 : 0,
            static_cast<double>(r), static_cast<double>(g), static_cast<double>(b),
            static_cast<double>(a), static_cast<double>(a), WHITE, NORMAL, MASK);
        break;
    }

    if (layered && !hidden)
        body += "\tF_DISABLE_Z_PREPASS = 1\n";

    return std::string("<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d} "
                       "format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->\n{\n") +
           body + "}\n";
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
void Impl::ResetForInit() {
    stopping_.store(false);
    initialized_.store(false);
    hookInstalled_.store(false);
    active_.store(false);
    proc_ = nullptr;
    procAtomic_.store(nullptr);
    pid_ = 0;
    clientBase_ = 0;
    clientSize_ = 0;

    fnDrawArray_ = 0;
    entryAddr_ = 0;
    createMaterialAddr_ = 0;
    kv3ContextAddr_ = 0;
    kv3RootAddr_ = 0;
    kv3IdGenericAddr_ = 0;
    materialSystem_ = 0;
    loadKv3_ = 0;
    glowMaterialGlobal_ = 0;
    inputGlobal_ = 0;
    sceneNodeOffset_ = 0;
    sceneNodeCount_ = 0;
    sceneNodeList_ = 0;
    sceneHandleObject_ = 0;

    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        status_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        snapshot_ = Snapshot{};
        snapshotSequence_ = 0;
    }
    {
        std::lock_guard<std::mutex> lock(dataMutex_);
        hiddenBodies_.clear();
        explicitEntityList_ = 0;
        fallbackEntityList_ = 0;
        entityListTried_ = false;
    }

    page_ = 0;
    glowMaterial_ = 0;
    for (int i = 0; i < SLOT_COUNT; ++i) {
        made_[i].clear();
        wantedLast_[i].clear();
    }
    wantedSince_ = std::chrono::steady_clock::time_point{};
    generation_ = 0;
    failures_ = 0;
    calibrateSince_ = std::chrono::steady_clock::time_point{};
    nextMaterialTry_ = std::chrono::steady_clock::time_point{};
    calibrateTold_ = false;
    mainThread_.Reset();
}

void Impl::StopWorkerAndRestore() {
    stopping_.store(true);
    snapshotCv_.notify_all();
    if (worker_.joinable()) {
        if (worker_.get_id() != std::this_thread::get_id())
            worker_.join();
        else
            worker_.detach();
    }

    const Memory::Process* p = procAtomic_.load();
    if (p && p->IsAttached() && p->Pid() == pid_) {
        if (page_) {
            const uint32_t zero = 0;
            p->Write(page_ + DATA_ENABLED, zero);
            if (entryAddr_ && fnDrawArray_) {
                uintptr_t current = 0;
                if (p->Read(entryAddr_, current) && current == page_ + STUB)
                    p->PatchCode(entryAddr_, &fnDrawArray_, sizeof(fnDrawArray_));
            }
        }
        mainThread_.Shutdown(*p);
    } else {
        mainThread_.Reset();
    }

    page_ = 0;
    glowMaterial_ = 0;
    for (int i = 0; i < SLOT_COUNT; ++i) {
        made_[i].clear();
        wantedLast_[i].clear();
    }
    wantedSince_ = std::chrono::steady_clock::time_point{};
    generation_ = 0;
    failures_ = 0;
    calibrateSince_ = std::chrono::steady_clock::time_point{};
    nextMaterialTry_ = std::chrono::steady_clock::time_point{};
    calibrateTold_ = false;

    hookInstalled_.store(false);
    active_.store(false);
    initialized_.store(false);
    stopping_.store(false);
    proc_ = nullptr;
    procAtomic_.store(nullptr);
    pid_ = 0;
    clientBase_ = 0;
    clientSize_ = 0;

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    snapshot_ = Snapshot{};
    snapshotSequence_ = 0;
}

bool Impl::Init(const Memory::Process& proc, uintptr_t clientBase) {
    if (!proc.IsAttached() || !clientBase) {
        SetStatus("cs2 is not attached");
        return false;
    }

    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    if (initialized_.load() && pid_ == proc.Pid() && clientBase_ == clientBase)
        return true;
    if (initialized_.load() || worker_.joinable())
        StopWorkerAndRestore();
    ResetForInit();

    if (!proc.IsAttached()) {
        SetStatus("cs2 is not attached");
        return false;
    }

    const size_t clientSize = proc.ModuleSize(L"client.dll");
    if (!clientSize) {
        SetStatus("client.dll not found");
        return false;
    }
    const uintptr_t sceneBase = proc.ModuleBase(L"scenesystem.dll");
    const size_t sceneSize = proc.ModuleSize(L"scenesystem.dll");
    const uintptr_t matBase = proc.ModuleBase(L"materialsystem2.dll");
    const size_t matSize = proc.ModuleSize(L"materialsystem2.dll");

    std::string missing;
    auto need = [&](bool ok, const char* what) {
        if (ok) return;
        if (!missing.empty()) missing += ", ";
        missing += what;
    };

    uintptr_t fnDraw = 0;
    uintptr_t entry = 0;
    uintptr_t createMat = 0;
    uintptr_t kv3Context = 0;
    uintptr_t kv3Root = 0;
    uintptr_t kv3Id = 0;
    uintptr_t matSystem = 0;
    uintptr_t loadKv3 = 0;
    uintptr_t glowGlobal = 0;
    uintptr_t inputGlobal = 0;
    int32_t nodeOffset = 0;
    int32_t nodeCount = 0;
    int32_t nodeList = 0;
    int32_t nodeObject = 0;

    if (!sceneBase || !sceneSize) {
        need(false, "scenesystem.dll");
    } else {
        const auto draw = ScanPattern(proc, sceneBase, sceneSize, SIG_DRAW_ARRAY);
        if (draw.size() == 1) {
            fnDraw = draw[0];
            if (!FindDrawArrayEntry(proc, sceneBase, sceneSize, fnDraw, entry))
                need(false, "DrawArray vtable entry");
        } else {
            need(false, "DrawArray signature");
        }
    }

    if (!matBase || !matSize) {
        need(false, "materialsystem2.dll");
    } else {
        const auto create = ScanPattern(proc, matBase, matSize, SIG_CREATE_MATERIAL);
        if (create.size() == 1)
            createMat = create[0];
        else
            need(false, "CreateMaterial signature");
    }

    const auto load = ScanPattern(proc, clientBase, clientSize, SIG_KV3_LOAD);
    if (load.empty()) {
        need(false, "KeyValues3 load signature");
    } else {
        const uintptr_t at = load[0];
        int32_t rContext = 0;
        int32_t rRoot = 0;
        int32_t rId = 0;
        if (proc.Read(at + 20, rContext) && proc.Read(at + 32, rRoot) && proc.Read(at + 44, rId)) {
            const uintptr_t c = at + 24 + static_cast<intptr_t>(rContext);
            const uintptr_t r = at + 36 + static_cast<intptr_t>(rRoot);
            const uintptr_t i = at + 48 + static_cast<intptr_t>(rId);
            if (c >= clientBase && c < clientBase + clientSize &&
                r >= clientBase && r < clientBase + clientSize &&
                i >= clientBase && i < clientBase + clientSize) {
                kv3Context = c;
                kv3Root = r;
                kv3Id = i;
            }
        }
        if (!kv3Context || !kv3Root || !kv3Id)
            need(false, "KeyValues3 functions");
    }

    matSystem = proc.FindInterface("materialsystem2.dll", "VMaterialSystem2_001");
    need(matSystem != 0, "VMaterialSystem2_001 interface");
    loadKv3 = proc.FindExport("tier0.dll", LOAD_KV3);
    need(loadKv3 != 0, "LoadKV3 export");

    const auto nodeMatches = ScanPattern(proc, clientBase, clientSize, SIG_CHAMS_SCENE_NODE);
    if (!nodeMatches.empty()) {
        int32_t off = 0;
        if (proc.Read(nodeMatches[0] + 13, off) && off > 0 && off < 0x10000)
            nodeOffset = off;
    }
    need(nodeOffset != 0, "scene node signature");

    const auto listMatches = ScanPattern(proc, clientBase, clientSize, SIG_CHAMS_SCENE_LIST);
    if (!listMatches.empty()) {
        uint8_t count = 0;
        uint8_t list = 0;
        if (proc.Read(listMatches[0] + 2, count) && proc.Read(listMatches[0] + 11, list) &&
            count && list) {
            nodeCount = count;
            nodeList = list;
        }
    }
    need(nodeCount != 0 && nodeList != 0, "scene list signature");

    const auto objectMatches = ScanPattern(proc, clientBase, clientSize, SIG_CHAMS_SCENE_OBJECT);
    if (!objectMatches.empty()) {
        uint8_t object = 0;
        if (proc.Read(objectMatches[0] + 11, object) && object)
            nodeObject = object;
    }
    need(nodeObject != 0, "scene object signature");

    // Optional: the material the glow draws in, and CCSGOInput for the main-thread runner.
    const auto glowMatches = ScanPattern(proc, clientBase, clientSize, SIG_GLOW_MATERIAL);
    if (glowMatches.size() == 1) {
        int32_t rel = 0;
        if (proc.Read(glowMatches[0] + 3, rel)) {
            const uintptr_t target = glowMatches[0] + 7 + static_cast<intptr_t>(rel);
            if (target >= clientBase && target < clientBase + clientSize)
                glowGlobal = target;
        }
    }
    const auto tpMatches = ScanPattern(proc, clientBase, clientSize, SIG_THIRD_PERSON);
    if (!tpMatches.empty()) {
        int32_t rel = 0;
        if (proc.Read(tpMatches[0] + 3, rel)) {
            const uintptr_t target = tpMatches[0] + 7 + static_cast<intptr_t>(rel);
            if (target >= clientBase && target < clientBase + clientSize)
                inputGlobal = target;
        }
    }

    if (!missing.empty()) {
        SetStatus("missing: " + missing);
        return false;
    }

    proc_ = &proc;
    procAtomic_.store(&proc);
    pid_ = proc.Pid();
    clientBase_ = clientBase;
    clientSize_ = clientSize;
    fnDrawArray_ = fnDraw;
    entryAddr_ = entry;
    createMaterialAddr_ = createMat;
    kv3ContextAddr_ = kv3Context;
    kv3RootAddr_ = kv3Root;
    kv3IdGenericAddr_ = kv3Id;
    materialSystem_ = matSystem;
    loadKv3_ = loadKv3;
    glowMaterialGlobal_ = glowGlobal;
    inputGlobal_ = inputGlobal;
    sceneNodeOffset_ = nodeOffset;
    sceneNodeCount_ = nodeCount;
    sceneNodeList_ = nodeList;
    sceneHandleObject_ = nodeObject;

    stopping_.store(false);
    initialized_.store(true);
    worker_ = std::thread(&Impl::WorkerLoop, this);
    return true;
}

void Impl::Update(const Memory::Process& proc, uintptr_t clientBase,
                  const std::vector<Target>& targets, const Config& cfg) {
    if (!initialized_.load() || !proc.IsAttached() || !clientBase)
        return;
    if (proc.Pid() != pid_ || clientBase != clientBase_)
        return;

    Snapshot next;
    next.cfg = cfg;
    next.targets = targets;
    {
        std::lock_guard<std::mutex> lock(dataMutex_);
        next.hiddenBodies = hiddenBodies_;
        next.entityList = explicitEntityList_;
    }
    next.updatedAt = std::chrono::steady_clock::now();

    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        snapshot_ = std::move(next);
        ++snapshotSequence_;
    }
    snapshotCv_.notify_one();
}

void Impl::WorkerLoop() {
    while (!stopping_.load()) {
        Snapshot snap;
        {
            std::unique_lock<std::mutex> lock(snapshotMutex_);
            snapshotCv_.wait_for(lock, POLL, [&] { return stopping_.load(); });
            snap = snapshot_;
        }
        if (stopping_.load()) break;
        Tick(snap);
    }
}

void Impl::Tick(const Snapshot& snap) {
    const Memory::Process* p = procAtomic_.load();
    if (!p || !p->IsAttached() || p->Pid() != pid_) return;
    const Memory::Process& proc = *p;

    const auto now = std::chrono::steady_clock::now();
    const bool fresh = snap.updatedAt.time_since_epoch().count() != 0 &&
                       now - snap.updatedAt <= STALE_UPDATE;
    bool bodies = !snap.hiddenBodies.empty();
    const bool normalWanted = snap.cfg.master && (AnyGroupWanted(snap.cfg) || bodies);
    const bool wanted = fresh && (normalWanted || SoundBurstWanted(snap.cfg));
    (void)bodies;

    if (!hookInstalled_.load()) {
        if (!wanted || failures_ >= MAX_FAILURES) {
            active_.store(false);
            return;
        }
        if (!Install()) {
            failures_ = MAX_FAILURES;
            SetStatus("the drawing of the game could not be hooked");
            active_.store(false);
            return;
        }
    }

    if (glowMaterialGlobal_) {
        uintptr_t handle = 0;
        uintptr_t material = 0;
        if (proc.Read(glowMaterialGlobal_, handle) && handle)
            proc.Read(handle, material);
        if (material != glowMaterial_) {
            proc.Write(page_ + DATA_GLOW, material);
            glowMaterial_ = material;
        }
    }

    if (!wanted) {
        const uint32_t off = 0;
        proc.Write(page_ + DATA_ENABLED, off);
        active_.store(false);
        return;
    }

    if (failures_ >= MAX_FAILURES && now >= nextMaterialTry_) {
        failures_ = 0;
        SetStatus("");
    }
    if (failures_ < MAX_FAILURES && !UpdateMaterials(snap)) {
        if (++failures_ >= MAX_FAILURES) {
            nextMaterialTry_ = now + std::chrono::seconds(5);
            SetStatus("the game did not make the materials");
        }
    }

    const uintptr_t entityList = ResolveEffectiveEntityList(snap);
    WriteTargets(snap, entityList);
    Calibrate();

    const uint32_t on = 1;
    proc.Write(page_ + DATA_ENABLED, on);
    int32_t owner = -1;
    proc.Read(page_ + DATA_OWNER, owner);
    active_.store(owner != -1);
}

bool Impl::Install() {
    const Memory::Process* p = procAtomic_.load();
    if (!p || !p->IsAttached() || p->Pid() != pid_) return false;
    const Memory::Process& proc = *p;
    if (!entryAddr_ || !fnDrawArray_) return false;

    uintptr_t current = 0;
    if (!proc.Read(entryAddr_, current)) return false;
    if (current != fnDrawArray_) {
        const uintptr_t old = current > STUB ? current - STUB : 0;
        uint64_t magic = 0;
        uintptr_t original = 0;
        if (!old || !proc.Read(old + PAGE_MAGIC, magic) || magic != MAGIC ||
            !proc.Read(old + PAGE_ORIGINAL, original) || original != fnDrawArray_) {
            SetStatus("the DrawArray entry points somewhere else");
            return false;
        }
    }

    const uintptr_t page = proc.AllocateRemote(PAGE_SIZE, PAGE_EXECUTE_READWRITE);
    if (!page) {
        SetStatus("could not allocate the chams page");
        return false;
    }

    // rcx desc, rdx render context, r8 meshes, r9d count, 4 more on the stack
    Code c;
    c.put({ 0x53, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57 });
    c.put({ 0x48, 0x83, 0xEC, 0x58 });
    c.put({ 0x48, 0x8B, 0xD9 });
    c.put({ 0x48, 0x8B, 0xEA });
    c.put({ 0x49, 0x8B, 0xF0 });
    c.put({ 0x45, 0x8B, 0xF9 });
    c.put({ 0x49, 0xBC }); c.put64(page);

    auto call_original = [&](bool all) {
        for (int32_t k = 0; k < 4; ++k) {
            c.put({ 0x48, 0x8B, 0x84, 0x24 }); c.put32(ARGS + 8 * k);
            c.put({ 0x48, 0x89, 0x44, 0x24, static_cast<uint8_t>(0x20 + 8 * k) });
        }
        c.put({ 0x48, 0x8B, 0xCB });
        c.put({ 0x48, 0x8B, 0xD5 });
        if (all) {
            c.put({ 0x4C, 0x8B, 0xC6 });
            c.put({ 0x45, 0x8B, 0xCF });
        } else {
            c.put({ 0x4D, 0x8B, 0xC6 });
            c.put({ 0x41, 0xB9, 0x01, 0x00, 0x00, 0x00 });
        }
        c.put({ 0x41, 0xFF, 0x54, 0x24, static_cast<uint8_t>(PAGE_ORIGINAL) });
    };

    auto mesh = [&]() {
        c.put({ 0x49, 0x69, 0xC5 }); c.put32(kMeshStride);
        c.put({ 0x4C, 0x8D, 0x34, 0x06 });
    };

    auto find_class = [&]() {
        c.put({ 0x31, 0xC0 });
        c.put({ 0x49, 0x8B, 0x56, kMeshMaterial });
        c.put({ 0x49, 0x3B, 0x54, 0x24, static_cast<uint8_t>(DATA_GLOW) });
        const size_t glow = c.jump({ 0x0F, 0x84 });
        c.put({ 0x49, 0x63, 0x44, 0x24, static_cast<uint8_t>(DATA_OWNER) });
        c.put({ 0x4D, 0x8B, 0x04, 0x06 });
        c.put({ 0x41, 0x8B, 0x4C, 0x24, static_cast<uint8_t>(DATA_COUNT) });
        c.put({ 0x49, 0x8D, 0x94, 0x24 }); c.put32(TABLE);
        c.put({ 0x31, 0xC0 });
        const size_t loop = c.size();
        c.put({ 0x85, 0xC9 });
        const size_t done = c.jump({ 0x0F, 0x84 });
        c.put({ 0x4C, 0x39, 0x02 });
        const size_t hit = c.jump({ 0x0F, 0x84 });
        c.put({ 0x48, 0x83, 0xC2, static_cast<uint8_t>(TABLE_ENTRY) });
        c.put({ 0xFF, 0xC9 });
        c.back({ 0xE9 }, loop);
        c.land(hit);
        c.put({ 0x8B, 0x42, 0x08 });
        c.land(done);
        c.land(glow);
    };

    std::vector<size_t> to_all;
    c.put({ 0x41, 0x83, 0x7C, 0x24, static_cast<uint8_t>(DATA_ENABLED), 0x00 });
    to_all.push_back(c.jump({ 0x0F, 0x84 }));
    c.put({ 0x45, 0x85, 0xFF });
    to_all.push_back(c.jump({ 0x0F, 0x8E }));
    c.put({ 0x41, 0x83, 0x7C, 0x24, static_cast<uint8_t>(DATA_COUNT), 0x00 });
    to_all.push_back(c.jump({ 0x0F, 0x84 }));
    c.put({ 0x41, 0x83, 0x7C, 0x24, static_cast<uint8_t>(DATA_OWNER), 0xFF });
    const size_t to_check = c.jump({ 0x0F, 0x85 });

    c.put({ 0x45, 0x33, 0xED });
    const size_t vote_mesh = c.size();
    c.put({ 0x45, 0x3B, 0xEF });
    to_all.push_back(c.jump({ 0x0F, 0x8D }));
    mesh();
    c.put({ 0x33, 0xFF });
    const size_t vote_field = c.size();
    c.put({ 0x83, 0xFF, OWNER_FIELDS * 8 });
    const size_t fields_done = c.jump({ 0x0F, 0x8D });
    c.put({ 0x4D, 0x8B, 0x04, 0x3E });
    c.put({ 0x4D, 0x85, 0xC0 });
    const size_t field_empty = c.jump({ 0x0F, 0x84 });
    c.put({ 0x41, 0x8B, 0x4C, 0x24, static_cast<uint8_t>(DATA_COUNT) });
    c.put({ 0x49, 0x8D, 0x94, 0x24 }); c.put32(TABLE);
    const size_t vote_entry = c.size();
    c.put({ 0x85, 0xC9 });
    const size_t field_missing = c.jump({ 0x0F, 0x84 });
    c.put({ 0x4C, 0x39, 0x02 });
    const size_t field_hit = c.jump({ 0x0F, 0x84 });
    c.put({ 0x48, 0x83, 0xC2, static_cast<uint8_t>(TABLE_ENTRY) });
    c.put({ 0xFF, 0xC9 });
    c.back({ 0xE9 }, vote_entry);
    c.land(field_hit);
    c.put({ 0x8B, 0xC7 });
    c.put({ 0xD1, 0xE8 });
    c.put({ 0xF0, 0x41, 0xFF, 0x44, 0x04, static_cast<uint8_t>(DATA_VOTES) });
    c.land(field_empty);
    c.land(field_missing);
    c.put({ 0x83, 0xC7, 0x08 });
    c.back({ 0xE9 }, vote_field);
    c.land(fields_done);
    c.put({ 0x41, 0xFF, 0xC5 });
    c.back({ 0xE9 }, vote_mesh);

    c.land(to_check);
    c.put({ 0x45, 0x33, 0xED });
    const size_t check = c.size();
    c.put({ 0x45, 0x3B, 0xEF });
    to_all.push_back(c.jump({ 0x0F, 0x8D }));
    mesh();
    find_class();
    c.put({ 0x85, 0xC0 });
    const size_t to_each = c.jump({ 0x0F, 0x85 });
    c.put({ 0x41, 0xFF, 0xC5 });
    c.back({ 0xE9 }, check);

    auto slots = [&](bool hiddenPass) {
        auto normalSlots = [&]() {
            c.put({ 0x83, 0xE0, 0x07 });
            c.put({ 0x4C, 0x8B, 0xD0 });
            c.put({ 0x49, 0xC1, 0xE2, 0x04 });
            c.put({ 0x4D, 0x03, 0xD4 });
            c.put({ 0x49, 0x83, 0xC2, static_cast<uint8_t>(DATA_MATERIALS - 0x10) });
        };
        if (!hiddenPass) {
            normalSlots();
            return;
        }
        // Hidden pass: targets flagged SOUND_BURST use the dedicated behind-walls
        // material slot (r10 + 8 = slot BURST_SLOT); all other classes are unchanged.
        c.put({ 0xA9 }); c.put32(SOUND_BURST); // test eax, SOUND_BURST
        const size_t notBurst = c.jump({ 0x0F, 0x84 });
        c.put({ 0x4D, 0x8D, 0x94, 0x24 });
        c.put32(DATA_MATERIALS + (BURST_SLOT - 1) * 8);
        const size_t done = c.jump({ 0xE9 });
        c.land(notBurst);
        normalSlots();
        c.land(done);
    };
    auto draw_with = [&]() {
        c.put({ 0x49, 0x8B, 0x56, kMeshMaterial });
        c.put({ 0x48, 0x89, 0x54, 0x24, SAVED });
        c.put({ 0x49, 0x89, 0x46, kMeshMaterial });
        call_original(false);
        c.put({ 0x48, 0x8B, 0x44, 0x24, SAVED });
        c.put({ 0x49, 0x89, 0x46, kMeshMaterial });
    };

    c.land(to_each);
    c.put({ 0x45, 0x33, 0xED });
    const size_t hidden = c.size();
    c.put({ 0x45, 0x3B, 0xEF });
    const size_t to_visible = c.jump({ 0x0F, 0x8D });
    mesh();
    find_class();
    c.put({ 0x85, 0xC0 });
    const size_t hidden_none = c.jump({ 0x0F, 0x84 });
    c.put({ 0xA9 }); c.put32(NO_HIDDEN);
    const size_t hidden_seen = c.jump({ 0x0F, 0x85 });
    slots(true);
    c.put({ 0x49, 0x8B, 0x42, 0x08 });
    c.put({ 0x48, 0x85, 0xC0 });
    const size_t hidden_off = c.jump({ 0x0F, 0x84 });
    draw_with();
    c.land(hidden_none);
    c.land(hidden_seen);
    c.land(hidden_off);
    c.put({ 0x41, 0xFF, 0xC5 });
    c.back({ 0xE9 }, hidden);

    c.land(to_visible);
    c.put({ 0x45, 0x33, 0xED });
    const size_t visible = c.size();
    c.put({ 0x45, 0x3B, 0xEF });
    const size_t to_exit = c.jump({ 0x0F, 0x8D });
    mesh();
    find_class();
    c.put({ 0x85, 0xC0 });
    const size_t visible_none = c.jump({ 0x0F, 0x84 });
    c.put({ 0xA9 }); c.put32(SKIP);
    const size_t visible_skip = c.jump({ 0x0F, 0x85 });
    slots(false);
    c.put({ 0x49, 0x8B, 0x02 });
    c.put({ 0x48, 0x85, 0xC0 });
    const size_t visible_off = c.jump({ 0x0F, 0x84 });
    draw_with();
    const size_t to_next = c.jump({ 0xE9 });
    c.land(visible_none);
    c.land(visible_off);
    call_original(false);
    c.land(to_next);
    c.land(visible_skip);
    c.put({ 0x41, 0xFF, 0xC5 });
    c.back({ 0xE9 }, visible);

    for (const size_t jump : to_all)
        c.land(jump);
    call_original(true);
    c.land(to_exit);
    c.put({ 0x48, 0x83, 0xC4, 0x58 });
    c.put({ 0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0x5B });
    c.put({ 0xC3 });

    if (STUB + c.size() > PAGE_SIZE) {
        proc.FreeRemote(page);
        SetStatus("the material chams stub is too large");
        return false;
    }

    std::vector<uint8_t> data(PAGE_SIZE, 0xCC);
    std::fill(data.begin(), data.begin() + STUB, 0);
    auto put64 = [&](uintptr_t at, uint64_t value) {
        std::memcpy(&data[at], &value, sizeof(value));
    };
    put64(PAGE_MAGIC, MAGIC);
    put64(PAGE_ORIGINAL, fnDrawArray_);
    int32_t unknown = -1;
    std::memcpy(&data[DATA_OWNER], &unknown, sizeof(unknown));
    std::copy(c.bytes.begin(), c.bytes.end(), data.begin() + STUB);

    if (!proc.Write(page, data.data(), data.size())) {
        proc.FreeRemote(page);
        SetStatus("could not write the chams page");
        return false;
    }
    FlushInstructionCache(proc.Handle(), reinterpret_cast<const void*>(page), data.size());

    const uintptr_t stub = page + STUB;
    if (!proc.PatchCode(entryAddr_, &stub, sizeof(stub))) {
        proc.FreeRemote(page);
        SetStatus("could not patch the DrawArray entry");
        return false;
    }

    page_ = page;
    hookInstalled_.store(true);
    calibrateSince_ = std::chrono::steady_clock::now();
    calibrateTold_ = false;
    return true;
}

bool Impl::UpdateMaterials(const Snapshot& snap) {
    const Memory::Process* p = procAtomic_.load();
    if (!p || !p->IsAttached() || p->Pid() != pid_ || !page_) return false;
    const Memory::Process& proc = *p;

    std::array<std::string, SLOT_COUNT> wanted{};
    auto layer = [&](int slot, int kind, bool hidden, bool firstPerson) {
        if (slot < 0 || slot >= SLOT_COUNT) return;
        if (!snap.cfg.master) return;
        const Group& group = GroupOf(snap.cfg, kind);
        const Layer& from = hidden ? group.hidden : group.visible;
        const bool on = hidden ? HasHiddenClass(kind, group) : from.enabled;
        if (!on) return;
        const int style = hidden ? group.hiddenMaterial : group.visibleMaterial;
        wanted[slot] = MaterialText(style, hidden, LayeredClass(kind, group),
                                    from.color[0], from.color[1], from.color[2], from.color[3],
                                    firstPerson);
    };

    for (int kind = kClassEnemy; kind <= kClassHands; ++kind) {
        const Group& group = GroupOf(snap.cfg, kind);
        const int visibleSlot = (kind - 1) * 2;
        const bool firstPerson = (kind == kClassHands || kind == kClassWeapon);
        layer(visibleSlot, kind, false, firstPerson);
        if (HasHiddenClass(kind, group))
            layer(visibleSlot + 1, kind, true, false);
    }
    if (SoundBurstWanted(snap.cfg)) {
        const float* c = snap.cfg.soundBurstColor;
        wanted[BURST_SLOT] = MaterialText(snap.cfg.soundBurstMaterial, true, true,
                                          c[0], c[1], c[2], c[3], false);
    }

    const auto now = std::chrono::steady_clock::now();
    if (wanted != wantedLast_) {
        wantedLast_ = wanted;
        wantedSince_ = now;
    }

    for (int slot = 0; slot < SLOT_COUNT; ++slot) {
        if (wanted[slot].empty() && !made_[slot].empty()) {
            const uintptr_t zero = 0;
            proc.Write(page_ + DATA_MATERIALS + slot * sizeof(uintptr_t), zero);
            made_[slot].clear();
        }
    }

    std::vector<int> make;
    for (int slot = 0; slot < SLOT_COUNT; ++slot) {
        if (!wanted[slot].empty() && wanted[slot] != made_[slot])
            make.push_back(slot);
    }
    if (make.empty() || now - wantedSince_ < MATERIAL_SETTLE)
        return true;
    if (make.size() > MAX_MAKE)
        make.resize(MAX_MAKE);

    // Installs the CCSGOInput vtable hook when possible; Call still falls back to a
    // remote thread if the hook is not available.
    mainThread_.Ensure(proc, clientBase_, clientSize_, inputGlobal_);

    const uintptr_t codePage = proc.AllocateRemote(MAKE_SIZE, PAGE_EXECUTE_READWRITE);
    if (!codePage) return false;

    std::vector<uint8_t> data(MAKE_SIZE, 0);
    ++generation_;

    Code c;
    c.put({ 0x53 });
    c.put({ 0x48, 0x83, 0xEC, 0x30 });
    for (size_t n = 0; n < make.size(); ++n) {
        const int slot = make[n];
        const std::string& text = wanted[slot];
        const std::string name = Format("cs2ext_chams_%d_%d", slot, generation_);
        if (text.size() + 1 > TEXT_SIZE || name.size() + 1 > 0x40)
            continue;
        std::memcpy(&data[MAKE_TEXTS + n * TEXT_SIZE], text.c_str(), text.size() + 1);
        std::memcpy(&data[MAKE_NAMES + n * 0x40], name.c_str(), name.size() + 1);

        const uintptr_t context = codePage + MAKE_CONTEXTS + n * CONTEXT_SIZE;
        c.put({ 0x48, 0xB9 }); c.put64(context);
        c.put({ 0x33, 0xD2 });
        c.put({ 0x48, 0xB8 }); c.put64(kv3ContextAddr_);
        c.put({ 0xFF, 0xD0 });
        c.put({ 0x48, 0xB9 }); c.put64(context);
        c.put({ 0x48, 0xB8 }); c.put64(kv3RootAddr_);
        c.put({ 0xFF, 0xD0 });
        c.put({ 0x48, 0x8B, 0xD8 });
        c.put({ 0x48, 0x85, 0xC0 });
        const size_t no_root = c.jump({ 0x0F, 0x84 });

        c.put({ 0x48, 0x8B, 0xCB });
        c.put({ 0x48, 0xBA }); c.put64(codePage + MAKE_ERRORS + n * 0x10);
        c.put({ 0x49, 0xB8 }); c.put64(codePage + MAKE_TEXTS + n * TEXT_SIZE);
        c.put({ 0x49, 0xB9 }); c.put64(kv3IdGenericAddr_);
        c.put({ 0x48, 0xB8 }); c.put64(codePage + MAKE_EMPTY);
        c.put({ 0x48, 0x89, 0x44, 0x24, 0x20 });
        c.put({ 0xC7, 0x44, 0x24, 0x28 }); c.put32(0);
        c.put({ 0x48, 0xB8 }); c.put64(loadKv3_);
        c.put({ 0xFF, 0xD0 });
        c.put({ 0x84, 0xC0 });
        const size_t not_loaded = c.jump({ 0x0F, 0x84 });

        c.put({ 0x48, 0xB9 }); c.put64(materialSystem_);
        c.put({ 0x48, 0xBA }); c.put64(codePage + MAKE_OUT + n * 8);
        c.put({ 0x49, 0xB8 }); c.put64(codePage + MAKE_NAMES + n * 0x40);
        c.put({ 0x4C, 0x8B, 0xCB });
        c.put({ 0xC7, 0x44, 0x24, 0x20 }); c.put32(0);
        c.put({ 0xC7, 0x44, 0x24, 0x28 }); c.put32(1);
        c.put({ 0x48, 0xB8 }); c.put64(createMaterialAddr_);
        c.put({ 0xFF, 0xD0 });

        c.land(no_root);
        c.land(not_loaded);
    }
    c.put({ 0x48, 0x83, 0xC4, 0x30 });
    c.put({ 0x5B });
    c.put({ 0xC3 });

    if (c.size() > MAKE_TEXTS) {
        proc.FreeRemote(codePage);
        return false;
    }
    std::copy(c.bytes.begin(), c.bytes.end(), data.begin());
    if (!proc.Write(codePage, data.data(), data.size())) {
        proc.FreeRemote(codePage);
        return false;
    }
    FlushInstructionCache(proc.Handle(), reinterpret_cast<const void*>(codePage), data.size());

    // The page stays: the materials might keep pointers into the contexts.
    if (!mainThread_.Call(proc, codePage, 3000))
        return false;

    bool all = true;
    for (size_t n = 0; n < make.size(); ++n) {
        const int slot = make[n];
        uintptr_t handle = 0;
        uintptr_t material = 0;
        if (!proc.Read(codePage + MAKE_OUT + n * 8, handle) || !handle ||
            !proc.Read(handle, material) || !material) {
            all = false;
            continue;
        }
        proc.Write(page_ + DATA_MATERIALS + slot * sizeof(uintptr_t), material);
        made_[slot] = wanted[slot];
    }
    if (all) failures_ = 0;
    return all;
}

uintptr_t Impl::FindFallbackEntityList() {
    const Memory::Process* p = procAtomic_.load();
    if (!p || !p->IsAttached() || !clientBase_) return 0;
    for (const uintptr_t rva : bo::dwEntityListCandidates) {
        if (!bo::IsSet(rva)) continue;
        uintptr_t list = 0;
        if (!p->Read(clientBase_ + rva, list)) continue;
        if (LooksLikeEntityList(*p, list)) return list;
    }
    return 0;
}

uintptr_t Impl::ResolveEffectiveEntityList(const Snapshot& snap) {
    const Memory::Process* p = procAtomic_.load();
    if (!p || !p->IsAttached()) return 0;
    if (LooksLikeEntityList(*p, snap.entityList)) return snap.entityList;

    uintptr_t explicitList = 0;
    uintptr_t fallback = 0;
    bool tried = false;
    {
        std::lock_guard<std::mutex> lock(dataMutex_);
        explicitList = explicitEntityList_;
        fallback = fallbackEntityList_;
        tried = entityListTried_;
    }
    if (LooksLikeEntityList(*p, explicitList)) return explicitList;
    if (!tried) {
        fallback = FindFallbackEntityList();
        std::lock_guard<std::mutex> lock(dataMutex_);
        fallbackEntityList_ = fallback;
        entityListTried_ = true;
    }
    return fallback;
}

void Impl::WriteTargets(const Snapshot& snap, uintptr_t entityList) {
    const Memory::Process* p = procAtomic_.load();
    if (!p || !p->IsAttached() || p->Pid() != pid_ || !page_) return;
    if (!sceneNodeOffset_ || !sceneNodeCount_ || !sceneNodeList_ || !sceneHandleObject_) return;
    const Memory::Process& proc = *p;
    const Config& cfg = snap.cfg;

    std::vector<uint8_t> table;
    table.reserve(MAX_ENTRIES * TABLE_ENTRY);
    std::vector<uintptr_t> written;
    written.reserve(MAX_ENTRIES);
    uint32_t count = 0;

    auto objects_of = [&](uintptr_t entity) {
        std::vector<uintptr_t> found;
        if (!entity) return found;
        uintptr_t node = 0;
        if (!proc.Read(entity + static_cast<uintptr_t>(sceneNodeOffset_), node) || !node)
            return found;
        int32_t objects = 0;
        if (!proc.Read(node + static_cast<uintptr_t>(sceneNodeCount_), objects))
            return found;
        objects = std::clamp(objects, 0, 16);
        uintptr_t list = 0;
        if (!objects || !proc.Read(node + static_cast<uintptr_t>(sceneNodeList_), list) || !list)
            return found;
        for (int k = 0; k < objects; ++k) {
            uintptr_t handle = 0;
            if (!proc.Read(list + static_cast<uintptr_t>(k) * sizeof(uintptr_t), handle) || !handle)
                continue;
            uintptr_t object = 0;
            if (proc.Read(handle + static_cast<uintptr_t>(sceneHandleObject_), object) && object)
                found.push_back(object);
        }
        return found;
    };

    auto add = [&](uintptr_t entity, uint64_t kind) {
        for (const uintptr_t object : objects_of(entity)) {
            if (count >= MAX_ENTRIES) break;
            if (std::find(written.begin(), written.end(), object) != written.end())
                continue;
            const uint64_t entry[2] = { static_cast<uint64_t>(object), kind };
            const uint8_t* bytes = reinterpret_cast<const uint8_t*>(entry);
            table.insert(table.end(), bytes, bytes + sizeof(entry));
            written.push_back(object);
            ++count;
        }
    };

    auto entity_from_handle = [&](uint32_t handle) -> uintptr_t {
        if (!entityList || !handle || handle == 0xFFFFFFFFu) return 0;
        return GameState::ResolveHandle(proc, entityList, handle);
    };

    auto weapons_of = [&](uintptr_t pawn) {
        std::vector<uintptr_t> list;
        if (!pawn || !entityList) return list;
        uintptr_t services = 0;
        if (!proc.Read(pawn + bo::C_BasePlayerPawn_m_pWeaponServices, services) || !services)
            return list;
        int32_t weapons = 0;
        if (!proc.Read(services + kOffMyWeapons, weapons)) return list;
        weapons = std::clamp(weapons, 0, 16);
        uintptr_t handles = 0;
        if (!weapons || !proc.Read(services + kOffMyWeapons + 0x8, handles) || !handles)
            return list;
        for (int k = 0; k < weapons; ++k) {
            uint32_t handle = 0;
            if (!proc.Read(handles + static_cast<uintptr_t>(k) * sizeof(uint32_t), handle))
                continue;
            const uintptr_t weapon = entity_from_handle(handle);
            if (weapon) list.push_back(weapon);
        }
        return list;
    };

    // Hidden bodies first: the first entry of a scene object wins in the stub.
    for (const uintptr_t pawn : snap.hiddenBodies)
        add(pawn, static_cast<uint64_t>(SKIP | NO_HIDDEN));

    // Weapons held/worn by targets are added after every primary target so a
    // crowded inventory can never push a player out of the table.
    std::vector<std::pair<uintptr_t, uint64_t>> pendingWeapons;

    for (const auto& target : snap.targets) {
        if (!target.entity || count >= MAX_ENTRIES) continue;
        int kind = target.groupClass;
        if (kind < kClassEnemy || kind > kClassHands) kind = kClassEnemy;
        const Group& group = GroupOf(cfg, kind);
        const bool localTarget = (kind == kClassLocal);
        const bool normalOn = cfg.master;
        const bool wantedKind = normalOn && WantedClass(kind, group);
        const bool wantBurst = target.soundBurst && SoundBurstWanted(cfg);
        const bool wantHands = normalOn && localTarget && WantedClass(kClassHands, GroupOf(cfg, kClassHands));
        const bool wantWeapon = normalOn && localTarget && WantedClass(kClassWeapon, GroupOf(cfg, kClassWeapon));
        if (!wantedKind && !wantBurst && !(localTarget && wantWeapon)) continue;

        if (wantedKind || wantBurst) {
            const bool noHidden = target.visible && !LayeredClass(kind, group) && !wantBurst;
            const uint64_t normalKind = static_cast<uint64_t>(kind) |
                                        (noHidden ? NO_HIDDEN : 0);
            const uint64_t tableKind = normalKind | (wantBurst ? SOUND_BURST : 0);
            add(target.entity, tableKind);
            if (wantedKind && (kind == kClassEnemy || kind == kClassTeam || kind == kClassLocal)) {
                for (const uintptr_t weapon : weapons_of(target.entity))
                    pendingWeapons.emplace_back(weapon, normalKind);
            }
        }

        // First person: the arms entity, its children are the gloves and the models of
        // our weapons (owned by one of them) with their own attached children.
        if (localTarget && entityList && (wantHands || wantWeapon)) {
            uint32_t armsHandle = 0;
            uintptr_t arms = 0;
            if (proc.Read(target.entity + kOffHudModelArms, armsHandle))
                arms = entity_from_handle(armsHandle);
            if (arms && wantHands)
                add(arms, kClassHands);

            uintptr_t armsNode = 0;
            if (arms && proc.Read(arms + bo::m_pGameSceneNode, armsNode) && armsNode) {
                const auto localWeapons = weapons_of(target.entity);
                uintptr_t child = 0;
                if (proc.Read(armsNode + kOffNodeChild, child)) {
                    constexpr int MAX_CHILDREN = 32;
                    for (int i = 0; child && i < MAX_CHILDREN && count < MAX_ENTRIES; ++i) {
                        uintptr_t owner = 0;
                        if (proc.Read(child + kOffNodeOwner, owner) && owner) {
                            uint32_t ownerHandle = 0;
                            uintptr_t ownerOf = 0;
                            if (proc.Read(owner + kOffOwnerEntity, ownerHandle))
                                ownerOf = entity_from_handle(ownerHandle);
                            const bool weaponModel =
                                std::find(localWeapons.begin(), localWeapons.end(), ownerOf) !=
                                localWeapons.end();
                            const int subKind = weaponModel ? kClassWeapon : kClassHands;
                            if (WantedClass(subKind, GroupOf(cfg, subKind))) {
                                add(owner, static_cast<uint64_t>(subKind));
                                uintptr_t inner = 0;
                                if (proc.Read(child + kOffNodeChild, inner)) {
                                    for (int j = 0; inner && j < MAX_CHILDREN && count < MAX_ENTRIES; ++j) {
                                        uintptr_t attached = 0;
                                        if (proc.Read(inner + kOffNodeOwner, attached) && attached)
                                            add(attached, static_cast<uint64_t>(subKind));
                                        uintptr_t next = 0;
                                        if (!proc.Read(inner + kOffNodeNextSibling, next)) break;
                                        inner = next;
                                    }
                                }
                            }
                        }
                        uintptr_t next = 0;
                        if (!proc.Read(child + kOffNodeNextSibling, next)) break;
                        child = next;
                    }
                }
            }
        }
    }

    for (const auto& pw : pendingWeapons) {
        if (count >= MAX_ENTRIES) break;
        add(pw.first, pw.second);
    }

    if (!table.empty())
        proc.Write(page_ + TABLE, table.data(), table.size());
    proc.Write(page_ + DATA_COUNT, count);
}

void Impl::Calibrate() {
    const Memory::Process* p = procAtomic_.load();
    if (!p || !p->IsAttached() || p->Pid() != pid_ || !page_) return;
    const Memory::Process& proc = *p;

    int32_t owner = -1;
    if (!proc.Read(page_ + DATA_OWNER, owner)) return;
    if (owner != -1) return;

    uint32_t votes[OWNER_FIELDS]{};
    if (!proc.Read(page_ + DATA_VOTES, votes, sizeof(votes))) return;

    int best = 0;
    for (int k = 1; k < OWNER_FIELDS; ++k) {
        if (votes[k] > votes[best]) best = k;
    }
    uint32_t second = 0;
    for (int k = 0; k < OWNER_FIELDS; ++k) {
        if (k != best) second = std::max(second, votes[k]);
    }

    if (votes[best] >= 30 && votes[best] >= second * 4) {
        const int32_t offset = best * 8;
        if (proc.Write(page_ + DATA_OWNER, offset)) {
            SetStatus("");
            calibrateTold_ = false;
        }
        return;
    }

    uint32_t count = 0;
    proc.Read(page_ + DATA_COUNT, count);
    if (count == 0) {
        calibrateSince_ = std::chrono::steady_clock::now();
    } else if (!calibrateTold_ &&
               std::chrono::steady_clock::now() - calibrateSince_ > CALIBRATE_TELL) {
        calibrateTold_ = true;
        SetStatus(Format("no mesh matched the players yet (votes %u %u %u %u %u %u %u %u)",
                         votes[0], votes[1], votes[2], votes[3],
                         votes[4], votes[5], votes[6], votes[7]));
    }
}

void Impl::SetStatus(const std::string& text) {
    std::lock_guard<std::mutex> lock(statusMutex_);
    status_ = text;
}

bool Impl::Available() const {
    return initialized_.load() && hookInstalled_.load();
}

bool Impl::Active() const {
    return active_.load();
}

std::string Impl::Status() {
    std::lock_guard<std::mutex> lock(statusMutex_);
    if (!initialized_.load())
        return status_.empty() ? "not initialized" : status_;
    if (active_.load()) return "active";
    if (!status_.empty()) return status_;
    if (!hookInstalled_.load()) return "waiting for targets";
    return "hook installed, calibrating";
}

void Impl::SetHiddenBodies(const std::vector<uintptr_t>& pawns) {
    std::lock_guard<std::mutex> lock(dataMutex_);
    hiddenBodies_ = pawns;
}

void Impl::SetEntityList(uintptr_t entityList) {
    std::lock_guard<std::mutex> lock(dataMutex_);
    if (explicitEntityList_ == entityList) return;
    explicitEntityList_ = entityList;
    if (!entityList) fallbackEntityList_ = 0;
}

void Impl::Shutdown() {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    StopWorkerAndRestore();
}

Impl& Instance() {
    static Impl instance;
    return instance;
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
bool HasBehindWalls(int material) {
    // Every material text has a behind-walls variant (F_DISABLE_Z_BUFFERING),
    // so the hidden layer works for all four styles.
    return material >= kMaterialFlat && material < kMaterialCount;
}

bool Init(const Memory::Process& proc, uintptr_t clientBase) {
    return Instance().Init(proc, clientBase);
}

void Update(const Memory::Process& proc, uintptr_t clientBase,
            const std::vector<Target>& targets, const Config& cfg) {
    Instance().Update(proc, clientBase, targets, cfg);
}

bool Available() {
    return Instance().Available();
}

bool Active() {
    return Instance().Active();
}

std::string Status() {
    return Instance().Status();
}

void SetHiddenBodies(const std::vector<uintptr_t>& pawns) {
    Instance().SetHiddenBodies(pawns);
}

void SetEntityList(uintptr_t entityList) {
    Instance().SetEntityList(entityList);
}

void Shutdown() {
    Instance().Shutdown();
}

} // namespace MatChams
} // namespace Silenzio

