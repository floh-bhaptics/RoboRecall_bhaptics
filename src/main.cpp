// RoboRecall_bhaptics: a code-only mod for the game's own mod loader.
//
// The engine loads this DLL as an Unreal module (see plugin\): it calls the exported InitializeModule, which returns an
// IModuleInterface, and then its StartupModule. That interface is only a table of eight functions, so the mod is built
// without the engine's headers or its old Visual Studio.

#include <windows.h>

#include <string>

#include "config.h"
#include "effects.h"
#include "haptics.h"
#include "log.h"
#include "version.h"

namespace {

using namespace rrbh;

std::wstring g_folder;  // with the backslash at the end

DWORD WINAPI worker(void* installed) {
    for (int i = 0; !installed && i < 600; ++i) {  // the game's code wasn't loaded yet
        Sleep(100);
        if (effects::install()) break;
    }
    const bool started = haptics::start(g_folder + L"bhaptics_library.dll", g_config.app_id, g_config.api_key);
    bool greeted = false;
    for (;;) {
        if (started && !greeted && haptics::connected()) {
            log::info("connected to the bHaptics Player");
            haptics::play("Heartbeat");
            greeted = true;
        }
        log::flush();
        Sleep(500);
    }
}

void startup(HMODULE self) {
    static bool once = false;
    if (once) return;
    once = true;

    wchar_t path[1024] = L"";
    GetModuleFileNameW(self, path, 1024);
    g_folder = path;
    g_folder.resize(g_folder.find_last_of(L'\\') + 1);
    if (!log::open(g_folder + L"RoboRecall_bhaptics.log")) {  // e.g. a game folder that needs administrator rights
        wchar_t temp[MAX_PATH] = L"";
        GetTempPathW(MAX_PATH, temp);
        log::open(std::wstring(temp) + L"RoboRecall_bhaptics.log");
    }
    log::info("RoboRecall_bhaptics %s", RRBH_VERSION_STRING);
    load_config(g_folder + L"RoboRecall_bhaptics.ini");
    log::set_debug(g_config.debug_log);

    // our hooks and threads run until the process ends, whatever the engine does with its module
    HMODULE pinned = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       reinterpret_cast<const wchar_t*>(&worker), &pinned);

    const bool installed = effects::install();
    log::flush();
    if (const HANDLE thread = CreateThread(nullptr, 0, &worker, reinterpret_cast<void*>(static_cast<uintptr_t>(installed)), 0, nullptr))
        CloseHandle(thread);
}

// ---- IModuleInterface (Unreal 4.16) ----

HMODULE g_self = nullptr;

void* destroy(void* self, unsigned) { return self; }  // the object is static: nothing to free
void startup_module(void*) { startup(g_self); }
void nothing(void*) {}
void shutdown_module(void*) {
    haptics::stop_all();
    log::info("the game closes");
    log::flush();
}
bool yes(void*) { return true; }
bool no(void*) { return false; }

const void* const g_vtable[] = {
    reinterpret_cast<const void*>(&destroy),          // ~IModuleInterface
    reinterpret_cast<const void*>(&startup_module),   // StartupModule
    reinterpret_cast<const void*>(&nothing),          // PreUnloadCallback
    reinterpret_cast<const void*>(&nothing),          // PostLoadCallback
    reinterpret_cast<const void*>(&shutdown_module),  // ShutdownModule
    reinterpret_cast<const void*>(&no),               // SupportsDynamicReloading
    reinterpret_cast<const void*>(&yes),              // SupportsAutomaticShutdown
    reinterpret_cast<const void*>(&no),               // IsGameModule
};
struct {
    const void* const* vtable;
} g_module = {g_vtable};

}  // namespace

extern "C" __declspec(dllexport) void* InitializeModule() { return &g_module; }

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = self;
        DisableThreadLibraryCalls(self);
    }
    return TRUE;
}
