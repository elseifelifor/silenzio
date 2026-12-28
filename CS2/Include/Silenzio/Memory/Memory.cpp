#include "Memory.h"

#include <tlhelp32.h>
#include <cctype>

namespace Silenzio {
namespace Memory {

namespace {

std::wstring ToLower(const std::wstring& s) {
    std::wstring out = s;
    for (auto& c : out)
        c = static_cast<wchar_t>(towlower(c));
    return out;
}

} // namespace

DWORD FindPid(const wchar_t* processName) {
    if (!processName || !*processName)
        return 0;

    const std::wstring target = ToLower(processName);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);

    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (ToLower(pe.szExeFile) == target) {
                pid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }

    CloseHandle(snap);
    return pid;
}

bool Process::Attach(const wchar_t* processName) {
    Close();

    pid_ = FindPid(processName);
    if (!pid_)
        return false;

    handle_ = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION |
                              PROCESS_QUERY_INFORMATION | PROCESS_CREATE_THREAD,
                          FALSE, pid_);
    if (!handle_ || handle_ == INVALID_HANDLE_VALUE) {
        handle_ = nullptr;
        pid_ = 0;
        return false;
    }
    return true;
}

void Process::Close() {
    if (handle_ && handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
    }
    handle_ = nullptr;
    pid_ = 0;
}

bool Process::Read(uintptr_t address, void* buffer, size_t size) const {
    if (!IsAttached() || !buffer || size == 0)
        return false;
    SIZE_T read = 0;
    return ReadProcessMemory(handle_, reinterpret_cast<LPCVOID>(address), buffer, size, &read) && read == size;
}

bool Process::Write(uintptr_t address, const void* buffer, size_t size) const {
    if (!IsAttached() || !buffer || size == 0)
        return false;
    SIZE_T written = 0;
    return WriteProcessMemory(handle_, reinterpret_cast<LPVOID>(address), buffer, size, &written) && written == size;
}

uintptr_t Process::ModuleBase(const wchar_t* moduleName) const {
    if (!IsAttached() || !moduleName)
        return 0;

    const std::wstring target = ToLower(moduleName);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid_);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);

    uintptr_t base = 0;
    if (Module32FirstW(snap, &me)) {
        do {
            if (ToLower(me.szModule) == target) {
                base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                break;
            }
        } while (Module32NextW(snap, &me));
    }

    CloseHandle(snap);
    return base;
}

size_t Process::ModuleSize(const wchar_t* moduleName) const {
    if (!IsAttached() || !moduleName)
        return 0;

    const std::wstring target = ToLower(moduleName);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid_);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);

    size_t size = 0;
    if (Module32FirstW(snap, &me)) {
        do {
            if (ToLower(me.szModule) == target) {
                size = static_cast<size_t>(me.modBaseSize);
                break;
            }
        } while (Module32NextW(snap, &me));
    }

    CloseHandle(snap);
    return size;
}

namespace {
std::wstring ToWideAscii(const char* s) {
    std::wstring out;
    if (!s) return out;
    while (*s) out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*s++)));
    return out;
}
} // namespace

bool Process::PatchCode(uintptr_t address, const void* bytes, size_t size) const {
    if (!IsAttached() || !address || !bytes || size == 0) return false;
    DWORD oldProtect = 0;
    if (!VirtualProtectEx(handle_, reinterpret_cast<void*>(address), size,
                          PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;
    SIZE_T written = 0;
    const bool ok = WriteProcessMemory(handle_, reinterpret_cast<void*>(address), bytes, size, &written) &&
                    written == size;
    DWORD ignored = 0;
    VirtualProtectEx(handle_, reinterpret_cast<void*>(address), size, oldProtect, &ignored);
    FlushInstructionCache(handle_, reinterpret_cast<void*>(address), size);
    return ok;
}

uintptr_t Process::AllocateRemote(size_t size, DWORD protection) const {
    if (!IsAttached() || size == 0) return 0;
    return reinterpret_cast<uintptr_t>(VirtualAllocEx(handle_, nullptr, size,
                                                      MEM_COMMIT | MEM_RESERVE, protection));
}

void Process::FreeRemote(uintptr_t address) const {
    if (IsAttached() && address)
        VirtualFreeEx(handle_, reinterpret_cast<void*>(address), 0, MEM_RELEASE);
}

bool Process::StartRemote(uintptr_t function, uintptr_t argument) const {
    if (!IsAttached() || !function) return false;
    HANDLE thread = CreateRemoteThread(handle_, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(function),
        reinterpret_cast<void*>(argument), 0, nullptr);
    if (!thread) return false;
    CloseHandle(thread);
    return true;
}

bool Process::CallRemote(uintptr_t function, uintptr_t argument, DWORD timeoutMs) const {
    if (!IsAttached() || !function) return false;
    HANDLE thread = CreateRemoteThread(handle_, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(function),
        reinterpret_cast<void*>(argument), 0, nullptr);
    if (!thread) return false;
    const bool finished = WaitForSingleObject(thread, timeoutMs) == WAIT_OBJECT_0;
    CloseHandle(thread);
    return finished;
}

uintptr_t Process::FindExport(const char* moduleName, const char* exportName) const {
    if (!IsAttached() || !moduleName || !exportName) return 0;
    const std::wstring wide = ToWideAscii(moduleName);
    const uintptr_t base = ModuleBase(wide.c_str());
    if (!base) return 0;

    const uint32_t pe = Read<uint32_t>(base + 0x3C);
    if (!pe) return 0;
    const uint32_t exports = Read<uint32_t>(base + pe + 0x88);
    if (!exports) return 0;
    const uint32_t nameCount = Read<uint32_t>(base + exports + 0x18);
    const uint32_t functions = Read<uint32_t>(base + exports + 0x1C);
    const uint32_t names = Read<uint32_t>(base + exports + 0x20);
    const uint32_t ordinals = Read<uint32_t>(base + exports + 0x24);
    if (!nameCount || !functions || !names || !ordinals) return 0;

    for (uint32_t i = 0; i < nameCount; ++i) {
        const uint32_t nameRva = Read<uint32_t>(base + names + 4 * i);
        if (!nameRva) continue;
        char name[256]{};
        if (!Read(base + nameRva, name, sizeof(name) - 1)) continue;
        if (strcmp(name, exportName) == 0) {
            const uint16_t ordinal = Read<uint16_t>(base + ordinals + 2 * i);
            const uint32_t funcRva = Read<uint32_t>(base + functions + 4 * ordinal);
            if (!funcRva) return 0;
            return base + funcRva;
        }
    }
    return 0;
}

uintptr_t Process::FindInterface(const char* moduleName, const char* interfaceName) const {
    const uintptr_t createInterface = FindExport(moduleName, "CreateInterface");
    if (!createInterface || !interfaceName) return 0;
    uint8_t code[64]{};
    if (!Read(createInterface, code, sizeof(code))) return 0;
    uintptr_t registration = 0;
    for (size_t i = 0; i + 7 <= sizeof(code); ++i) {
        if ((code[i] == 0x48 || code[i] == 0x4C) && code[i + 1] == 0x8B &&
            (code[i + 2] & 0xC7) == 0x05) {
            int32_t rel = 0;
            memcpy(&rel, &code[i + 3], sizeof(rel));
            registration = Read<uintptr_t>(createInterface + i + 7 + rel);
            break;
        }
    }
    for (int guard = 0; registration && guard < 256; ++guard) {
        const uintptr_t create = Read<uintptr_t>(registration);
        const uintptr_t namePtr = Read<uintptr_t>(registration + 8);
        char name[64]{};
        if (namePtr) Read(namePtr, name, sizeof(name) - 1);
        if (strcmp(name, interfaceName) == 0) {
            uint8_t lea[8]{};
            if (!Read(create, lea, sizeof(lea))) return 0;
            if (lea[0] == 0x48 && lea[1] == 0x8D && lea[2] == 0x05 && lea[7] == 0xC3) {
                int32_t rel = 0;
                memcpy(&rel, &lea[3], sizeof(rel));
                return create + 7 + rel;
            }
            return 0;
        }
        registration = Read<uintptr_t>(registration + 16);
    }
    return 0;
}

uintptr_t Process::FindSignature(const std::vector<std::uint8_t>& pattern,
                                 const char* moduleName) const {
    if (!IsAttached() || pattern.empty()) return 0;
    uintptr_t base = 0, size = 0;
    if (moduleName) {
        const std::wstring wide = ToWideAscii(moduleName);
        base = ModuleBase(wide.c_str());
        size = ModuleSize(wide.c_str());
    } else {
        base = ModuleBase(L"client.dll");
        size = ModuleSize(L"client.dll");
    }
    if (!base || size < pattern.size()) return 0;
    std::vector<uint8_t> buf(size);
    if (!Read(base, buf.data(), size)) return 0;
    const size_t plen = pattern.size();
    for (size_t i = 0; i + plen <= size; ++i) {
        bool ok = true;
        for (size_t j = 0; j < plen; ++j) {
            if (pattern[j] != 0 && buf[i + j] != pattern[j]) { ok = false; break; }
        }
        if (ok) return base + i;
    }
    return 0;
}

} // namespace Memory
} // namespace Silenzio
