# Tutorial: the Performance Debug menu

The Performance Debug menu is a scrollable settings list drawn by an SWF made with HtmlToSwf and driven by a C++ plugin. It changes real engine settings while the game runs: resolution scale, anti-aliasing, global illumination, ambient occlusion and more. This tutorial explains how it is built, so you can build menus the same way.

Files (paths relative to the repository root):

| File | Role |
|---|---|
| `Examples/PerformanceDebug/UI/PerformanceDebug.html` | The page converted to `PerformanceDebug.swf`: fixed slots plus one exported function, `SetPanel` (~line 90) |
| `Examples/PerformanceDebug/PerformanceDebug.cpp` | The plugin: rows, input, hit testing, CVars, animation, and the state string sent to `SetPanel` |
| `Examples/Menu*.html` | Small standalone versions of the same techniques, each with its own script |

Line numbers below are approximate: search for the function name.

## 1. The split: the SWF draws, the C++ decides

In this menu the SWF **has no logic and reports nothing**. It has no widgets and raises no events. It only places and colours clips when `SetPanel` is called. The plugin owns everything else:

- **Input:** keyboard, mouse buttons, the wheel and the pointer position (`OnInputEvent` ~1174, `Navigate` ~1205, `HandleMouse` ~2564).
- **Hit testing:** the plugin knows where every slot was drawn, because it chose the positions (`m_slots`).
- **State:** which rows exist, their values (read from CVars), focus, scroll, animation.
- **Engine changes:** writing CVars and level lighting (`Adjust` ~2040, `SetVariable` ~1909).

Why this split: the menu needs exact engine state, such as a CVar that another system changed, a renderer that rejected a value, or a level that was unloaded. Keeping the truth in C++ means the SWF can never show a value the engine does not have. The other approach, where widgets raise events (`data-widget`, `OnWidget`), is fine for menus whose values live in the UI. The examples in `Examples/` use that approach.

## 2. Element structure: fixed slots

The HTML declares a fixed number of reusable slots, not one element per setting:

- **Header:** the title, frame time and resolution texts, the note, a counter and the scroll bar thumb.
- **Section slots `S0`..`S13`:** a grey band with a bar on the left and a bound text `S0T`.
- **Row slots `R0`..`R21`**, each with fixed parts:
  - `R0H` highlight; `R0G` and `R0J` guide lines;
  - `R0L` label and `R0Q` bold label; `R0V` muted value and `R0W` bright value;
  - `R0T` slider track, `R0B` slider fill, `R0K` slider thumb; `R0M` and `R0P` arrows.

All slots start off-screen (`top: 1100px` and below). `SetPanel` moves the ones in use into place and hides the rest. Because the number of slots is fixed, the SWF stays small (about 50 KB) whatever the number of settings. 22 rows cover the visible list, plus partial rows during a scroll.

Every slot and part that the script moves has `transform-origin: 0 0` (line 7). Without it, the clip origin would be its centre, and setting `_x` or `_xscale` would offset it by half its size.

## 3. The state protocol: one string, sent only when it changes

`UpdatePanel` (~2803) builds one text string. It has one line per element, with tab-separated fields:

| Line | Fields |
|---|---|
| `H` | performance text, resolution text, note, counter, thumb top, thumb height, panel scale, panel alpha (0..100), panel x offset |
| `S` | title, top y, alpha |
| `R` | top y, label, value, focused (0/1), slider fraction (-1 = no slider), arrows (0/1), indent level, parent/bold (0/1), alpha |

When the string differs from the last one sent (`m_panelData`), the plugin calls it once (~2910):

`m_panel->CallFunction("SetPanel", args)` with the string as the only argument.

In the SWF, `SetPanel` splits the string into lines and fields, then places each slot (`PlaceClip` ~80). For example, a row line sets the label text, shows `R#Q` instead of `R#L` when the row is a parent, positions the slider fill and thumb from the fraction, and sets the highlight. Unused slots get `_visible = false`.

Why one string: a call into Scaleform has a fixed cost, and a menu with 30 rows would need hundreds of calls per frame if each field were a call. A single string sent only on change costs nothing while the menu is idle.

## 4. Making the SWF actually control CRYENGINE

This is the whole chain for one click, using real rows from the plugin. **The code is only referenced here, not copied: the plugin itself is the tested example.**

1. **The row is declared** in `BuildRows` (~1284) with the `add` helper (~1291): section, label, CVar, minimum, maximum, step, and the value names. Real rows:
   - **On/Off row:** `add("Display", "VSync", "r_VSync", 0, 1, 1, toggle)` (~1299).
   - **Choice row:** `add(upscaling, "Anti-aliasing", "r_AntialiasingMode", 0, 4, 1, aa)` (~1359). The names come from a list.
   - **Slider row:** the RTAO "Far radius (m)" row writes `r_RTAO_FarRadius` from 0 to 250 in steps of 1 (search for "Far radius").
   - **Resolution row:** "Internal scale" uses `Action::Scale` (~1358) instead of a single CVar, because it writes two of them.
2. **A row exists only when it can work.** Rows are built only if their CVar exists and can be changed (`Editable` ~591): a CVar missing from this renderer, or locked, produces no row at all. Child rows are added only while their parent is on. For example, the RTAO settings appear only while ray traced AO is on. **Hidden, not greyed:** a greyed row that does nothing invites clicks.
3. **Input reaches the plugin, not the SWF.** `HandleMouse` turns the pointer into stage coordinates (the stage is 1920x1080, fitted to the screen, times the panel scale), finds the slot under it (`m_slots`), then decides:
   - **Header click:** scroll that category to the top.
   - **Arrow click:** `Adjust(row, -1 or +1)`.
   - **Slider press and drag:** set the value from the x position.
   - **Scroll bar drag:** scroll the list.

   The keyboard (`Navigate`) moves the focus, and Left and Right call `Adjust`.
4. **`Adjust` writes the engine state:**
   - **Variable rows** (~2353): the next value is `clamp(value + direction * step, low, high)`. The arrows **stop at the ends** and never wrap. The value is written only if it changes, through `SetVariable`.
   - **`SetVariable`** (~1909) first remembers the original value (`CaptureVariable`, used by Restore), then sets the CVar as an int or a float, depending on its type.
   - **Resolution** (~2272): the scale moves in steps of 5 % between 50 % and 100 %, or between 20 % and the largest size the renderer supports when the extended range exists. `ApplyScale` (~1962) then writes `r_CustomResWidth` and `r_CustomResHeight` from the current window size (0 means native).
5. **The value shown is read back from the engine.** `Value(row)` (~1709) reads the CVar again every time the string is built. It never reuses the number the plugin tried to write. If the engine clamps or refuses a value, the menu shows what the engine really has.
6. **The string changes, so `SetPanel` is called,** and the SWF redraws that row.

**Preset detection.** "Overall graphics quality" shows Low, Medium, High or Very High only when every CVar of that preset holds the preset's value (`MatchedPreset` ~759). If anything was changed by hand, it shows the nearest state instead of claiming a preset that is not applied.

**Restore** (~2451). Every first write saves the original value. "Restore settings changed by this menu" writes all saved values back: the level lighting, the voxel GI settings, the CVars and the graphics groups. It then rebuilds the rows. The new rows (AO children, normal map detail) are part of the same capture, so they come back too.

### Debugging checklist

| Symptom | Check |
|---|---|
| The CVar changed but the menu did not | Is `Value()` reading the right CVar for that row? Is the string actually different? (`SetPanel` runs only on change.) Did the SWF get the new version (`deploy`, then reload the level or restart)? |
| The menu changed but the CVar did not | Is the CVar `Editable` (does it exist, is it not cheat-protected or read-only)? Does `Adjust` reach `SetVariable` for that action? Did the value hit the clamp (`low`/`high`), or a renderer limit that reverts it? |
| A click does nothing | Is the click inside the right slot (the arrow buttons span x 357 to 403 on every row, split at 380)? Is the menu scale (`pd_ui_scale`) part of the hit math? |
| A row is missing | Is its CVar missing in this renderer (DX11 vs DX12), or is its parent off? |
| `SetPanel` is never called | Is the UIElement loaded (the XML `<function>` list includes `SetPanel`)? With `gfx_uiaction_log 1` the log shows every `Function invoked: SetPanel`. |

### Logging and test hooks

- **`pd_menu status`:** prints every row with its value to the log.
- **`pd_menu motion`:** prints the scroll and fade state, the category positions and the indent level of each row.
- **`pd_menu focus "Internal scale"`:** focuses a row by name.
- **`pd_menu mouse x y down`:** replaces the real pointer for automated tests. Use `@Label` to aim at a row, and `#Section_name` for a category.
- **`gfx_uiaction_log 1`** and **`sys_flash_log_options 1`:** log the Scaleform side (calls, loads, errors).

## 5. Interaction techniques used by the menu

### Focus highlight

The focused row gets its `H` clip (a grey box) and a brighter value text (`W` instead of `V`). The highlight is a box, not an outline, so there are no focus rings around clicked rows.

### Indentation levels (one palette, thin guides)

Each `R` line carries a level (0, 1 or 2) and a parent flag. In `SetPanel`:

- each level moves the label 22 px right; the text, row height and buttons keep the same size on every level;
- each level shows one 2 px guide line (`G` at x 45, `J` at x 67), in the same grey `#6a6a6a`;
- parents use the bold label (`Q`, embedded as a second font because of `font-weight: 600`).

The menu uses one palette for all levels: hierarchy comes from position, size and weight, not from colour. See `Examples/MenuOptionRows.html`.

### Buttons: vector arrows, press feedback, header hover

- **Arrows are shapes, not font glyphs.** Glyphs differ in width and baseline, so "<" and ">" never line up. Each button is a 21 x 17 box (`.arrow`, 1 px border) holding a `.chev` clip: a small square with only its left and bottom borders, rotated 45 degrees for "<" and -135 degrees for ">". The chevron is shifted about 2.8 units toward the centre of the box, so the visible stroke is centred, not the square.
- **Same buttons on every row.** The buttons sit at x 359 and 380 and end at 401, 12 units clear of the scroll bar. The plugin's hit test uses the same numbers (split at 380), so drawing and clicking agree.
- **Press feedback.** The `R` line carries a press field (0 none, 1 left, 2 right). The plugin sets it for about 80 ms after a click or a Left/Right key (`MarkPress`), and the SWF scales that button to 98.5 % around its centre. Larger values (97 % and below) read as the button sinking.
- **No focus ring.** The script sets `_root._focusrect = false` and `_root.tabChildren = false`, so Scaleform never draws its yellow/white focus rectangle around a clicked clip.
- **Header hover.** The `S` line carries a hover flag computed by `HandleMouse` from the pointer. The SWF shows a lighter band (`S#O`) and a brighter side bar (`S#U`), which tells the user the category can be clicked.

Try all of this in `Examples/preview/PerformanceDebugPreview.html` before touching the SWF.

### Sliders: position, range, step

The plugin sends a fraction from 0 to 1, `(value - low) / (high - low)` (`SliderFraction` ~2690), or -1 for rows without a slider. The SWF sets the fill width and moves the thumb, with no knowledge of the range. A drag maps x back to a value and snaps it to the step. See `Examples/MenuSliderRow.html` for the same row with the range, the step and the clamped arrows inside the SWF.

### Lists with pixel scrolling and ease-out scroll-to-top

The list has a first visible row. A header click calls `ScrollToSection` (~2951), which:

- sets the target to the category's first row and remembers where the list was drawn (`m_drawnOffset`);
- animates the pixel offset with ease-out cubic, `1 - (1 - p)^3`, over 0.35 s;
- fades rows that are half outside the list with `1 - 2 * outside / height`, so they do not cover the header or the footer.

A category near the end of the list cannot reach the top, so the view is pinned past the last full page. The next key press glides back instead of jumping. The wheel or a scroll bar drag cancels the animation.

### Opening and closing: fade and slide

The panel alpha and x offset are fields of the `H` line. The plugin computes them from the time since the last open or close (`FadeValue` ~2925):

- the fade lasts 0.2 s, with a 24 px slide;
- opening decelerates (ease-out) and closing accelerates (ease-in);
- reversing in the middle continues from the current value;
- the clip is hidden only when the fade-out ends, and input is released at once.

Because the time comes from the engine timer, the speed does not depend on the frame rate.

**Alternative without C++:** do the same timing inside the SWF with `getTimer()`, as `Examples/MenuFadeTransition.html` does. Use that for menus that do not need a plugin.

## 6. Convert and deploy

```
Bin\HtmlToSwf.exe deploy Examples\PerformanceDebug\UI\PerformanceDebug.html --project <game>.cryproject --no-lua --layer 20 --align dynamic --no-cursor
```

- **What it writes:** `Libs/UI/FlashAssets/PerformanceDebug/PerformanceDebug.swf` and `Libs/UI/UIElements/PerformanceDebug.xml`.
- **`--layer 20`:** draws the menu above other UI elements.
- **`--align dynamic`:** keeps the stage proportions on any screen.
- **`--no-cursor`:** leaves the cursor to the plugin, which shows it while the menu is open.
- **`--no-lua`:** the plugin drives the element, so no UIAction is needed.

Reload the level, or restart the game, to load a new SWF.

## 7. What the converter supports for this kind of menu

| Needed | Supported? |
|---|---|
| `opacity`, `_alpha` from a script | Yes |
| `transform` translate, scale and rotate; `_x`, `_y` and `_xscale` from a script | Yes, with `transform-origin: 0 0` on moved clips |
| `font-weight` 600 or more | Yes: a second, bold font is embedded |
| `getTimer()` | Yes |
| Script: functions, loops, `split`, `Number`, `Math` | Yes (see [WRITING_HTML.md](WRITING_HTML.md)) |
| CSS `transition`, `@keyframes`, `:focus` rings | No: animate in the script or from C++ |
| Arrow functions, `switch`, template strings, classes | No: compile error |
| DOM access (`document`, `style`) | No: silently does nothing |
