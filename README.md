<p align="center"><img src="icon.png" width="192" height="192" alt="fABs’ Punchy! Moves"></p>

# fABs’ Punchy! Moves

See your character run, jump, turn and land in third person. Use the shoulder camera to adjust your view or open the emote wheel to wave and dance. The preview includes the Fluid & Foolish 1.0.2 animation set adapted for Punchy! Moves 1.1+d.

**Newest preview** · [v0.2.0-beta.7](https://github.com/fABsonSwitch/fABsPunchyMoves/releases/tag/v0.2.0-beta.7) · [Windows client](https://github.com/fABsonSwitch/fABsPunchyMoves/releases/download/v0.2.0-beta.7/fABsPunchyMoves-0.2.0-beta.7-client.zip) · [SHA-256](https://github.com/fABsonSwitch/fABsPunchyMoves/releases/download/v0.2.0-beta.7/fABsPunchyMoves-0.2.0-beta.7-client.zip.sha256)

**Stable release** · None yet.

**New in beta 7** · When you equip a TaCZ gun, Moves leaves the third-person pose to TaCZ. Your character keeps both arms raised when firing. Switch to another item to resume normal animations. TaCZ is optional.

In a local test with Epic Fight 1.0.3 and TaCZ 1.2.0-beta.3, switching directly from a sword attack to a pistol could leave the supporting hand off the grip. Selecting an empty slot before the pistol restored the grip. The prone pose could also twist sideways. Both issues also occurred with Moves removed.

**New in beta 6** · When crawling on dry ground, your character adjusts each arm to keep the hand above the floor. This also helps keep ParCool’s Traceur’s Gloves visible under trapdoors. ParCool is optional.

Switching between two crossbows no longer tells the animation controller to play a shot when you put away a loaded one. Switching bows, spears or tridents also clears the previous slot’s draw time. In local play with Punchy! v0.2.0-beta.6, the loaded arrow and rocket stayed in their own hotbar slots. Switching to an empty crossbow lowered it. Switching back let us fire the arrow at a target.

## Install the preview

Use the **Windows x64 client** with **Minecraft Bedrock 1.26.60.5** and **LeviLamina 26.60.14**. Moves runs on its own. ModMenuBE is optional.

1. Close Minecraft. Download the `fABsPunchyMoves-…-client.zip` asset from [Releases](https://github.com/fABsonSwitch/fABsPunchyMoves/releases).
2. Extract the ZIP into your instance’s `mods/` directory. Check that `mods/fABsPunchyMoves/fABsPunchyMoves.dll` sits beside `manifest.json`. Keep `config/animations.bundle` in that mod folder.
3. Enter a world and try **Home** for the shoulder camera or **U** for an emote. The bundled animations need no Java files or world pack activation.

Before a manual update, back up `config/moves.json`, replace the mod folder and restore that settings file. The launcher preserves `moves.json`. Both update methods can replace `animations.bundle`, so keep a separate copy of any custom bundle.

Further multiplayer testing required.

## Controls

| Key | Action |
| --- | --- |
| Home | Toggle the shoulder camera |
| Insert | Edit the camera and preview changes |
| Top-row 0 | Toggle free camera |
| U | Open the emote wheel |
| F5 | Return control to the normal perspective switch |
| F8 | Open ModMenuBE, if installed |

On first use, a seven-step guide opens after two seconds of uninterrupted play outside combat. Use the arrow keys, click the progress bar or choose Skip guide. To open it again, press Insert and choose Replay tutorial in Camera. Shortcuts opens the Moves settings in ModMenuBE when available.

The wheel offers Hello, Hello Both Arms, Static and Shuuba Dance. Choose a tile with the arrow keys and press **Enter** or **Space** to play it. **Esc** cancels. Direct emote shortcuts start unbound. ModMenuBE lets you assign them and change the other Moves shortcuts. Settings stay in `config/moves.json` inside the mod folder.

On upgrade, Moves replaces M with Home and L with Insert so maps and Lamium can keep their shortcuts. Other bindings and camera adjustments stay saved.

## Playing with other mods

[Punchy!](https://github.com/fABsonSwitch/fABsPunchy) adds first-person hands separately. Moves leaves combat animation to Epic Fight. With **Epic Fight 1.0.2**, Moves can animate the body in build mode, but yields the camera to Epic Fight even outside combat. **Epic Fight 1.0.3** supports camera handoff in build mode. See [compatibility and testing](GAPS.md) for details.

## Credits

Punchy! Moves 1.1+d © 2026 Punchy Guys Studios. The default animation set is Fluid & Foolish 1.0.2. Both original works are used with permission and remain all rights reserved.

## Changing the animation pack

This optional step needs the source tools and permission to convert the input pack. Back up `config/animations.bundle` with Minecraft closed. To use a different Moves pack, convert its ZIP with `tools/moves_import.py` and the matching Java JAR. Copy the resulting `animations.bundle` into `mods/fABsPunchyMoves/config/` and restart Minecraft. Restore the backup to switch back. Keep a separate copy of custom bundles before updating the mod.

```powershell
python -B tools/moves_import.py MyPack.zip punchy-moves-1.1d-fabric-26.4.jar --output build/local/animations.bundle
```

For a pack that changes only a few animations, start with a complete base ZIP and add `--overlay MyOverrides.zip`. Repeat the option in increasing priority order. The last ZIP supplying a file wins at that path. Files in `assets/punchy_moves/animations/` and `assets/punchy_moves/compat/` are read in name order. If two files define the same clip, the later filename wins. Use a compatible version 2 rules file and the [supported bones and curves](SCHEMA.md). The converter reads data only. A pack that needs additional code or a different skeleton may require a custom adapter.

## Building locally

Use Xmake, Visual Studio with the C++ and Clang tools, and Python 3.11 or newer. The importer reads the supplied data locally. Only use files you have permission to use and distribute.

```powershell
xmake f -p windows -a x64 -m release --target_type=client
xmake
python -B tools/moves_import.py Fluid-Foolish-1.0.2.zip punchy-moves-1.1d-fabric-26.4.jar --output build/local/animations.bundle
python -B tools/package.py --bundle build/local/animations.bundle
```

The [bundle format](SCHEMA.md) documents the exported channels. Third-party packs and generated bundles are excluded from this repository.

For [offline tests](tests/README.md), use `tools/check.py`. To check a complete client ZIP with the default bundle, run `python -B tools/check_install.py <version> --archive <zip> --previous <previous-zip>`. Omit `--previous` for a simulated older installation.
