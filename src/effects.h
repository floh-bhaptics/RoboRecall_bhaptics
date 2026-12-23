#pragma once
// Which game event plays which bHaptics event.
namespace rrbh::effects {

// Hooks the game's functions. A function that isn't found only costs its own effect. False if the game's code (Odin)
// isn't loaded yet: call it again later.
bool install();

}  // namespace rrbh::effects
