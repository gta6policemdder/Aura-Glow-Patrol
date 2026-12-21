# Aura Glow Patrol Police Simulator for GTA 6

**Aura Glow Patrol creator and project lead** [@gta6policemdder](https://github.com/gta6policemdder)

An independent adaptation of [LPDFR](https://github.com/LPDFRMOD/LPDFR).

**Version 1.0.0** | Unofficial single-player mod | Source preview

Start a shift at a police station, request an incident from Patrol Desk, interview witnesses and review response times at the end of your shift.

## Controls

- On foot near a marked station, press **E** to start. **F4** also offers Quick duty here.
- Use **M** for the main police menu and Patrol Desk.
- Face a civilian and press **9** for a quick interview.
- Dispatch uses the handheld on foot and tries to tune the vehicle radio in a patrol car.

These are development profile bindings. Check your own controls if they differ.

## Building and testing

Target environment is Windows x64, VODKA 0.8.1 and game build 1.0.2.1. Install compatible ViceHook and VISE separately. Use Python 3 and Zig with zig on PATH, then run `python build.py`. The native plugin output is `source/build/LPDFR.asi`. Keep the plugin filename for compatibility. Use a clean build directory after header changes.

Back up your mods before testing. With the game closed, the native plugin belongs in mods. Scripts and callout definitions use the relative folders in this project. VISE world_nav is an external dependency. Game files, saves, local configuration, textures and voice and siren banks are excluded. Audio and glow features depend on separate assets. This source preview is not a complete installer. In-game testing is pending.

## Credits and licence

Aura Glow Patrol changes include the Patrol Desk workflow, RGB crest, compact officer HUD, station check-in, interview notes and vehicle radio switching.

Based on [LPDFR](https://github.com/LPDFRMOD/LPDFR). See [the upstream README](source/README.md) for the original project and contributors. Includes modified source. GPL-3.0-or-later applies to the LPDFR derivative. See [LICENSE](LICENSE), [radio engine licence](source/engine/LICENSE) and [ViceHook SDK licence](source/sdk/vicehook/LICENSE). VISE menu bridge adapted for patrol menus.
