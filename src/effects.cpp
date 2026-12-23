#include "effects.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <minhook/include/MinHook.h>

#include "config.h"
#include "haptics.h"
#include "log.h"
#include "script_log.h"
#include "unreal.h"

// All of the game's functions below run on its game thread, so the state here needs no locks.
// Objects of the game are only remembered to be compared, never read later: they may be gone by then. The exceptions are
// the player, whose own Tick renews it, and the player's motion controllers.

namespace rrbh::effects {
namespace {

constexpr const wchar_t* kOdin = L"RoboRecall-Odin-Win64-Shipping.dll";
constexpr const wchar_t* kEngine = L"RoboRecall-Engine-Win64-Shipping.dll";
constexpr const wchar_t* kCoreUObject = L"RoboRecall-CoreUObject-Win64-Shipping.dll";

using Object = void;  // some UObject of the game

double now() {
    static const double period = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1.0 / static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * period;
}

// True at most once per `seconds`
struct Cooldown {
    double last = -1000.0;
    bool ready(double seconds) {
        const double t = now();
        if (t - last < seconds) return false;
        last = t;
        return true;
    }
};

// ---- the player ------------------------------------------------------------------------------------------------------

Object* g_player = nullptr;  // the AOdinPlayerCharacter, from its Tick

ue::Vector* (*g_actor_location)(const Object* self, ue::Vector* out) = nullptr;    // AActor::K2_GetActorLocation
ue::Rotator* (*g_view_rotation)(const Object* self, ue::Rotator* out) = nullptr;  // AOdinPlayerCharacter::GetViewRotation
Object* (*g_pawn_controller)(const Object* self) = nullptr;                       // APawn::GetController
ue::Vector* (*g_component_location)(const Object* self, ue::Vector* out) = nullptr;  // USceneComponent::K2_GetComponentLocation

// bHaptics angle (degrees, counter-clockwise: 90 is left, 270 right) of a world direction pointing from the player to
// the source. Unreal's yaw runs clockwise (x forward, y right).
float angle_to(const ue::Vector& to_source) {
    if (!g_player || !g_view_rotation || (std::abs(to_source.x) < 0.001f && std::abs(to_source.y) < 0.001f)) return 0.0f;
    ue::Rotator view{};
    g_view_rotation(g_player, &view);
    const float yaw = std::atan2(to_source.y, to_source.x) * 57.29578f;
    float angle = view.yaw - yaw;
    if (g_config.angle_invert) angle = -angle;
    angle = std::fmod(angle + g_config.angle_offset, 360.0f);
    return angle < 0.0f ? angle + 360.0f : angle;
}

float length(const ue::Vector& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

ue::Vector from_player_to(const ue::Vector& point) {
    if (!g_player || !g_actor_location) return {};
    ue::Vector me{};
    g_actor_location(g_player, &me);
    return {point.x - me.x, point.y - me.y, point.z - me.z};
}

// ---- which hand ------------------------------------------------------------------------------------------------------

enum { kLeft = 0, kRight = 1, kUnknown = -1 };  // EControllerHand

struct Hand {
    Object* holds = nullptr;      // the actor whose grab point this hand holds
    double since = 0.0;
    float recoil = 0.0f;          // strength of the recoil of the gun in this hand, 0 if it holds something else
    bool may_be_empty = false;    // the trigger was pulled, but no shot came yet
    double empty_at = 0.0;
    float throw_strength = 0.0f;  // let go in this frame, and fast enough for a throw
    Object* held_before = nullptr;
    double let_go = -1000.0;

    // The motion controller belongs to the player, so it lives as long as g_player
    Object* controller = nullptr;
    static constexpr int kSamples = 24;
    struct Sample {
        double time = -1000.0;
        ue::Vector place{};  // relative to the player, so a teleport is no movement
    } samples[kSamples];
    int next = 0;
} g_hands[2];

// cm/s over the last moments: the fastest 30 ms or so within 0.12 s. The clock is the real one, not the game's, which
// runs slower in slow motion.
float hand_speed(int hand) {
    const Hand& h = g_hands[hand];
    const double t = now();
    float best = 0.0f;
    for (const Hand::Sample& a : h.samples) {
        if (t - a.time > 0.12) continue;
        for (const Hand::Sample& b : h.samples) {
            const double dt = b.time - a.time;
            if (dt < 0.02 || dt > 0.045) continue;
            const float d = length({b.place.x - a.place.x, b.place.y - a.place.y, b.place.z - a.place.z});
            best = std::max(best, d / static_cast<float>(dt));
        }
    }
    return best;
}

void track_hands() {
    if (!g_component_location) return;
    for (Hand& h : g_hands) {
        if (!h.controller) continue;
        ue::Vector place{};
        g_component_location(h.controller, &place);
        h.samples[h.next] = {now(), from_player_to(place)};
        h.next = (h.next + 1) % Hand::kSamples;
    }
}

int hand_of(const Object* actor) {
    if (!actor) return kUnknown;
    const bool left = g_hands[kLeft].holds == actor, right = g_hands[kRight].holds == actor;
    if (left && right) return g_hands[kLeft].since <= g_hands[kRight].since ? kLeft : kRight;  // the first one has the trigger
    if (left) return kLeft;
    return right ? kRight : kUnknown;
}

bool holding(int hand, const Object* actor) {
    const Hand& h = g_hands[hand];
    return h.holds == actor || (h.held_before == actor && now() - h.let_go < 0.5);
}

// An effect of a hand that isn't known yet: the game usually vibrates that controller right after it. A punch is such a
// case, and so is everything with an empty hand.
struct Pending {
    const char* event;
    float intensity;
    const Object* actor;
    double deadline;
};
std::vector<Pending> g_pending;

void play_on(const char* event, int hand, float intensity) {
    haptics::play((std::string(event) + (hand == kLeft ? "_L" : "_R")).c_str(), intensity);
}

void play_hand(const char* event, const Object* actor, float intensity) {
    const int hand = hand_of(actor);
    if (hand != kUnknown) return play_on(event, hand, intensity);
    if (g_pending.size() < 16) g_pending.push_back({event, intensity, actor, now() + 0.04});
}

void update_pending() {
    for (size_t i = 0; i < g_pending.size();) {
        const Pending p = g_pending[i];
        const int hand = hand_of(p.actor);
        if (hand == kUnknown && now() < p.deadline) {
            ++i;
            continue;
        }
        g_pending.erase(g_pending.begin() + static_cast<std::ptrdiff_t>(i));
        if (hand != kUnknown) {
            play_on(p.event, hand, p.intensity);
            continue;
        }
        // the hand that moves is the one that hits
        const float left = hand_speed(kLeft), right = hand_speed(kRight);
        log::debug("%s: hand unknown, speed left %.0f right %.0f", p.event, left, right);
        if (left >= right) play_on(p.event, kLeft, p.intensity);
        if (right >= left) play_on(p.event, kRight, p.intensity);
    }
}

// ---- in the belly ----------------------------------------------------------------------------------------------------

struct {
    double time = -1000.0;
    float intensity = 0.0f;
} g_last_rumble;

void rumble(const char* why, float intensity) {
    log::debug("rumble\t%s\t%.2f", why, intensity);
    if (intensity < 0.1f) return;
    if (now() - g_last_rumble.time < 0.2 && intensity <= g_last_rumble.intensity) return;  // several at once: the strongest
    g_last_rumble.time = now();
    g_last_rumble.intensity = intensity;
    haptics::play("BellyRumble", std::min(intensity, 1.0f));
}

// Full strength up to `near_cm`, fading to nothing at `far_cm`
void rumble_from(const char* why, const Object* actor, float strength, float near_cm, float far_cm) {
    if (!g_player || !g_actor_location || !actor) return;
    ue::Vector place{};
    g_actor_location(actor, &place);
    const float distance = length(from_player_to(place));
    log::debug("%s\t%s\t%.0f m away", why, ue::class_name_of(actor).c_str(), distance / 100.0f);
    const float fade = std::clamp((far_cm - distance) / (far_cm - near_cm), 0.0f, 1.0f);
    rumble(why, strength * fade * g_config.explosions);
}

// ---- hooks -----------------------------------------------------------------------------------------------------------
// One per game function: `X_original` calls the game's code. The parameters are the ones of the Mod Kit's source.

#define RRBH_HOOK(result, name, ...)                \
    result (*name##_original)(__VA_ARGS__) = nullptr; \
    result name##_hook(__VA_ARGS__)

// The trigger of the gun: between AOdinWeapon::NotifyFired and AOdinCharacter::NotifyWeaponFired, which follows right
// after it, the Blueprint fires the shot. Both also come when the gun is empty, but then there is no bullet and no
// vibration. The revolver only shoots a moment later.
struct {
    const Object* weapon = nullptr;
    bool shot = false;
} g_trigger;

const Object* g_equipped = nullptr;
bool g_equipping = false;  // a gun came into a hand in this frame, and it isn't known yet whether from a holster

void finish_equip() {
    if (g_equipping) {
        g_equipping = false;
        play_hand("Equip", g_equipped, g_config.hands);
    }
}

// A gun that doesn't fire: after a trigger pull without a shot
void gun_empty(int hand) {
    g_hands[hand].may_be_empty = false;
    log::debug("empty gun\thand %d", hand);
    play_on("GunEmpty", hand, g_config.weapons);
}

// AOdinPlayerCharacter::Tick
RRBH_HOOK(void, PlayerTick, Object* self, float delta) {
    if (self != g_player) {
        log::debug("player\t%s", ue::class_name_of(self).c_str());
        g_player = self;
        g_hands[kLeft] = g_hands[kRight] = {};
        g_pending.clear();
        g_equipping = false;
    }
    g_trigger = {};
    finish_equip();
    if (!g_pending.empty()) update_pending();
    for (int hand : {kLeft, kRight}) {
        Hand& h = g_hands[hand];
        if (h.throw_strength > 0.0f) play_on("Throw", hand, h.throw_strength);
        h.throw_strength = 0.0f;
        if (h.may_be_empty && now() > h.empty_at) gun_empty(hand);
    }
    track_hands();
    PlayerTick_original(self, delta);
}

Cooldown g_melee_cooldown[2];
double g_last_melee = -1000.0;

void melee(int hand, float strength) {
    g_last_melee = now();
    if (g_melee_cooldown[hand].ready(0.1)) play_on("Melee", hand, strength * g_config.melee);
}

void recoil(int hand) {
    Hand& h = g_hands[hand];
    h.may_be_empty = false;
    play_on("Recoil", hand, h.recoil * g_config.weapons);
}

// APlayerController::PlayHapticEffect(UHapticFeedbackEffect_Base*, EControllerHand, float Scale, bool bLoop)
// `hand` is passed on as it came; in some engine versions it is a TEnumAsByte, then it is a pointer to the value.
bool g_hand_by_reference = false;
RRBH_HOOK(void, PlayHapticEffect, Object* self, Object* effect, uintptr_t hand, float scale, bool loop) {
    const int h = g_hand_by_reference ? *reinterpret_cast<const uint8_t*>(hand) : static_cast<uint8_t>(hand);
    const std::string name = ue::name_of(effect);
    log::debug("vibration\t%s\thand %d\tscale %.2f", name.c_str(), h, scale);
    if (h == kLeft || h == kRight) {
        if (name == "PistolBump") {  // hitting something with the hand or the gun, before any damage
            melee(h, 0.7f);
        } else if (name.find("Shoot") != std::string::npos) {
            if (g_trigger.weapon) {
                g_trigger.shot = true;  // the recoil follows in WeaponFired
            } else if (!g_pending.empty()) {  // the game also uses this one for a hit that destroys a robot
                const Pending p = g_pending.front();
                g_pending.erase(g_pending.begin());
                play_on(p.event, h, p.intensity);
            } else if (g_hands[h].recoil > 0.0f && now() - g_last_melee > 0.1) {
                recoil(h);
            }
        }
    }
    PlayHapticEffect_original(self, effect, hand, scale, loop);
}

// A projectile or weapon is recognized by its C++ class: Blueprint classes share the vtable of the C++ class they derive
// from, and every BeginPlay goes through the C++ base class.
std::vector<void*> g_projectile_vtables, g_weapon_vtables;
void remember(std::vector<void*>& vtables, const Object* object) {
    void* v = ue::vtable_of(object);
    if (std::find(vtables.begin(), vtables.end(), v) == vtables.end()) vtables.push_back(v);
}
bool is_one_of(const std::vector<void*>& vtables, const Object* object) {
    return object && std::find(vtables.begin(), vtables.end(), ue::vtable_of(object)) != vtables.end();
}

RRBH_HOOK(void, ProjectileBeginPlay, Object* self) {
    remember(g_projectile_vtables, self);
    if (g_trigger.weapon) g_trigger.shot = true;
    ProjectileBeginPlay_original(self);
}
RRBH_HOOK(void, WeaponBeginPlay, Object* self) {
    remember(g_weapon_vtables, self);
    WeaponBeginPlay_original(self);
}

float recoil_strength(const std::string& gun) {
    const auto is = [&gun](const char* part) { return gun.find(part) != std::string::npos; };
    return is("Shotgun") ? 1.0f : is("Revolver") ? 0.9f : is("Rifle") ? 0.6f : is("Pistol") ? 0.7f : 0.8f;
}

// UOdinGrabInteractionComponent::NotifyBeginInteraction(UMotionControllerComponent*, AActor* HandActor, EControllerHand,
// UPrimitiveComponent*): a hand grabs something. Every grab point is a component of the actor it belongs to.
RRBH_HOOK(void, BeginInteraction, Object* self, Object* controller, Object* hand_actor, uint8_t hand, Object* component) {
    if (hand <= kRight) {
        Object* owner = ue::outer_of(self);
        Hand& h = g_hands[hand];
        if (h.holds) {
            h.held_before = h.holds;
            h.let_go = now();
        }
        h.holds = owner;
        h.since = now();
        h.recoil = 0.0f;
        h.may_be_empty = false;
        h.throw_strength = 0.0f;  // tearing off a limb: the hand lets go of the robot and holds the limb instead
        if (h.controller != controller) {
            h.controller = controller;
            for (Hand::Sample& sample : h.samples) sample = {};
        }
        if (log::debug_on())
            log::debug("grab\thand %d\t%s\t%s", hand, ue::class_name_of(owner).c_str(), ue::name_of(self).c_str());
        if (is_one_of(g_projectile_vtables, owner))
            play_on("Catch", hand, g_config.hands);
        else if (is_one_of(g_weapon_vtables, owner))
            h.recoil = recoil_strength(ue::class_name_of(owner));  // its effect: see WeaponEquipped
        else
            play_on("Grab", hand, g_config.hands);
    }
    BeginInteraction_original(self, controller, hand_actor, hand, component);
}

RRBH_HOOK(void, EndInteraction, Object* self, Object* controller, Object* hand_actor, uint8_t hand) {
    // first the game: whatever it does on letting go still belongs to this hand
    Object* owner = ue::outer_of(self);
    EndInteraction_original(self, controller, hand_actor, hand);
    if (hand <= kRight && g_hands[hand].holds == owner) {
        Hand& h = g_hands[hand];
        h.held_before = owner;
        h.let_go = now();
        h.holds = nullptr;
        h.recoil = 0.0f;
        h.may_be_empty = false;
        // Dropped or thrown? That is only a question of speed. Played with the next frame, see BeginInteraction.
        constexpr float kSlow = 130.0f, kFast = 500.0f;  // cm/s
        const float speed = hand_speed(hand);
        if (speed > kSlow) h.throw_strength = std::clamp(0.4f + 0.6f * (speed - kSlow) / (kFast - kSlow), 0.4f, 1.0f) * g_config.hands;
        log::debug("let go\thand %d\t%.0f cm/s%s", hand, speed, speed > kSlow ? ", thrown" : "");
    }
}

// AOdinWeapon::NotifyEquipped(AOdinCharacter*)
RRBH_HOOK(void, WeaponEquipped, Object* self, Object* character) {
    if (character && character == g_player) {
        if (log::debug_on()) log::debug("equip\t%s", ue::class_name_of(self).c_str());
        finish_equip();  // the other hand's, in the same frame
        g_equipped = self;
        g_equipping = true;  // see gun_from_holster
    }
    WeaponEquipped_original(self, character);
}

// HolsterComponent_C "Gun Grabbed" (Blueprint): follows right after WeaponEquipped. The components are called "Leg Left
// Holster", "Leg Right Holster", "Back Left Holster" and "Back Right Holster".
void gun_from_holster(const Object* holster) {
    const std::string name = ue::name_of(holster);
    log::debug("from holster\t%s", name.c_str());
    if (!g_equipping) return;
    g_equipping = false;
    const bool shoulder = name.find("Back") != std::string::npos, left = name.find("Left") != std::string::npos;
    play_on(shoulder ? "Unholster_Shoulder" : "Unholster_Hip", left ? kLeft : kRight, g_config.hands);
}

// AOdinWeapon::NotifyFired(): the trigger is pulled
RRBH_HOOK(void, TriggerPulled, Object* self) {
    g_trigger.weapon = self;
    g_trigger.shot = false;
    TriggerPulled_original(self);
}

// AOdinCharacter::NotifyWeaponFired(AOdinWeapon*)
RRBH_HOOK(void, WeaponFired, Object* self, Object* weapon) {
    const bool shot = g_trigger.weapon == weapon && g_trigger.shot;
    g_trigger = {};
    if (self == g_player && weapon) {
        const std::string name = ue::class_name_of(weapon);
        const int hand = hand_of(weapon);
        log::debug("fired\t%s\thand %d\t%s", name.c_str(), hand, shot ? "shot" : "no shot yet");
        if (hand != kUnknown) {
            if (shot) {
                recoil(hand);
            } else if (name.find("Pistol") != std::string::npos || name.find("Shotgun") != std::string::npos) {
                gun_empty(hand);
            } else if (name.find("Revolver") != std::string::npos) {
                g_hands[hand].may_be_empty = true;
                g_hands[hand].empty_at = now() + 0.15;
            }  // others may charge first: nothing until they really shoot
        }
    }
    WeaponFired_original(self, weapon);
}

// AOdinProjectile::NotifyProjectileDeflected(APlayerController* DeflectedBy, AActor* Deflector, FHitResult const&, FVector)
RRBH_HOOK(void, ProjectileDeflected, Object* self, Object* player_controller, Object* deflector, const void* hit, ue::Vector* impulse) {
    if (log::debug_on()) log::debug("deflected\tby %s", ue::class_name_of(deflector).c_str());
    play_hand("Deflect", deflector, g_config.melee);
    ProjectileDeflected_original(self, player_controller, deflector, hit, impulse);
}

// AOdinPlayerCharacter::NotifyPlayerTeleported(FTransform const&, FTransform const&)
RRBH_HOOK(void, PlayerTeleported, Object* self, const void* from, const void* to) {
    log::debug("teleport");
    haptics::play("Teleport", g_config.movement);
    PlayerTeleported_original(self, from, to);
}

// ---- damage ----

// While the player takes damage: where it came from
struct {
    bool active = false, known = false;
    ue::Vector to_source{};
} g_hit;

Cooldown g_impact_cooldown, g_rip_cooldown, g_death_cooldown, g_near_miss_cooldown;

void rip_apart(const char* why) {
    if (!g_rip_cooldown.ready(0.3)) return;
    log::debug("rip apart\t%s", why);
    haptics::play("RipApart", g_config.melee);
}

// AOdinCharacter::BlueprintModifyAnyDamage(float, AController const* Instigator, AActor const* Causer, UDamageType const*):
// called for every damage any character takes, with the damage type
RRBH_HOOK(float, AnyDamage, Object* self, float damage, const Object* instigator, const Object* causer, const Object* type) {
    const float result = AnyDamage_original(self, damage, instigator, causer, type);
    if (log::debug_on())
        log::debug("damage\tto %s\t%.1f\t%s\tby %s\thand %d", self == g_player ? "the player" : ue::class_name_of(self).c_str(),
                   result, ue::class_name_of(type).c_str(), ue::class_name_of(causer).c_str(), hand_of(causer));
    if (self != g_player && g_player && instigator && g_pawn_controller && instigator == g_pawn_controller(g_player)) {
        const std::string name = ue::class_name_of(type);
        if (name.find("Melee") != std::string::npos || name.find("Whip") != std::string::npos) {
            const int hand = hand_of(causer);
            if (hand != kUnknown) {
                melee(hand, 1.0f);
            } else {
                g_last_melee = now();
                play_hand("Melee", causer, g_config.melee);
            }
        } else if (name.find("Dismember") != std::string::npos) {
            rip_apart("damage type");
        }
    }
    return result;
}

// AOdinCharacter::BlueprintModifyPointDamage(float, FHitResult const&, FVector const& ShotDirection, ...)
RRBH_HOOK(float, PointDamage, Object* self, float damage, const void* hit, const ue::Vector* shot, const Object* instigator,
          const Object* causer, const Object* type) {
    if (g_hit.active && self == g_player && shot) {
        g_hit.known = true;
        g_hit.to_source = {-shot->x, -shot->y, -shot->z};
    }
    return PointDamage_original(self, damage, hit, shot, instigator, causer, type);
}

// AOdinCharacter::BlueprintModifyRadialDamage(float, FVector const& Origin, TArray<FHitResult> const&, float, float, ...)
RRBH_HOOK(float, RadialDamage, Object* self, float damage, const ue::Vector* origin, const void* hits, float inner, float outer,
          const Object* instigator, const Object* causer, const Object* type) {
    if (g_hit.active && self == g_player && origin) {
        g_hit.known = true;
        g_hit.to_source = from_player_to(*origin);
    }
    return RadialDamage_original(self, damage, origin, hits, inner, outer, instigator, causer, type);
}

// AOdinPlayerCharacter::TakeDamage(float, FDamageEvent const&, AController*, AActor*): returns the damage actually taken
RRBH_HOOK(float, PlayerTakeDamage, Object* self, float damage, const void* event, Object* instigator, Object* causer) {
    g_hit = {};
    if (causer && causer != self && g_actor_location) {  // the fallback; a shot or an explosion knows better
        ue::Vector where{};
        g_actor_location(causer, &where);
        g_hit.to_source = from_player_to(where);
    }
    g_hit.active = true;
    const float taken = PlayerTakeDamage_original(self, damage, event, instigator, causer);
    g_hit.active = false;
    if (taken > 0.0f) {
        const float angle = angle_to(g_hit.to_source);
        log::debug("hurt\t%.1f\tangle %.0f%s", taken, angle, g_hit.known ? "" : " (from the causer's place)");
        if (g_impact_cooldown.ready(0.08))
            haptics::play("Impact", std::clamp(0.6f + taken / 100.0f, 0.6f, 1.0f) * g_config.damage, 1.0f, angle);
    }
    return taken;
}

// AOdinPlayerCharacter::NotifyPlayerDeath()
RRBH_HOOK(void, PlayerDeath, Object* self) {
    log::debug("death");
    if (g_death_cooldown.ready(2.0)) haptics::play("Death", g_config.death);
    PlayerDeath_original(self);
}

// The patterns are swooshes from the front to the back, one for each side, so they aren't rotated.
void near_miss(const char* how, const ue::Vector& point) {
    if (!g_near_miss_cooldown.ready(0.15)) return;
    const float angle = angle_to(from_player_to(point));
    log::debug("near miss\t%s\tangle %.0f", how, angle);
    play_on("NearMiss", angle < 180.0f ? kLeft : kRight, g_config.damage);
}

// AOdinPlayerController::NotifyNearMiss(AOdinProjectile*, FVector ClosestApproachPoint, FVector BulletTravelDir)
RRBH_HOOK(void, NearMiss, Object* self, Object* projectile, ue::Vector* point, ue::Vector* direction) {
    if (point) near_miss("fast", *point);
    NearMiss_original(self, projectile, point, direction);
}

// AOdinPlayerController::NotifyProjectileSlowdownPassby(AOdinProjectile*): the same for a bullet in slow motion, which
// NotifyNearMiss leaves out
RRBH_HOOK(void, SlowPassby, Object* self, Object* projectile) {
    if (projectile && g_actor_location) {
        ue::Vector place{};
        g_actor_location(projectile, &place);
        near_miss("slow", place);
    }
    SlowPassby_original(self, projectile);
}

// UBrokenLimbControllerBase::CreateGoreStubComponent(UStaticMesh*): a robot loses a limb. Shots do that too, so it only
// counts with both hands on that robot.
RRBH_HOOK(Object*, LimbBroken, Object* self, Object* mesh) {
    const Object* robot = ue::outer_of(self);
    const bool left = holding(kLeft, robot), right = holding(kRight, robot);
    if (log::debug_on()) log::debug("limb broken\t%s\theld by left %d right %d", ue::class_name_of(robot).c_str(), left, right);
    if (left && right) rip_apart("limb");
    return LimbBroken_original(self, mesh);
}

// ---- score ----

float (*g_multiplier_progress)(const Object* self) = nullptr;  // 0..1 on the way to the next multiplier

// AOdinPlayerState::GiveMultiplierEnergy(float): the progress starts over when the multiplier goes up
RRBH_HOOK(void, GiveMultiplierEnergy, Object* self, float energy) {
    const float before = g_multiplier_progress ? g_multiplier_progress(self) : 0.0f;
    GiveMultiplierEnergy_original(self, energy);
    const float after = g_multiplier_progress ? g_multiplier_progress(self) : 0.0f;
    if (energy > 0.0f && after < before - 0.001f) {
        log::debug("multiplier up");
        haptics::play("Bonus", 0.6f * g_config.bonus);
    }
}

// AOdinPlayerState::UpdateBuffCacheUpToLevel(int32): called with the player's level at the start and on every level up
int g_level = 0;
RRBH_HOOK(void, PlayerLevel, Object* self, int32_t level) {
    log::debug("player level\t%d", level);
    if (g_level > 0 && level > g_level) haptics::play("Bonus", g_config.bonus);
    g_level = level;
    PlayerLevel_original(self, level);
}

// AOdinPlayerState::GivePlayerPerformanceBonus(bool MissionSuccess): the end of a mission
RRBH_HOOK(int32_t, MissionEnd, Object* self, bool success) {
    log::debug("mission end\tsuccess %d", success);
    if (success) haptics::play("LevelSuccess", g_config.bonus);
    return MissionEnd_original(self, success);
}

// ---- Blueprint events ----

// APlayerCameraManager::PlayCameraShake(TSubclassOf<UCameraShake>, float Scale, ECameraAnimPlaySpace::Type, FRotator).
// Only the scale is read, everything else is passed on as it came.
RRBH_HOOK(void*, CameraShake, Object* self, uintptr_t type, float scale, uintptr_t space, void* rotation) {
    rumble("camera shake", scale * g_config.explosions);
    return CameraShake_original(self, type, scale, space, rotation);
}

// Some things only happen in Blueprint. These events are recognized by their name; comparing it is one 64-bit number.
struct {
    uint64_t gun_grabbed = 0, begin_play = 0, death_effects = 0, landed = 0;
} g_names;

void on_script(const Object* self, const Object* function, const void* params) {
    if (!self || !function) return;
    const uint64_t name = ue::raw_name_of(function);
    if (name == g_names.gun_grabbed && name) {
        gun_from_holster(self);
    } else if (name == g_names.begin_play && name) {
        // the base class of all explosions: grenades, rockets, crawlers, the big robots' ground pound, ...
        if (ue::name_of(ue::outer_of(function)) == "ExplosionBase_C") rumble_from("explosion", self, 1.0f, 300.0f, 2500.0f);
    } else if (name == g_names.death_effects && name) {
        rumble_from("robot destroyed", self, 0.5f * g_config.robots, 150.0f, 1000.0f);
    } else if (name == g_names.landed && name) {
        const std::string type = ue::class_name_of(self);
        if (type.find("BigBot") != std::string::npos || type.find("Boss") != std::string::npos)
            rumble_from("big robot landed", self, 1.0f, 1500.0f, 10000.0f);
    }
    if (log::debug_on()) script_log::on_call(self, function, params);
}

// UObject::ProcessEvent(UFunction*, void*): C++ calls Blueprint
RRBH_HOOK(void, ProcessEvent, Object* self, Object* function, void* params) {
    on_script(self, function, params);
    ProcessEvent_original(self, function, params);
}
// UObject::CallFunction(FFrame&, void* const, UFunction*): Blueprint calls anything
RRBH_HOOK(void, CallFunction, Object* self, void* stack, void* result, Object* function) {
    on_script(self, function, nullptr);
    CallFunction_original(self, stack, result, function);
}

// ---- installing ------------------------------------------------------------------------------------------------------

template <typename F>
bool hook(const wchar_t* module, const char* prefix, F* detour, F** original, std::string* full_name = nullptr) {
    void* target = ue::find_export(module, prefix, full_name);
    if (!target) return false;
    MH_STATUS status = MH_CreateHook(target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(original));
    if (status == MH_OK) status = MH_EnableHook(target);
    if (status != MH_OK) log::error("could not hook %s: %s", prefix, MH_StatusToString(status));
    return status == MH_OK;
}

template <typename F>
void import(F& function, const wchar_t* module, const char* prefix) {
    function = reinterpret_cast<F>(ue::find_export(module, prefix));
}

}  // namespace

bool install() {
    if (!GetModuleHandleW(kOdin)) return false;

    if (ue::init_names()) {
        g_names.gun_grabbed = ue::make_name(L"Gun Grabbed");
        g_names.begin_play = ue::make_name(L"ReceiveBeginPlay");
        g_names.death_effects = ue::make_name(L"SpawnDeathEffects");
        g_names.landed = ue::make_name(L"OnLanded");
    }
    import(g_actor_location, kEngine, "?K2_GetActorLocation@AActor@@");
    import(g_component_location, kEngine, "?K2_GetComponentLocation@USceneComponent@@");
    import(g_pawn_controller, kEngine, "?GetController@APawn@@");
    import(g_view_rotation, kOdin, "?GetViewRotation@AOdinPlayerCharacter@@");
    import(g_multiplier_progress, kOdin, "?GetNormalizedMultiplierEnergyToNextLevel@AOdinPlayerState@@");

    const MH_STATUS status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) {
        log::error("MinHook: %s", MH_StatusToString(status));
        return true;  // trying again would not help
    }

    int done = 0, all = 0;
#define RRBH_INSTALL(module, prefix, name) ++all, done += hook(module, prefix, &name##_hook, &name##_original)
    RRBH_INSTALL(kOdin, "?Tick@AOdinPlayerCharacter@@", PlayerTick);
    RRBH_INSTALL(kOdin, "?NotifyPlayerTeleported@AOdinPlayerCharacter@@", PlayerTeleported);
    RRBH_INSTALL(kOdin, "?NotifyPlayerDeath@AOdinPlayerCharacter@@", PlayerDeath);
    RRBH_INSTALL(kOdin, "?TakeDamage@AOdinPlayerCharacter@@", PlayerTakeDamage);
    RRBH_INSTALL(kOdin, "?BlueprintModifyAnyDamage@AOdinCharacter@@", AnyDamage);
    RRBH_INSTALL(kOdin, "?BlueprintModifyPointDamage@AOdinCharacter@@", PointDamage);
    RRBH_INSTALL(kOdin, "?BlueprintModifyRadialDamage@AOdinCharacter@@", RadialDamage);
    RRBH_INSTALL(kOdin, "?NotifyFired@AOdinWeapon@@", TriggerPulled);
    RRBH_INSTALL(kOdin, "?NotifyWeaponFired@AOdinCharacter@@", WeaponFired);
    RRBH_INSTALL(kOdin, "?NotifyEquipped@AOdinWeapon@@", WeaponEquipped);
    RRBH_INSTALL(kOdin, "?BeginPlay@AOdinWeapon@@", WeaponBeginPlay);
    RRBH_INSTALL(kOdin, "?BeginPlay@AOdinProjectile@@", ProjectileBeginPlay);
    RRBH_INSTALL(kOdin, "?NotifyProjectileDeflected@AOdinProjectile@@", ProjectileDeflected);
    RRBH_INSTALL(kOdin, "?NotifyBeginInteraction@UOdinGrabInteractionComponent@@", BeginInteraction);
    RRBH_INSTALL(kOdin, "?NotifyEndInteraction@UOdinGrabInteractionComponent@@", EndInteraction);
    RRBH_INSTALL(kOdin, "?CreateGoreStubComponent@UBrokenLimbControllerBase@@", LimbBroken);
    RRBH_INSTALL(kOdin, "?NotifyNearMiss@AOdinPlayerController@@", NearMiss);
    RRBH_INSTALL(kOdin, "?NotifyProjectileSlowdownPassby@AOdinPlayerController@@", SlowPassby);
    RRBH_INSTALL(kOdin, "?GiveMultiplierEnergy@AOdinPlayerState@@", GiveMultiplierEnergy);
    RRBH_INSTALL(kOdin, "?UpdateBuffCacheUpToLevel@AOdinPlayerState@@", PlayerLevel);
    RRBH_INSTALL(kOdin, "?GivePlayerPerformanceBonus@AOdinPlayerState@@", MissionEnd);

    // This one is the engine's, whose source we don't have: only hooked if it looks as expected
    ++all;
    std::string name;
    if (ue::find_export(kEngine, "?PlayHapticEffect@APlayerController@@", &name)) {
        g_hand_by_reference = name.find("TEnumAsByte") != std::string::npos;
        if (g_hand_by_reference || name.find("PEAVUHapticFeedbackEffect_Base@@W4EControllerHand@@M_N@Z") != std::string::npos)
            done += hook(kEngine, "?PlayHapticEffect@APlayerController@@", &PlayHapticEffect_hook, &PlayHapticEffect_original);
        else
            log::error("unexpected %s", name.c_str());
    }
    RRBH_INSTALL(kEngine, "?PlayCameraShake@APlayerCameraManager@@", CameraShake);
    RRBH_INSTALL(kCoreUObject, "?ProcessEvent@UObject@@", ProcessEvent);
    RRBH_INSTALL(kCoreUObject, "?CallFunction@UObject@@", CallFunction);
#undef RRBH_INSTALL
    log::info("%d of %d hooks installed", done, all);
    return true;
}

}  // namespace rrbh::effects
