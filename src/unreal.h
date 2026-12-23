#pragma once
// The little we need to know about the game's engine (Unreal 4.16, Epic's Robo Recall branch), without its headers.
//
// The game is a modular build: every engine module and the game's own code (Odin) is a DLL that exports its functions
// under their decorated C++ names. So everything is found by name; there are no fixed addresses or patterns.

#include <cstdint>
#include <string>

namespace rrbh::ue {

struct Vector { float x, y, z; };
struct Rotator { float pitch, yaw, roll; };

// Finds the one export whose decorated name starts with `prefix`, e.g. "?NotifyFired@AOdinWeapon@@". Null (and a line
// in the log) if there is none, or more than one. `full_name` receives the whole decorated name.
void* find_export(const wchar_t* module, const char* prefix, std::string* full_name = nullptr);

// UObjectBase: vtable, ObjectFlags + InternalIndex (4 + 4), ClassPrivate, NamePrivate (FName, 8), OuterPrivate
inline void* class_of(const void* object) { return *reinterpret_cast<void* const*>(static_cast<const char*>(object) + 0x10); }
inline uint64_t raw_name_of(const void* object) { return *reinterpret_cast<const uint64_t*>(static_cast<const char*>(object) + 0x18); }
inline void* outer_of(const void* object) { return *reinterpret_cast<void* const*>(static_cast<const char*>(object) + 0x20); }
inline void* vtable_of(const void* object) { return *static_cast<void* const*>(object); }

bool init_names();  // needs the Core module
uint64_t make_name(const wchar_t* text);        // the FName of a text, to compare with raw_name_of; 0 if that fails
std::string name_text(uint64_t fname);
std::string name_of(const void* object);        // the object's own name
std::string class_name_of(const void* object);  // e.g. "DamageType_Melee_C"

}  // namespace rrbh::ue
