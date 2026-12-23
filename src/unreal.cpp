#include "unreal.h"

#include <windows.h>

#include <cstring>

#include "log.h"

namespace rrbh::ue {
namespace {

// FString is a TArray<TCHAR>; the engine allocates and reuses the memory
struct FString {
    wchar_t* data;
    int32_t num, max;
};
using FNameToString = void (*)(const uint64_t* self, FString* out);

// FName::FName(const TCHAR*, EFindName): constructors return `this`
using FNameConstruct = void* (*)(uint64_t* self, const wchar_t* text, int find_type);

FNameToString g_to_string = nullptr;
FNameConstruct g_construct = nullptr;
SRWLOCK g_name_lock = SRWLOCK_INIT;
FString g_name_buffer{};

}  // namespace

void* find_export(const wchar_t* module, const char* prefix, std::string* full_name) {
    const HMODULE dll = GetModuleHandleW(module);
    if (!dll) {
        log::error("%ls is not loaded", module);
        return nullptr;
    }
    const auto* base = reinterpret_cast<const uint8_t*>(dll);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress) {
        log::error("%ls has no exports", module);
        return nullptr;
    }
    const auto* exports = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + dir.VirtualAddress);
    const auto* names = reinterpret_cast<const DWORD*>(base + exports->AddressOfNames);
    const size_t length = strlen(prefix);
    const char* found = nullptr;
    int count = 0;
    for (DWORD i = 0; i < exports->NumberOfNames; ++i) {
        const char* name = reinterpret_cast<const char*>(base + names[i]);
        if (strncmp(name, prefix, length) != 0) continue;
        if (count++ == 0) found = name;
        if (count == 2) log::error("more than one %s:\n\t\t%s", prefix, found);
        if (count >= 2) log::error("\t%s", name);
    }
    if (count != 1) {
        if (count == 0) log::error("%ls has no %s", module, prefix);
        return nullptr;
    }
    if (full_name) *full_name = found;
    return reinterpret_cast<void*>(GetProcAddress(dll, found));
}

bool init_names() {
    g_to_string = reinterpret_cast<FNameToString>(
        find_export(L"RoboRecall-Core-Win64-Shipping.dll", "?ToString@FName@@QEBAXAEAVFString@@@Z"));
    g_construct = reinterpret_cast<FNameConstruct>(
        find_export(L"RoboRecall-Core-Win64-Shipping.dll", "??0FName@@QEAA@PEB_WW4EFindName@@@Z"));
    return g_to_string != nullptr;
}

uint64_t make_name(const wchar_t* text) {
    constexpr int kAdd = 1;  // FNAME_Add: also if the game doesn't have the name yet
    uint64_t name = 0;
    if (g_construct) g_construct(&name, text, kAdd);
    return name;
}

std::string name_text(uint64_t fname) {
    if (!g_to_string) return "?";
    std::string text;
    AcquireSRWLockExclusive(&g_name_lock);
    g_to_string(&fname, &g_name_buffer);
    for (int32_t i = 0; i < g_name_buffer.num && g_name_buffer.data[i]; ++i)
        text += g_name_buffer.data[i] < 0x80 ? static_cast<char>(g_name_buffer.data[i]) : '?';
    ReleaseSRWLockExclusive(&g_name_lock);
    return text;
}

std::string name_of(const void* object) { return object ? name_text(raw_name_of(object)) : "none"; }
std::string class_name_of(const void* object) { return object ? name_of(class_of(object)) : "none"; }

}  // namespace rrbh::ue
