#pragma once
// With [General] DebugLog=1: logs the Blueprint functions the game runs. Much of Robo Recall is Blueprint, and this is
// how to find the events for new effects.
namespace rrbh::script_log {

void on_call(const void* object, const void* function, const void* params);  // from ProcessEvent and CallFunction

}  // namespace rrbh::script_log
