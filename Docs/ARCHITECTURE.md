# HtmlToSwf: design of the HTML → SWF tool (Scaleform 4 / CRYENGINE 5.7.1 FlashUI)

Date: 10/12/2026. Status: v1 in development in this folder. The previous Python method is in `_oldMethod`.

## 1. Goal
Instantly convert an HTML file that follows the rules in `HTML_REFERENCE.md` into:
- a `.swf` (SWF 8, ActionScript 2) with shapes, text and embedded fonts, images, hover and pressed states, and the widget logic;
- a UIElement XML with the functions and events already declared;
- an optional example UIAction Lua;
- a PNG preview that matches the SWF geometry exactly.

It must also be possible to install everything into the right CRYENGINE project (`<assets>/Libs/UI/...`) from the `.cryproject`.

It is not only for HUDs: any 2D screen, such as menus, settings, dialogs and inventory, follows the same path.
In the future, the tool becomes a Sandbox plugin. For now it is external.

## 2. Deliverables
| Piece | What it is |
|---|---|
| `HtmlToSwfCore` (C++ lib) | HTML/CSS parser, layout, widgets, script-to-AS2 compiler, SWF writer, XML/Lua generator, deploy |
| `HtmlToSwf.exe` (CLI) | Commands for `.bat` files, scripts and AI tools, with JSON output (`--json`) |
| `HtmlToSwfStudio.exe` (Qt) | Dark interface in the Sandbox style: open HTML, automatic conversion on save, preview, widget and event tree, rule errors, deploy |
| `HtmlToSwf_DragAndDrop.bat` | Dragging one or more `.html` files converts them next to the file. With `HTMLTOSWF_PROJECT` set, it also installs into the project |
| `Docs/` | Design, HTML rules, CLI reference and AI command reference, runtime and events |

## 3. Architecture
```
HTML + CSS ──► DOM ──► styles (cascade, var(), :hover/:active) ──► layout (block, flex, absolute)
          ──► scene (sprites, shapes, text, images, filters) + widgets (metadata)
          ──► SWF: DefineShape3/Font3/Text2/EditText/BitsLossless2/Sprite/PlaceObject3 + DoAction
              (AS2 runtime "UiKit" + generated init + compiled <script type="text/x-swf">)
          ──► UIElement XML + UIAction Lua + PNG (same scene drawn with QPainter)
```
- **Fonts:** custom TrueType reader (glyf/loca/cmap/hmtx). The outlines go into `DefineFont3`, with only the characters that are used. The game does not depend on system fonts.
- **Script:** a compiler for a JavaScript subset (var, function, if/else, while, for, return, objects, arrays, calls, operators) generates AS2 bytecode. The widget runtime is also written in this subset (`Runtime/UiKit.js`), so the behavior stays readable and editable.
- **Communication with C++:**
  - SWF → engine: `ExternalInterface.call(event, id, value)`. Each `data-event` becomes an `<event>` in the XML.
  - Engine → SWF: generic functions `SetValue`, `SetText`, `SetVisible`, `SetEnabled`, `SetOptions` and `Call`, plus the functions declared in the `<script>` with `export`.
- **Deploy:** reads the `.cryproject` (JSON) and writes into `content.assets[0]`, in the folders `Libs/UI/FlashAssets/<Name>/<Name>.swf`, `Libs/UI/UIElements/<Name>.xml` and, optionally, `Libs/UI/UIActions/<Name>.lua`.

## 4. v1 widgets
Button (with states), toggle, checkbox, radio group, horizontal slider, vertical slider, stepped slider, rotary knob, stepper (− value +), cyclic selector (◀ value ▶), dropdown (resolution, etc.), tabs, progress bar, refilling bar (0→100 % in a loop), curved progress ring, segmented bar (pips), text bound to C++, and image.

## 5. Commands (CLI and AI tools)
`convert`, `deploy`, `validate`, `inspect`, `preview`, `scaffold`, `run <job.json>`. The details are in `COMMAND_LINE.md`. All output can be JSON, with exit code 0 for success, 1 for a rule error and 2 for wrong usage.

## 6. Known limits (Flash/Scaleform)
There is no `backdrop-filter`, grid, web fonts by URL, video or arbitrary CSS animations. The full list and the approximations are in `HTML_REFERENCE.md`.

## 7. Tests
1. Structural: GFxExport (Scaleform 4.6) opens the `.swf`.
2. In the engine: DX12 GameLauncher on a hidden desktop, with the GameSDK test project, the `rt-viewanddebug` map and the `CE571-BUILD.lock` lock.
3. Screen captures and a log with `gfx_uiaction_log 1`, proving SWF → C++ events and C++ → SWF calls.

## 8. Phases
1. Core, CLI and `.bat` (conversion and deploy).
2. Widget runtime and showcase, with an in-engine test.
3. Qt Studio (preview, file watching, deploy).
4. Future: Sandbox plugin (panel inside the editor), keyframe animations and SVG import.
