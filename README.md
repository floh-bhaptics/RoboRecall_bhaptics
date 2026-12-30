# RoboRecall_bhaptics

bHaptics support for **Robo Recall** (PC VR, Oculus store version).

## Installation

1. Download the latest release: [RoboRecall_bhaptics.robo](https://github.com/floh-bhaptics/RoboRecall_bhaptics/releases/latest/download/RoboRecall_bhaptics.robo)
2. Double-click the file. The game's own mod installer opens; click *Yes*.
   If Windows doesn't know the file type, drag it onto `RoboRecallModInstaller.exe` in the game folder
   `epic-games-odin\RoboRecall\Binaries\Win64`.
3. Start the bHaptics Player, then the game. One heartbeat tells you that the mod is connected.

**Attention**: The game will often load new levels on the wrong floor height. This has nothing to do with the mod, it's just a really old game. Just reset your play space area (for example, on Quest, long-press the "Meta" button on the right controller) and you will be fine.

**The game crashes on a newer Intel CPU (10th generation or later)?** That is a [known bug](https://www.intel.com/content/www/us/en/developer/articles/troubleshooting/openssl-sha-crash-bug-requires-application-update.html) in many older Unreal games, also without the mod. To fix it, open the Command Prompt as administrator, run this line and restart your PC:

```
setx /M OPENSSL_ia32cap ":~0x20000000"
```

## Settings

`epic-games-odin\RoboRecall\Plugins\RoboRecall_bhaptics\Binaries\Win64\RoboRecall_bhaptics.ini` lets you change the
strength of each group of effects. If something doesn't work, `RoboRecall_bhaptics.log` in the same folder shows what
happened. Installing a new version replaces the settings.

## Uninstall

Delete the folder `epic-games-odin\RoboRecall\Plugins\RoboRecall_bhaptics`.

## Effects

Recoil, empty gun, drawing guns from the hip and shoulder holsters, grabbing and throwing things, ripping robots apart,
hitting them, catching and deflecting bullets, teleport, getting hit (with direction), near misses, explosions, landing
big robots, death, multiplier and level up, mission success.