#pragma once
#include <string>

namespace rrbh {

// The mod's bHaptics workspace. [bHaptics] in the ini overrides it.
inline constexpr const char* kAppId = "6b2b748f9ef0984122de3205";
inline constexpr const char* kApiKey = "vSZOgv4l8Il5YV8wsChr";

// Read once, before the first hook is installed; only read after that.
struct Config {
    std::string app_id = kAppId;
    std::string api_key = kApiKey;
    bool debug_log = false;
    float weapons = 1.0f, melee = 1.0f, hands = 1.0f, movement = 1.0f, damage = 1.0f, bonus = 1.0f, death = 1.0f;
    float explosions = 1.0f, robots = 1.0f;
    bool angle_invert = false;
    float angle_offset = 0.0f;
};

extern Config g_config;
void load_config(const std::wstring& ini);

}  // namespace rrbh
