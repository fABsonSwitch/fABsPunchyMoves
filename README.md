<p align="center"><img src="icon.png" width="192" height="192" alt="fABs’ Punchy! Moves"></p>

# fABs’ Punchy! Moves

Third-person player animations, emotes and a shoulder camera for Minecraft Bedrock on Windows. The client reads a local animation bundle built from Punchy! Moves 1.1d and Fluid & Foolish 1.0.2.

## Controls

| Key | Action |
| --- | --- |
| Home | Toggle the shoulder camera |
| Insert | Edit the camera and preview changes |
| 0 | Toggle free camera |
| U | Open the emote wheel |
| F5 | Return control to the normal perspective switch |
| F8 | Open ModMenuBE, if installed |

On first use, a seven-step guide opens after two seconds of uninterrupted play outside combat. Use the arrow keys, click the progress bar or choose Skip guide. To open it again, press Insert and choose Replay tutorial in Camera. Shortcuts opens the Moves settings in ModMenuBE when available.

The wheel offers Hello, Hello Both Arms, Static and Shuuba Dance. Direct emote shortcuts start unbound. ModMenuBE lets you assign them and change the other Moves shortcuts. Settings stay in `config/moves.json` inside the mod folder.

On upgrade, Moves replaces M with Home and L with Insert so maps and Lamium can keep their shortcuts. Other bindings and camera adjustments stay saved.

## Installation

Development builds target LeviLamina 26.60.14 for the Windows client. Put the entire `fABsPunchyMoves` folder in the instance’s `mods` directory. Keep the DLL, manifest and `config/animations.bundle` together. Back up existing settings when replacing the folder.

Punchy! handles first-person hands separately. With Epic Fight installed, use a build that exposes the current combat mode. Moves leaves combat animation to Epic Fight. See [compatibility and testing](GAPS.md) for outstanding checks.

## Changing the animation pack

The installed default is Fluid & Foolish. Back up `config/animations.bundle` with Minecraft closed. To use a different Moves pack, convert its ZIP with `tools/moves_import.py` and the matching Java JAR. Copy the resulting `animations.bundle` into `mods/fABsPunchyMoves/config/` and restart Minecraft. Restore the backup to switch back. Keep a separate copy of custom bundles before updating the mod.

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
