# Technical details

How this mod was made, for modders and AI agents who want to understand it, rebuild it or change another part of the Anno 1800 interface the same way.

The mod consists of two interface files. It contains no XML ModOps, no Lua and no DLL. [source/build.py](source/build.py) creates both files from the originals of the installed game, so every change can be read there.

State: version 1.0, made on 2026-12-30 with the Ubisoft version of the game (data archives up to `data31.rda`) and anno-toolbox v0.7.0.

## Background

- The interface of Anno 1800 is stored as binary "Phoenix" files in `data/ui/studio/generated` inside the RDA archives. Most of them are named after a GUID and have no extension.
- They are not XML, so ModOps cannot patch them. The mod loader can only replace a whole file or add a new one, using the same path inside the mod folder.
- If several mods replace the same file, only the last loaded one counts. [UI Merge (Serp)](<../UI Merge (Serp)>) is an experiment that combines such files.
- The same file can exist in several archives. The one in the `data<number>.rda` with the highest number is current.

## Tools

[anno-toolbox](https://github.com/SunnyM00n/anno-toolbox) did the groundwork. Without it the file format would have had to be decoded first. These parts were used:

| Part | Purpose |
| --- | --- |
| `formats/rda.py` | reads files from the game archives |
| [`docs/formats/phoenix-scene-format.md`](https://github.com/SunnyM00n/anno-toolbox/blob/v0.7.0/docs/formats/phoenix-scene-format.md) | describes the format, bindings and known property ids. Written mainly for Anno 117 |
| [`docs/formats/phoenix-schema-1800.json`](https://github.com/SunnyM00n/anno-toolbox/blob/v0.7.0/docs/formats/phoenix-schema-1800.json) | types and fields of Anno 1800. Do not use `phoenix-schema.json`, that is Anno 117 |
| `formats/phoenixread.py`, `phoenixwrite.py` | file to object tree and back |
| `formats/phoenixedit.py`, `phoenixfields.py` | find, copy and insert objects, change values |
| `uiengine/bindings.py` | reads and adds bindings |
| `uiengine/innerrefs.py` | finds broken references inside a file |

The toolbox does not tell you which file or value to change. That came from reading the original files and from tests in the game.

## Terms

- **Widget instance:** an element placed in a file, with name, position, scale and values. Its template is another Phoenix file.
- **Property:** a value of a widget or file, addressed by a number. Examples: `FirstVisibleIndex` of a list, or an event such as `OnRelease` of a button.
- **Binding:** connects source properties with target properties. A converter in between adds, compares or assigns. This is the logic of the interface.

## Finding the right place

1. Start at the scene of the construction menu and follow the template references:

       constructionbarscene
         98f0dfeb-9ba9-49c4-94b5-ea8c597f6203   ConstrBarWrapper
           eff2372a-9b6d-44c8-8b18-fb143d7f338f ConstructionBarWidget, the menu itself
             ConstrBarTabList                   the list of tabs

   One tab comes from the item template `24b50131-7f58-4bab-8570-8483fb76b8da`, which uses `b5724195-eee1-4e6d-9cc1-6e28b5799f72` (128 x 38 units).
2. `ConstrBarTabList` is a horizontal list that already supports scrolling. Its `VisibleItemCount` is 100, so the original never needs it.
3. The bar is 970 units wide. The original shows at most 7 tabs: 7 x 128 = 896. That makes 7 a natural limit.
4. Look for original files that already do something similar and copy their pattern:

| Needed | Original file used as pattern |
| --- | --- |
| Set `FirstVisibleIndex` through a binding | `dacb5c28-d224-460c-a2a2-73e10eddb518` |
| Compare such numbers with `Greater` | `e71088d6-4c0f-4b83-a7b8-57c2b1f1bab9` |
| React to a changed value | `04d87e31-5c27-4e09-9e02-5cfd61c80d3e` |
| Arrow button | `867c89f9-79d5-4175-993c-0842408ab613`, the page button of the building list |

## Changes

### Construction menu, `eff2372a...` (replaces the original)

- `VisibleItemCount` of `ConstrBarTabList`: 100 to 7.
- Horizontal scale of the list: multiplied by 0.93. Only 913 units are free between the toggle buttons at the edges, and the arrows need room too.
- Two new widgets, `ConstrTabScrollLeft` and `ConstrTabScrollRight`, copied from the page buttons in the same file.
- Six helper values, one event and 11 bindings.

The 130 original bindings stay unchanged. The new ones do this, with the helper names from the script (`TabScroll_` omitted):

    Previous = FirstVisibleIndex - 1
    Next     = FirstVisibleIndex + 1
    Last     = FirstVisibleIndex + 7

    left arrow released:   FirstVisibleIndex = Previous
    right arrow released:  FirstVisibleIndex = Next

    TotalItemCount changed: raise event Reset
    Reset:                  FirstVisibleIndex = 0

    left arrow visible  = FirstVisibleIndex > 0
    right arrow visible = TotalItemCount > Last

    each arrow released: play its click sound (2 bindings)

The game fills `TotalItemCount` itself, so the mod works with any number of tabs. The mouse wheel works without a binding of its own, the list handles it.

Property ids used (hexadecimal):

| Id | Meaning |
| --- | --- |
| `344F4426` | `FirstVisibleIndex` of a list |
| `3E50D33B` | `TotalItemCount` of a list |
| `374A4E11` | `VisibleItemCount` of a list |
| `302142A6` | `OnRelease` of a button |
| `7D1C6CC6` | `Play` of a sound component |
| `80000007` | visibility of a widget |

### Arrow, `e43adeb6-1ff5-5f83-8832-3ec135af72c3` (new file)

A copy of the page button `867c89f9...` at half height. Its bindings to the data object of the building list are removed, because the tab list has no such object. The icon is moved to fit the lower height.

## Pitfalls

- **New identifiers for copies.** A copied file contains identifiers for the file and for its inner objects. All of them must be replaced, not just the file name. The game shares them between all files and waits forever during loading if two files carry the same one. The first version of this mod hung at startup for that reason. `build.py` checks this.
- **Reset the list.** `FirstVisibleIndex` keeps its value when the player opens another view. With fewer tabs there the bar stayed empty, hence the reset.
- **Use the layout of the file.** Object types exist in several layout versions. New objects should use the version the file already uses. For a type the file does not contain, `build.py` takes the version from an original file that does.
- **Clean up copied widgets.** The page buttons carry a tutorial marker and an effect. Both were removed from the arrows.
- **Offline checks are not enough.** The checks of the toolbox pass for files that look wrong or hang the game. Test every change in the game.

## Rebuilding

You need Python 3.12 or newer, a clone of anno-toolbox and the installed game. The game files are only read.

    python -B source/build.py "<anno-toolbox folder>" "<Anno 1800 folder>" "<output mod folder>"

Without the last argument the script overwrites the two files of this mod. It does not touch `modinfo.json`, `changelog.txt` or the banner.

With the version named above the result is byte-identical to the files in this folder. The new identifiers are derived from fixed names, so they stay the same on every run.

After a game update, run it again: the replaced file is based on the original and would otherwise bring back the old state. If the update changed the menu, the script may stop with an error or need changes. Test the result in the game either way.

## Tested

- Single player on Ubisoft with 4 to 13 tabs in the regions Old World, Cape Trelawney, New World, Arctic and Enbesa.
- Window sizes from 1280 x 720 to 3840 x 2100, including 16:10 and 21:9.
- Two short multiplayer games on two computers with identical mods. Scrolling worked on both, without a desync.

Not tested: Steam, exclusive full screen, long multiplayer games, and other published mods that add tabs. The console interface uses another file (`cdc84a6c-eec4-4df7-a722-5f689be479e8`) and is not changed.

## Doing the same for another part of the interface

1. Find the scene and follow the template references to the widget you want to change.
2. Check what the widget can already do. Often a value is enough, as with `VisibleItemCount`.
3. Search the other original files for a similar binding and copy its pattern.
4. Write the change as a script that starts from the original file, not as a hand-edited binary. It stays readable and can be repeated after an update.
5. Reload the written file, save it again and compare the bytes. Compare the reference check with the one of the original.
6. Test in the game, with the original content and with more than the original offers.
