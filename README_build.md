# RoboRecall_bhaptics: building and development

## Workspace events

Create these in the bHaptics portal **in lowercase**. The code uses CamelCase and lowercases before calling the SDK. The
third parameter of `registryAndInit` is always an empty string. An event missing in the portal is simply not felt.

| Event | When | Notes |
|---|---|---|
| `heartbeat` | once, when connected to the bHaptics Player | |
| `recoil_l`, `recoil_r` | a weapon fires | shotgun 100 %, revolver 90 %, pistol 70 %, energy rifle 60 % |
| `gunempty_l`, `gunempty_r` | pulling the trigger of an empty gun | a small click |
| `unholster_hip_l/_r`, `unholster_shoulder_l/_r` | taking a gun out of that holster | left and right are the holster, not the hand |
| `equip_l`, `equip_r` | a gun from anywhere else comes into the hand | from the ground, a robot, out of the air |
| `throw_l`, `throw_r` | letting go of anything with a fast hand | 40 % at 1.3 m/s to 100 % at 5 m/s; slower is just dropping |
| `grab_l`, `grab_r` | the hand grabs a robot, a limb or an object | |
| `catch_l`, `catch_r` | the hand catches a bullet or rocket | |
| `deflect_l`, `deflect_r` | a bullet is deflected with what this hand holds | |
| `melee_l`, `melee_r` | hitting a robot | 70 % for touching it hard, 100 % when it does damage |
| `ripapart` | a robot loses a limb while both hands hold it | |
| `teleport` | | |
| `impact` | the player takes damage | design it for the **front**; rotated toward the source, intensity 60 to 100 % by damage |
| `nearmiss_l`, `nearmiss_r` | a bullet passes on that side, fast or in slow motion | a swoosh from front to back; not rotated |
| `bellyrumble` | an explosion, a big robot landing, a camera shake, a destroyed robot | full strength close by, fading with the distance; a destroyed robot at most 50 % |
| `death` | the player dies | |
| `bonus` | multiplier up (60 %), level up (100 %) | |
| `levelsuccess` | the end of a successful mission | |

AppId / ApiKey: `src/config.h`. `[bHaptics]` in the ini overrides them.

## Building

Visual Studio with the C++ workload, open `RoboRecall_bhaptics.sln`, build `Release|x64`. The post-build step writes
`bin\Release\RoboRecall_bhaptics.robo` and, if `RrGameDir` (in the `.vcxproj`) contains the game, installs the mod there.
Neither the Mod Kit nor an old Visual Studio is needed.

For a new version, change `src/version.h` and `VersionName` in `plugin/RoboRecall_bhaptics.uplugin`, and count up
`Version` there: the game's installer uses it to tell an update from a reinstallation.

## How it works

- `RoboRecallModInstaller.exe` unpacks a `.robo` (a zip) to `RoboRecall\Plugins\<name of the .uplugin>`. The engine
  loads the DLL listed in the `.uplugin` and the `.modules` file. Mods without content don't appear in the mod menu and
  leave story mode and leaderboards alone.
- `main.cpp` is the module: the engine calls `InitializeModule` and expects an `IModuleInterface`, a table of eight
  functions. The resource 191 in the `.rc` and `CompatibleChangelist` in the `.modules` file have to match the game's
  engine (3313651).
- The game is a modular build: `RoboRecall-Odin-Win64-Shipping.dll` exports its functions by name. `effects.cpp` hooks
  them with MinHook and decides what to play. Their parameters come from the game's source in the Mod Kit
  (`RoboRecall\Source\Odin`). That source is Epic's: don't copy it into this repository.
- The hand is known from what each hand holds (`UOdinGrabInteractionComponent`). Where that fails, the controller the game
  vibrates in the same moment decides (`PlayHapticEffect`).
- Holsters, explosions and landing robots only exist in Blueprint: `on_script` recognizes those events by name.
- An empty gun calls the same functions as a loaded one. A shot is recognized by its bullet or by the game's vibration
  `Pistol_Shoot`; the revolver shoots a moment after the trigger. The game uses the same vibration for a deadly punch.
- With `[General] DebugLog=1` the log also lists the Blueprint functions the game runs (`bp`): that is how to find events
  for new effects. Functions that run all the time are muted.

## Credits

- [RoboRevive](https://github.com/LibreVR/RoboRevive) and
  [3dRudder's mod](https://github.com/3DRudder/RoboRecallFreeLocomotion), which showed that code-only mods work.
- [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-clause).
