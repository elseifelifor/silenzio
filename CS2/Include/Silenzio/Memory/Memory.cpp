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

    handle_ = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION, FALSE, pid_);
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

} // namespace Memory
} // namespace Silenzio
