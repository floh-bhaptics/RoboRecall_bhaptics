#include "config.h"

#include <windows.h>

#include <cstdlib>

#include "log.h"

namespace rrbh {

Config g_config;

namespace {

std::string text(const std::wstring& ini, const wchar_t* section, const wchar_t* key) {
    wchar_t buf[256] = L"";
    GetPrivateProfileStringW(section, key, L"", buf, 256, ini.c_str());
    std::string out;
    for (const wchar_t* p = buf; *p; ++p)
        if (*p > 0x20 && *p < 0x7f) out += static_cast<char>(*p);  // ids and numbers only: no blanks, plain ASCII
    return out;
}

float number(const std::wstring& ini, const wchar_t* section, const wchar_t* key, float fallback) {
    const std::string s = text(ini, section, key);
    return s.empty() ? fallback : static_cast<float>(atof(s.c_str()));
}

}  // namespace

void load_config(const std::wstring& ini) {
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) log::info("no RoboRecall_bhaptics.ini: using defaults");
    const std::string id = text(ini, L"bHaptics", L"AppId"), key = text(ini, L"bHaptics", L"ApiKey");
    if (!id.empty()) g_config.app_id = id;
    if (!key.empty()) g_config.api_key = key;
    g_config.debug_log = number(ini, L"General", L"DebugLog", 0) != 0;
    g_config.weapons = number(ini, L"Intensity", L"Weapons", 1);
    g_config.melee = number(ini, L"Intensity", L"Melee", 1);
    g_config.hands = number(ini, L"Intensity", L"Hands", 1);
    g_config.movement = number(ini, L"Intensity", L"Movement", 1);
    g_config.damage = number(ini, L"Intensity", L"Damage", 1);
    g_config.bonus = number(ini, L"Intensity", L"Bonus", 1);
    g_config.explosions = number(ini, L"Intensity", L"Explosions", 1);
    g_config.robots = number(ini, L"Intensity", L"RobotExplosions", 1);
    g_config.death = number(ini, L"Intensity", L"Death", 1);
    g_config.angle_offset = number(ini, L"Direction", L"AngleOffset", 0);
    g_config.angle_invert = number(ini, L"Direction", L"AngleInvert", 0) != 0;
}

}  // namespace rrbh
