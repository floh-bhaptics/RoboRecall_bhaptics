#include "script_log.h"

#include <windows.h>

#include <map>
#include <string>
#include <utility>

#include "log.h"
#include "unreal.h"

namespace rrbh::script_log {
namespace {

// Functions that run every frame would drown everything else: more than kBurst calls within a second mutes a function
// for a while, and for good after a few times.
constexpr int kBurst = 12, kStrikes = 4;
constexpr ULONGLONG kMuteMs = 20000;

struct Stat {
    std::string label;
    bool skip = false, announcer = false;
    ULONGLONG window = 0, muted_until = 0;
    int calls = 0, strikes = 0;
};

SRWLOCK g_lock = SRWLOCK_INIT;
// The name is part of the key: the address may be used for another function after a level change.
std::map<std::pair<const void*, uint64_t>, Stat> g_stats;

bool starts_with(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

}  // namespace

void on_call(const void* object, const void* function, const void* params) {
    if (!object || !function) return;
    const ULONGLONG now = GetTickCount64();
    std::string label;
    bool muted = false, announcer = false;

    AcquireSRWLockExclusive(&g_lock);
    Stat& stat = g_stats[{function, ue::raw_name_of(function)}];
    if (stat.label.empty()) {
        const std::string name = ue::name_of(function);
        stat.skip = starts_with(name, "ExecuteUbergraph") || name == "ReceiveTick" || name == "UserConstructionScript";
        stat.announcer = name == "NotifyPlayEventAnnouncerVO";
        stat.label = ue::name_of(ue::outer_of(function)) + "." + name;
    }
    if (!stat.skip && stat.strikes < kStrikes && now >= stat.muted_until) {
        if (now - stat.window > 1000) {
            stat.window = now;
            stat.calls = 0;
        }
        if (++stat.calls > kBurst) {
            ++stat.strikes;
            stat.muted_until = now + kMuteMs;
            stat.calls = 0;
            muted = true;
        }
        label = stat.label;
        announcer = stat.announcer;
    }
    ReleaseSRWLockExclusive(&g_lock);

    if (label.empty()) return;
    if (announcer && params) {  // its only parameter is the FName of the announcer's line
        log::debug("bp\t%s\t%s", label.c_str(), ue::name_text(*static_cast<const uint64_t*>(params)).c_str());
        return;
    }
    log::debug("bp\t%s\t%s%s", label.c_str(), ue::name_of(object).c_str(), muted ? "\t(muted: runs too often)" : "");
}

}  // namespace rrbh::script_log
