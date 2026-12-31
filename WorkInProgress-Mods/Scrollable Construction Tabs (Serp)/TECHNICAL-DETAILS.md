# Technical details

How this mod was made, for modders and AI agents who want to understand it, rebuild it or change another part of the Anno 1800 interface the same way.

The mod consists of four interface files. It contains no XML ModOps, no Lua and no DLL. [source/build.py](source/build.py) creates them from the originals of the installed game, so every change can be read there.

State: version 1.1, tested in single player and briefly in multiplayer (see [Tested](#tested)). Made on 2026-12-30 and 2026-12-31 with the Ubisoft version of the game (data archives up to `data31.rda`) and anno-toolbox v0.7.0.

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
| Calculate with `TotalItemCount` | `0313f142...`, `171b525f...` |
| Remember a value of a list item when the mouse enters it | `c5978466...` |
| Set the size of a widget whose size is forced | `7bacadc0-fa64-44f5-9d28-93152c4a3d0a` |
| Scale a nested template in one direction | `318b9d42...`, `9c6721fd...` |
| Label that sets the width of its background | `22cdd397-9e0a-49ca-b080-82a4b076adf8`, a map button that shows its name |
| Background of a normal tooltip | `79be2802-8917-4c8c-96b2-ab475aa12ca4` |

## Changes

Four files. Only the construction menu replaces an original, the other three are new. The tab list `24b50131...` is also used by the console menu `cdc84a6c...`, so the mod copies it instead of replacing it.

| File | Copy of | Purpose |
| --- | --- | --- |
| `eff2372a-9b6d-44c8-8b18-fb143d7f338f` | replaces the original | construction menu: other list, arrows, tooltip |
| `16a4207d-67fe-577c-9f35-f19c8341ed54` | `24b50131...` | tab list: width of closed tabs, reports the hovered tab |
| `c956c944-2e41-595d-a8e0-63d5b001c424` | `b5724195...` | one tab with variable width |
| `e43adeb6-1ff5-5f83-8832-3ec135af72c3` | `867c89f9...` | arrow |

### Width of the tabs

The open tab keeps the original 128 units. In the list file:

    ClosedWidth = Floor(Clamp((905 - 128) / Max(TotalItemCount - 1, 1), 48, 128))

905 is the free width between the toggle buttons (913) minus 8, because the picture of the open tab is 136 wide. 48 is the 32 wide icon with a little space.

| Tabs | 1 to 7 | 8 | 10 | 12 | 14 | 17 | 18 and more |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Closed tab | 128 | 111 | 86 | 70 | 59 | 48 | 48, 16 tabs visible |

The list hands the width to every tab. The tab picks 128 or `ClosedWidth` by `IsSelected` and binds it to its own size:

    TabWidth           -> own Size.x
    128 / TabWidth     -> Scale.x of the icon and name

The size of the tab decides both its place in the list and its click area. Setting it squeezes everything inside the tab. That is right for background, highlight and mask, so they need no bindings. Only icon and name are stretched back. The original already hides the name on closed tabs.

`RepositionOnItemSizeChange` of the list is switched on, because the tabs now change their size.

### Scrolling

    Needed           = TotalItemCount > 17
    VisibleItemCount = 16 if Needed, otherwise 17
    Previous, Next   = FirstVisibleIndex - 1, FirstVisibleIndex + 1
    Last             = FirstVisibleIndex + VisibleItemCount

    left arrow released:   FirstVisibleIndex = Previous
    right arrow released:  FirstVisibleIndex = Next
    TotalItemCount changed: FirstVisibleIndex = 0

    left arrow visible  = FirstVisibleIndex > 0
    right arrow visible = TotalItemCount > Last

The game fills `TotalItemCount` itself, so the mod works with any number of tabs. The mouse wheel works without a binding of its own, the list handles it.

### Tooltip

One tooltip for the whole bar, not one per tab. Inside a tab it would count towards the tab's width. It uses the background of the normal tooltips (`d4bf17d8-550f-4763-ac71-835dbb61abc7`) and the text style and colour of their headings. It shows the name each tab already has, also for tabs of other mods.

The original already shows that name in a tooltip of its own, beside the mouse pointer and also for the open tab. Both at once overlap, so the copy of the tab drops the binding to its info tip component. The tooltip of this mod has a fixed place above the tab instead. If a mod assigns its own info tip to a category, that text is not shown either.

- When the mouse enters a tab, the list remembers its name, place and width. The tooltip is centred above that place. The open tab gets one too, as in the original.
- The next tab may report "enter" before the previous one reports "leave". Only the tab whose place is remembered may hide the tooltip.
- It is also hidden after a click, when another tab opens, when the bar scrolls and when the number of tabs changes.

### Arrow

A copy of the page button at half height. Its bindings to the data object of the building list are removed, because the tab list has no such object. The icon is moved to fit the lower height.

### Property ids used (hexadecimal)

| Id | Meaning |
| --- | --- |
| `344F4426`, `3E50D33B`, `374A4E11` | `FirstVisibleIndex`, `TotalItemCount`, `VisibleItemCount` of a list |
| `3100F6C3` | `RepositionOnItemSizeChange` of a list |
| `302142A6`, `37FBD979`, `3F62520F` | `OnRelease`, `OnMouseEnter`, `OnMouseLeave` of a button |
| `3D453EE4` / `2E7B2E06`, `28A70DA7` | data object of a tab / `IsSelected`, `Name` |
| `13910E9A`, `19E67819` | `TotalWidth`, `TotalHeight` of the tooltip background |
| `7D1C6CC6` | `Play` of a sound component |
| `80000001`, `80000002`, `80000004` | position, pivot, size of a widget |
| `80000007`, `80000008`, `80000035` | visibility, text, scale |
| `7ED3E940` | info tip component of a tab |

A bound size is the final size. The scale stored in the file does not multiply it again: `19841138...` binds a 16 wide image with scale 26.25 to a width of 420.

## Pitfalls

- **New identifiers for copies.** A copied file contains identifiers for the file and for its inner objects. All of them must be replaced, not just the file name. The game shares them between all files and waits forever during loading if two files carry the same one. The first version of this mod hung at startup for that reason. `build.py` checks this.
- **Reset the list.** `FirstVisibleIndex` keeps its value when the player opens another view. With fewer tabs there the bar stayed empty, hence the reset.
- **Use the layout of the file.** Object types exist in several layout versions. New objects should use the version the file already uses. For a type the file does not contain, `build.py` takes the version from an original file that does.
- **A list measures hidden parts too.** The tab file forces its size to 128 x 38 (`ForceReferenceSize`). Making only the pictures narrower left all tabs 128 apart. Switching the field off made the list measure the contents, including invisible ones such as the 136 wide picture of the open tab. Binding the size of the file itself while the field stays on works.
- **The game hides empty categories.** A tab only appears while at least one building of its category is unlocked. Buildings with `IgnoreUnlockStateForCategoryVisibility` do not count. A new game therefore shows fewer tabs than the assets list. Test tabs need a building that is never locked, such as a street.
- **Clean up copied widgets.** The page buttons carry a tutorial marker and an effect. Both were removed from the arrows.
- **Offline checks are not enough.** The checks of the toolbox pass for files that look wrong or hang the game. Test every change in the game.

## Rebuilding

You need Python 3.12 or newer, a clone of anno-toolbox and the installed game. The game files are only read.

    python -B source/build.py "<anno-toolbox folder>" "<Anno 1800 folder>" "<output mod folder>"

Without the last argument the script overwrites the four files of this mod. It does not touch `modinfo.json`, `changelog.txt` or the banner.

With the version named above the result is byte-identical to the files in this folder. The new identifiers are derived from fixed names, so they stay the same on every run.

After a game update, run it again: the replaced file is based on the original and would otherwise bring back the old state. If the update changed the menu, the script may stop with an error or need changes. Test the result in the game either way.

## Tested

Version 1.1 was tested in the game on 2026-12-31, single player, Ubisoft version, with a test mod that adds tabs:

- 2 and 7 tabs (original content), 8 in the New World, 9 in the Arctic, 13 and 16 in Enbesa, 20 and more in the Old World and Cape Trelawney.
- Both sort modes, by population tier and by building type, in a new and in a late game.
- Closed tabs stand edge to edge. Right beside a border, only the tab under the mouse is highlighted and named. Opening another tab moves the rest without a gap or an overlap.
- The tooltip appears centred above the tab and in front of the building icons. It disappears when leaving the tab, clicking, scrolling and opening the pause menu.
- With 20 tabs the arrows and the mouse wheel work, also when the open tab is scrolled out of view.
- The game log contained no interface errors.

Further tests of 1.1 on the same day:

- Window sizes 1024x768, 1280x720, 1366x768, 1680x1050, 1920x1080, 2560x1080, 2560x1440, 3440x1440 and 3840x2052 with more than 17 tabs: same layout everywhere, tooltip, click and arrows work. Menus with 4, 6, 8 and 13 tabs at three sizes each, from 1024x768 up to at least 3440x1440.
- Keyboard: the game has no shortcut for changing the tab. Closing and opening the menu with B, starting a road with S and cancelling it with Escape leave no stray tooltip.
- With UI Merge 0.2.1 and two other test mods that change the same file: all changes arrive in the merged file, and the reported conflict is won by the mod loaded last. A mod that moves only the tab list does not move the tooltip with it.
- Multiplayer, two computers with the same mods, separate teams, a new game of a few minutes: scrolling, both sort modes and building work on both, equal checksums at the start, no desync. The tooltip was checked on the host only.

Version 1.0 was tested in the game:

- Single player on Ubisoft with 4 to 13 tabs in the regions Old World, Cape Trelawney, New World, Arctic and Enbesa.
- Window sizes from 1280 x 720 to 3840 x 2100, including 16:10 and 21:9.
- Two short multiplayer games on two computers with identical mods. Scrolling worked on both, without a desync.

Not tested with any version: Steam, exclusive full screen, long multiplayer games, and other published mods that add tabs. The console interface uses another file (`cdc84a6c-eec4-4df7-a722-5f689be479e8`) and is not changed.

## Doing the same for another part of the interface

1. Find the scene and follow the template references to the widget you want to change.
2. Check what the widget can already do. Often a value is enough, as with `VisibleItemCount`.
3. Search the other original files for a similar binding and copy its pattern.
4. Write the change as a script that starts from the original file, not as a hand-edited binary. It stays readable and can be repeated after an update.
5. Reload the written file, save it again and compare the bytes. Compare the reference check with the one of the original.
6. Test in the game, with the original content and with more than the original offers.
