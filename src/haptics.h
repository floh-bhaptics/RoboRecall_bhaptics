#pragma once
// bhaptics_library.dll (bHaptics SDK2, tact-cpp2), loaded at runtime from the mod's own folder.
//
// Every SDK call blocks until its internal worker has handled it, so nothing here calls the SDK on the game's
// threads: play / stop only queue a command, and one thread of ours makes the calls. A missing DLL or player just means
// no haptics; the game is never held up.

#include <string>

namespace rrbh::haptics {

// Loads the DLL from `dll_path` and starts the connection (in the background). False if the DLL or an export is missing.
// Not from DllMain (it loads a DLL).
bool start(const std::wstring& dll_path, const std::string& app_id, const std::string& api_key);

bool connected();  // the player's websocket is up (a cheap atomic read in the SDK)

// Queue a workspace event. angle_x: degrees around the body (0 front), offset_y: -0.5 .. 0.5 (up / down).
void play(const char* event, float intensity = 1.0f, float duration = 1.0f, float angle_x = 0.0f, float offset_y = 0.0f);
// Queue a looping event (the SDK's playLoop): played max_count times with a pause of interval_ms in between, until stop(event).
void play_loop(const char* event, float intensity, int interval_ms, int max_count);
void stop(const char* event);  // stops every running instance of the event (the SDK's stopByEventId), a loop too
void stop_all();

}  // namespace rrbh::haptics
