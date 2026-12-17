# Titanfall 2 VR — Seated

**Play the whole Titanfall 2 campaign in VR from your chair, with mouse and keyboard.**

A fighter pilot doesn't climb into the cockpit and start waving their arms around. They sit down, strap in and fly with precise controls while looking around freely. That's how a pilot should play Titanfall 2 in VR too.

VR has been sold on standing up and flailing motion controllers around. For a lot of us that is the worst part: it's tiring, it's imprecise, and it's no way to play a fast shooter. This mod keeps the good parts of VR (a real 3D world around you, true scale, turning your head to look around a corner or up at a Titan) and puts the controls back in your hands:

- **The mouse aims**, with the precision you're used to. You can look around freely with your head while the gun stays on target.
- **WASD moves**, Space jumps, Shift sprints, Ctrl crouches. Wall-running works like it always has.
- **Real VR sights.** The gun comes up to your eye when you hold the right mouse button. Every gun and optic in the campaign comes already lined up so the shots go where the sight is.
- **An in-game menu to fit every gun to you (F6).** Bring any gun to your eye and move it closer, higher, lower or to the side while you watch through the sight, until the sight picture is exactly how you like it. It's saved straight away for that gun and optic. The same menu switches aim and crouch between hold and toggle.
- **Endless ammo at the press of a key (F5).** It's on by default so you can just enjoy the story. Switch it off whenever you want to manage your ammo again.
- **No motion controllers needed.** Leave them on the desk. Pickups, reloads, grenades, punches and Titan abilities are all on keys.

It's built on top of [CircuitLord's Titanfall 2 VR mod](https://github.com/CircuitLord/CircuitLordVRModInstaller), which does the hard work of putting the game into VR. That mod is built around motion controls. This one stands in for the controllers, so the game "sees" a pair of perfectly steady virtual hands driven by your mouse and keyboard.

The whole campaign has been played through with it, from the first level to the end credits.

## What you need

- **Titanfall 2** on PC (Steam or EA app).
- **CircuitLord's Titanfall 2 VR mod**, installed with its [VR Mod Installer](https://github.com/CircuitLord/CircuitLordVRModInstaller). Make sure "Launch in VR" works first.
- A PC VR headset that runs **OpenXR**. Tested with a **Meta Quest 3 over Link** on Windows 11. Other OpenXR headsets should work, but haven't been tried.
- A mouse and keyboard, and a chair.

Tested with VR mod **1.0.33** (Northstar 1.31.13). A newer version of the VR mod may need an update here. See [If something breaks](#if-something-breaks).

## Install

1. Download this repository (green **Code** button → **Download ZIP**) and unzip it anywhere, for example `C:\Games\titanfall2-vr-seated`.
2. Right-click the folder's `play.ps1` → **Properties** → tick **Unblock** if it's there → **OK**. Do the same for `bin\kbm-vr-layer.dll`.
3. Open PowerShell in that folder and run this once. It puts a **Titanfall 2 VR - Seated** shortcut on your desktop:

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File .\play.ps1 -Shortcut
   ```

4. Connect your headset (start Link / Air Link), then double-click the shortcut.

The game is found by itself through Steam, the EA app or Origin. If it isn't, create a file called `game-path.txt` next to `play.ps1` that contains your Titanfall 2 folder (the one with `Titanfall2VRLauncher.exe` in it).

Your normal **Titanfall 2 VR** shortcut still starts the game with motion controls, and starting Titanfall 2 from Steam stays completely unmodded. This mod is only active when you use the Seated shortcut.

## Controls

| Key | On foot | In a Titan |
|---|---|---|
| Mouse | turn and aim; your head looks around freely | turn and aim |
| Left mouse | fire | fire |
| Right mouse | bring the gun up to your eye (hold, or toggle in F6) | – |
| W A S D | move | move |
| Shift / Ctrl / Space | sprint / crouch (hold, or toggle in F6) / jump | run / – / dash |
| E | use, pick up the gun you look at, embark (hold) | hold to get out |
| R | reload | reload |
| 1 / 2 / mouse wheel | primary / secondary gun | – |
| 3 | Arc Tool | – |
| Q or G | grenade | Q: ability swipe up |
| Middle mouse | cloak / time shift | vortex shield / ability |
| V | – | core ability (G: down) |
| F | punch | – |
| X | swap for the gun you're aiming at | – |
| Tab (hold) | objectives | |
| Up / Down arrows | pick the top / bottom dialogue answer | same |

In menus the mouse moves the pointer and left click selects.

| Key | What it does |
|---|---|
| **Z** | Recenter. Look straight ahead and press it after shifting in your chair, or if a hand acts oddly. |
| **F5** | Endless ammo on/off. |
| **F6** | Gun tuning menu. The gun comes to your eye, Up/Down picks Distance, Height or Side, Left/Right changes it. Saved straight away for that gun and optic. It also has switches for hold/toggle aim, hold/toggle crouch and endless ammo. |
| **F7** | If the mouse is doing the wrong thing (spinning your view in a menu, or moving a pointer when you want to aim), press F7 to flip it. Press again to flip back. You'll rarely need it. |
| **F8** | Hand control to your real motion controllers and back, for the rare moment that really needs hands. |
| **Page Up/Down, Home/End** | Nudge where the shots go against the mouse. While holding the right mouse button they move the gun instead. |

When the game starts, the VR mod measures your arm span. The virtual hands do it for you: just sit up straight and look ahead.

## Settings

`bin\kbm-vr.ini` holds mouse sensitivity, invert Y, hand positions, how close the sights come to your eye, recoil on/off and more. Every line has a comment. Changes apply as soon as you save, even while playing.

`bin\kbm-vr-guns.ini` is written by the F6 menu with your own gun tuning. Delete it to go back to the built-in tuning.

## How it works

- **`bin\kbm-vr-layer.dll`** is an [OpenXR API layer](https://registry.khronos.org/OpenXR/specs/1.0/html/xrspec.html#api-layers). It sits between the VR mod and your headset's runtime and reports two virtual Touch controllers driven by the mouse and keyboard. Turning with the mouse rotates your whole play space, as if you turned your chair. Your headset keeps tracking your head normally. The layer is only switched on for the one launch by `play.ps1` (through environment variables). Nothing is installed system-wide and nothing in Windows' registry is changed.
- **`companion\KBM.VR`** is a small [Northstar](https://northstar.tf) script mod. It tells the layer which gun you're holding, whether you're in a menu or a Titan, and handles things like gun pickups, endless ammo and the one scene near the end that needs hands. `play.ps1` copies it into the VR mod's `mods` folder when you start and removes it when the game closes.
- **`play.ps1`** also changes the VR mod's on-screen prompts to name keys instead of controller buttons, and makes a copy of the Archer's model with its sight screen already flipped open. Both are made at start-up from the VR mod's own files on your PC. None of the VR mod's or the game's files are changed or redistributed. If your VR mod's grip setting is "Toggle", it is set to "Hold" while you play and put back when the game closes.

To build the DLL yourself, run `build.bat` (needs the Visual Studio C++ build tools). It builds and runs a test program that checks the layer against a fake headset.

## If something breaks

- **The prompts show controller buttons again, or the Archer's screen stays closed:** the VR mod was probably updated. The game still works; those two extras just switch themselves off. Please open an issue with your VR mod version.
- **A hand acts strangely:** press **Z**.
- **The game crashed and next time things behave oddly:** delete the folder `TF2VR\mods\KBM.VR` inside your Titanfall 2 folder. It's normally removed when the game closes.
- **Your antivirus asks about `kbm-vr-layer.dll`:** it isn't signed. The source is in `src\layer.cpp` if you want to check it or build it yourself.
- Log file: `bin\kbm-vr.log`.

## Uninstall

Delete the desktop shortcut and this folder. Nothing else is left behind.

## Credits

- **CircuitLord** for the Titanfall 2 VR mod, which this depends on entirely. Please support their work.
- The **Northstar** team for the mod loader.
- **Respawn Entertainment** for Titanfall 2.

This is a fan project for the single-player campaign. It is not affiliated with or endorsed by CircuitLord, Northstar, Respawn or EA. Don't use it in multiplayer.

Licensed under the [MIT License](LICENSE). It covers this repository's own code only.
