<!--
  DEPRECATION BANNER: uncomment this block when the workflow is integrated into the Sandbox editor.

  > **DEPRECATED:** this standalone tool was integrated into <PROJECT / BRANCH>.
  > See <COMMIT, PULL REQUEST OR RELEASE LINK> and use the Sandbox workflow instead.
  > This repository stays available for reference and receives no further updates.
-->

# CRYENGINE SWF UI from HTML

**Create Scaleform SWF menus for CRYENGINE from HTML.** `HtmlToSwf` is an external tool that converts an `.html` file into a Scaleform SWF/FlashUI element with the same visual and logic as the HTML. It does not change the engine at all.

- **What it is:** an external tool that converts an `.html` file into a Scaleform SWF (SWF 8, ActionScript 2) plus the UIElement XML that the CRYENGINE 5.7.1 UI system (FlashUI) loads.
- **What it keeps:** the same layout, look and logic you wrote in HTML, CSS and a small script, now running as Scaleform inside the game.
- **What it does not do:** it does not change the engine. There is no engine patch and no engine rebuild, and nothing renders HTML at runtime: the conversion happens ahead of time and the game only sees an SWF.
- **What makes it different:** it converts HTML instead of rendering it, so a menu written in HTML ships as a normal SWF asset.
- **What to know before writing HTML:** only a subset of HTML, CSS and JavaScript can be converted. Write to that subset (see [How to write HTML that converts correctly](Docs/WRITING_HTML.md)) or let an AI assistant convert an existing page to it.

## Project status and direction

This is a temporary standalone tool for stock CRYENGINE 5.7.1. The author plans to integrate the same workflow into the Sandbox editor as a plugin, in a future community custom 5.7 build. These are plans, not features, and there is no date. Until then, this external converter is the supported way.

**Deprecation plan.** When the Sandbox integration lands, this tool will be deprecated. The banner at the top of this README (kept as an HTML comment until then) will be turned on, with a link to the commit, pull request or release that integrates it.

## What converts and what does not

Converted: absolutely positioned and flex layouts, colours, gradients, borders, rounded corners, shadows, `opacity`, `transform` (translate, scale, rotate), TrueType fonts (embedded), PNG/JPG images, the built-in widgets (button, slider, cycler, stepper, toggle, tabs, progress and more), and a JavaScript subset compiled to ActionScript 2 with `getTimer()`, `Math` and MovieClip properties.

Not converted, or not linkable to ActionScript: CSS grid, `flex-wrap`, `@media`, `@keyframes` and `transition`, pseudo-elements, 3D and skew transforms, SVG, canvas, video, iframes, OTF fonts, browser JavaScript (DOM, `document`, `onclick` attributes, events), and JavaScript features outside the subset (arrow functions, `switch`, classes, template strings, `try`, `for...of`). Some of these fail with an error, others are silently ignored: [the rules page](Docs/WRITING_HTML.md) lists which is which, with tested do and don't pairs.

## Building

Requirements:
- Windows 10 or 11, x64.
- Visual Studio 2022 with the "Desktop development with C++" workload.
- CMake 3.16 or newer, in `PATH` (the one installed with Visual Studio works from a "x64 Native Tools Command Prompt for VS 2022").
- Qt 5.12 for MSVC x64. The CRYENGINE 5.7.1 source tree has it at `<CRYENGINE>\Code\SDKs\Qt\5.12.3_pyside2\Qt` once the 5.7.1 SDK package is unpacked into `Code\SDKs`. Any Qt 5.12 `msvc2017_64` installation works too.

The converter needs nothing else: no engine build, no GFxExport, no Flash tools.

From a Command Prompt (not PowerShell, because of `set`) in the repository folder:

```
set HTMLTOSWF_QT_DIR=<CRYENGINE>\Code\SDKs\Qt\5.12.3_pyside2\Qt
Build.bat
```

`Build.bat` writes `Bin\HtmlToSwf.exe` (command line) and `Bin\HtmlToSwfStudio.exe` (window), and copies the Qt DLLs they need next to them. Check it with `Bin\HtmlToSwf.exe --help`.

Intermediate files go to `%LOCALAPPDATA%\HtmlToSwfBuild`. If you build a second copy of the repository, delete that folder first: CMake refuses a build folder made for another source folder.

## Quick start

1. **Write the HTML.** Start from `HtmlToSwf scaffold MyMenu.html` or an example in `Examples/`. Put the stage size on the body: `<body data-swf-stage="1920x1080" data-swf-name="MyMenu">`.
2. **Convert it.** `Bin\HtmlToSwf.exe convert MyMenu.html` writes `MyMenu.swf`, `MyMenu.xml`, `MyMenu.lua` and a `MyMenu.png` preview next to the HTML. Fix every `error` it reports. A `warning` is an approximation you should check in the preview.
3. **Install it in the project.** `Bin\HtmlToSwf.exe deploy MyMenu.html --project <your .cryproject>` writes:
   - `<assets>/Libs/UI/FlashAssets/MyMenu/MyMenu.swf`
   - `<assets>/Libs/UI/UIElements/MyMenu.xml`
   - `<assets>/Libs/UI/UIActions/MyMenu.lua`, only if it does not exist yet (`--no-lua` skips it).
4. **Show it and drive it.**
   - **From Lua or Flow Graph:** `UIAction.ShowElement("MyMenu", 0)`, then call any function the HTML script marks with `export`, for example `UIAction.CallFunction("MyMenu", 0, "SetTitle", "Hello")`.
   - **From C++:** `gEnv->pFlashUI->GetUIElement("MyMenu")->GetInstance(0)`, then `SetVisible(true)` and `CallFunction("SetTitle", args)`.
   - **Events back from the SWF:** they arrive as UIElement events (`OnWidget`, `OnUiReady` and every `data-event`).

`Bin\HtmlToSwfStudio.exe` does the same with a window. It shows a live preview, a rule check and the widget tree, and reconverts every time the HTML is saved.

## Recommended workflow: preview in HTML first

Converting and testing in the engine is the expensive step, so settle the look before it:

1. **Preview:** build a standalone interactive HTML preview that opens in any browser, with no engine. Try the sizes, fonts, spacing, colours, hover and click animations, scrolling and transitions there.
2. **Adjust:** change the preview until it looks and behaves as wanted. An AI assistant can take an example HTML as the visual target and follow it, improve the look, add logic, or refine one part at a time.

   **Working with an AI assistant.** Ask the assistant to build interactive HTML examples first, so you can click through them and judge sizes, fonts, spacing and animations before anything is converted. You can also send your own example HTML as the target, and the assistant follows it item by item. A preview round costs seconds; a conversion plus an engine test costs minutes. Keep the engine for the final checks: whether the menu works in the game and changes the engine (resolution, quality settings and so on).
3. **Convert:** write the SWF version in the supported subset ([WRITING_HTML.md](Docs/WRITING_HTML.md)) and run `HtmlToSwf validate`.
4. **Test in the engine:** `deploy`, then check the menu in the game. Go back to step 2 for anything that differs.

Check in the preview before converting:
- arrows drawn as shapes (not font glyphs), the same size and centred in every button;
- no focus rings or outlines around clicked rows;
- a subtle button press (scale 0.985, about 80 ms; 0.97 already reads as sinking);
- a hover indicator on clickable category headers;
- arrows that stop at the first and last value (clamped, no wrap);
- rows that cannot be used are hidden, not greyed.

Reference previews go in `Examples/preview/`. `Examples/preview/PerformanceDebugPreview.html` is the preview of the Performance Debug menu.

## Documentation

| Document | Contents |
|---|---|
| [Docs/WRITING_HTML.md](Docs/WRITING_HTML.md) | How to write HTML that converts correctly: rules, tested do and don't pairs, converter messages and fixes |
| [Docs/TUTORIAL_PERFORMANCE_DEBUG.md](Docs/TUTORIAL_PERFORMANCE_DEBUG.md) | Worked example: the Performance Debug menu, a C++ plugin driving an SWF list with indentation, sliders, clamped arrows, scrolling and transitions |
| [Docs/HTML_REFERENCE.md](Docs/HTML_REFERENCE.md) | Full reference of supported HTML, CSS, widgets and the engine API |
| [Docs/COMMAND_LINE.md](Docs/COMMAND_LINE.md) | Command line, JSON output and job files, for scripts and AI agents |
| [Docs/TUTORIAL_FIRST_MENU.md](Docs/TUTORIAL_FIRST_MENU.md) | Step-by-step first menu |
| [Docs/ARCHITECTURE.md](Docs/ARCHITECTURE.md) | Design and architecture of the converter |

## Examples

| File | Shows |
|---|---|
| `Examples/MenuSliderRow.html` | A menu row with a slider (range and step) and arrows that stop at the ends |
| `Examples/MenuOptionRows.html` | A bold parent switch with indented child rows and guide lines, clamped option rows, hidden rows versus a disabled row |
| `Examples/MenuFadeTransition.html` | Opening and closing a panel with a fade and slide timed with `getTimer()` |
| `Examples/preview/PerformanceDebugPreview.html` | Interactive browser preview of the Performance Debug menu: category hover, click-to-top, button press, sliders, keys, open/close. Used as the visual target before conversion |

`Examples/PerformanceDebug/` holds the complete example: the Performance Debug menu (`UI/PerformanceDebug.html`) with its C++ plugin. The tutorial walks through it.

## Troubleshooting

| Problem | Fix |
|---|---|
| `Set HTMLTOSWF_QT_DIR to a Qt 5.12 installation` | The variable is missing or points to the wrong folder. It must contain `lib\cmake\Qt5`. |
| `cmake not found in PATH` | Run from a "x64 Native Tools Command Prompt for VS 2022", or add CMake to `PATH`. |
| `does not match the source ... used to generate cache` | Delete `%LOCALAPPDATA%\HtmlToSwfBuild` and build again. |
| `HtmlToSwf.exe` does not start (missing Qt DLL) | The post-build step runs `windeployqt`. Check that `<HTMLTOSWF_QT_DIR>\bin\windeployqt.exe` exists and build again. |
| The converter reports an `error` | Every message has a code and a fix in [Docs/WRITING_HTML.md](Docs/WRITING_HTML.md#5-converter-messages-and-what-to-do). |
| Text is missing or uses another font in the SWF | The font must be a TrueType `.ttf` available on the machine or loaded with `@font-face`; OTF is not converted. |
| The menu does not appear in the game | Check that the three files are in the project's assets (`Libs/UI/FlashAssets/<Name>/<Name>.swf`, `Libs/UI/UIElements/<Name>.xml`), that the element is shown (`UIAction.ShowElement` or `SetVisible(true)`), and run with `gfx_uiaction_log 1` and `sys_flash_log_options 1` to see the load and every function call in the log. |
| A function call does nothing | Only functions marked `export` in the HTML script are callable; they are listed in the generated `.xml`. |

## Fonts and licensing

The converter embeds the glyph outlines of the fonts used by the HTML into the SWF. An SWF is therefore only redistributable when the licence of each embedded font allows it. The examples use Windows fonts (Segoe UI, Consolas) because they are present on every development machine, so this repository ships no SWF: convert the examples locally. For anything you publish, use an open font, for example Open Sans or Noto (SIL Open Font License), loaded with `@font-face` from a local `.ttf`.

## Contributing

All code comments, documentation and examples are in English.

## Roadmap / future work

These are plans recorded for later. None of them is implemented.

- **Sandbox plugin:** the same workflow inside the Sandbox editor, in a future community custom 5.7 build. When it lands, this standalone tool is deprecated (see the deprecation plan above).
- **HtmlToSwfStudio as an HTML importer and editor:**
  1. Import an `.html` and show its element tree (the parts) next to the preview.
  2. Export clean HTML without logic: visual only, with correct names, so a simple visual can guide an AI or a designer.
  3. Export the SWF with or without logic. "With logic" keeps the supported script subset. "Without logic" is visual only and is driven from C++, like the Performance Debug menu.
  4. Edit in the Studio: move and resize parts, change colours and fonts, and write the result back to the HTML.
