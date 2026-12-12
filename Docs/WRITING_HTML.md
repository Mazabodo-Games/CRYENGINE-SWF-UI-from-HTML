# How to write HTML that converts correctly

HtmlToSwf does not run your page. It reads the HTML and CSS once, lays them out, and writes a fixed SWF (SWF 8, ActionScript 2) for Scaleform 4. Anything a browser would compute at runtime (media queries, CSS animations, the DOM, browser JavaScript) has no equivalent in the SWF. Write the page for a fixed stage and treat the script as ActionScript written with JavaScript syntax.

Every do and don't pair on this page was converted with `HtmlToSwf validate --json` on 12/12/2026. The **Result** column shows what the converter actually reported:
- **error:** no SWF is written.
- **warning:** an SWF is written with an approximation.
- **silent:** no message, and the feature simply does nothing in the game. These are the dangerous ones.

The full reference of supported properties is [HTML_REFERENCE.md](HTML_REFERENCE.md). The examples mentioned here are in `Examples/`, and the large worked example is in [TUTORIAL_PERFORMANCE_DEBUG.md](TUTORIAL_PERFORMANCE_DEBUG.md).

## 1. Page and stage

- **Stage size:** put it on the body: `<body data-swf-stage="1920x1080">` (1920x1080 is the default). Draw everything in `px` for that size. The engine scales the movie to the screen: the UIElement XML `Align` mode decides how (`--align fullscreen|dynamic|fixed`).
- **Element name:** `data-swf-name="MyMenu"` (the file name is the default). This is the name C++ and Lua use: `GetUIElement("MyMenu")`, `UIAction.ShowElement("MyMenu", 0)`.
- **Frame rate:** `data-swf-fps="60"` (the default is 30). It sets the timeline speed. Animations that use `getTimer()` keep their speed at any frame rate.
- **One fixed layout per file.** `@media` is ignored (warning). Make a second HTML for a second layout.

## 2. Layout and CSS

- **Position:** prefer `position: absolute` with `left`, `top`, `width` and `height` in px for everything the engine moves or reads back, such as list slots, sliders and arrows. Flex works for static groups.
- **Element origin:** an element with an `id` becomes a MovieClip, and its origin is its `transform-origin`. The default origin is the **centre**. If a script sets `_x`, `_y`, `_xscale` or `_yscale`, add `transform-origin: 0 0`. Otherwise the clip jumps by half its size. This is silent, and the Performance Debug HTML sets it on every moving clip.
- **Colours:** hex and rgb(a) colours work. Use one palette, written as CSS variables or repeated hex values.
- **Text:** `font-family` must resolve to a TrueType file. Windows fonts work, and so does `@font-face` with a local `.ttf`. `font-weight` of 600 or more embeds the bold face as a second font. Only the characters you use are embedded, plus Latin-1 for runtime text (`data-bind`). A character missing from the font is a warning and is not drawn.
- **Units:** `px`, `%`, `em`, `rem`, `vw`, `vh` and `calc()` are converted once at the stage size. Nothing reflows later.

| Don't | Result | Do | Result |
|---|---|---|---|
| `display: grid; grid-template-columns: 1fr 1fr` | **silent**: grid is ignored, items stack | `display: flex; gap: 10px`, or absolute positions | OK |
| `flex-wrap: wrap` | warning: "flex-wrap is not supported; items stay on one line" | one flex row per line | OK |
| `.box::before { content: "x" }` | warning: "Selector '.box::before' is not supported (pseudo-elements, + and ~ combinators)" | a real element in the HTML | OK |
| `@keyframes` / `animation` / `transition` | warning: "@keyframes is ignored; animate with data-animate or a text/x-swf script" | `data-animate="pulse"`, or a script with `getTimer()` (`Examples/MenuFadeTransition.html`) | OK, tested in the game |
| `@media (max-width: 500px)` | warning: "@media is ignored: the SWF has one fixed stage size (data-swf-stage)" | one HTML per stage size | OK |
| `box-shadow: inset ...` | warning: "inset box-shadow is not supported" | a gradient or an inner element | OK |
| `transform: skewX(10deg)` | warning: "transform skewx() is not supported" | `translate`, `scale`, `rotate` | OK |
| `border: 1px dashed #fff` | warning: "border-style dashed is drawn as solid" | a solid border, or separate small boxes | OK |
| a CJK character in Segoe UI | warning: "Character '...' (U+4e2d) is not in font segoeui.ttf; draw it as a shape or pick another font" | a font that has the glyph | OK |
| a clip moved by script without `transform-origin: 0 0` | **silent**: offset by half its size (seen in the game) | `transform-origin: 0 0` on the clip | OK, tested in the game |

## 3. Elements the engine talks to

- **`id`:** any element with an `id` becomes a named MovieClip. A script reaches it with `UiKit_Clip("Parent.Child")`, and the engine reaches it with `SetVisible("Id", true)`. Use unique, readable ids. The Performance Debug slots are `R0` to `R21`, with parts `R0H` (highlight), `R0L` (label), `R0T` (slider track) and so on.
- **`data-bind="Name"`:** turns a text into a field the engine or the script changes with `SetText("Name", text)`. Give the span a `width` wide enough for the longest runtime text.
- **Widgets** (`data-widget="slider|cycler|button|..."`) have fixed part names (`track`, `fill`, `thumb`, `value`, `prev`, `next`, ...). An unknown widget type is an error: "Unknown data-widget "spinner"; supported: slider, checkbox, cycler, progress, pips, ring, tabs, knob, dropdown, toggle, button, radio, stepper".
- **Functions the engine calls** must be top-level `export function Name(args)` in the script. Only exported functions are written to the UIElement XML. A function without `export` compiles but is **silently** unreachable from C++ and Lua. In the Performance Debug HTML, `export function SetPanel(data)` is the only entry point, and the plugin calls it with `CallFunction("SetPanel", args)`.
- **Events to the engine:** every widget raises `OnWidget(id, value)`. Add `data-event="OnSomething"` for a named event, or call `flash.external.ExternalInterface.call("OnSomething", a, b)` from the script and list the name in `data-swf-events`.

## 4. The script (`<script type="text/x-swf">`)

The script is compiled to ActionScript 2 bytecode and runs inside the SWF. It has no `window`, no `document`, no DOM and no browser events.

**Works:** `var`, `let` and `const`; function declarations and expressions, closures included; `if`/`else`, `for`, `while`, `do`/`while`, `break`, `continue` and `return`; objects, arrays, `new`, `this` and `typeof`; the usual operators, `?:`, `&&` and `||`. It can also use `Math`, `String`, `Number`, `getTimer()` (milliseconds since start), MovieClip and TextField properties (`_x`, `_y`, `_xscale`, `_yscale`, `_alpha`, `_visible`), the runtime helpers (`SetValue`, `SetText`, `SetVisible`, `SetEnabled`, `UiKit_Clip`), and `flash.external.ExternalInterface.call`.

| Don't | Result | Do | Result |
|---|---|---|---|
| `var f = (a) => a * 2;` | error: "Unexpected '>'" | `var f = function(a) { return a * 2; };` | OK |
| `switch (k) { case 1: ... }` | error: "Expected ';' but found '{'" | `if (k == 1) ... else if ...` | OK |
| `` `row ${n}` `` | error: "Unexpected '`'" | `"row " + n` | OK |
| `for (var x of a)` | error: "Expected ';' but found 'of'" | `for (var i = 0; i < a.length; i++)` | OK |
| `class Row { }` | error: "Expected ';' but found 'Row'" | constructor functions and plain objects | OK |
| `try { } catch (e) { }` | error: "Expected ';' but found '{'" | check values before using them | OK |
| `document.getElementById("Box").style.opacity = 0.5` | **silent**: compiles, does nothing in the game | `UiKit_Clip("Box")._alpha = 50` | OK |
| `<div onclick="...">` | **silent**: the attribute is ignored | `data-widget="button"` and handle `OnWidget` | OK |
| `<script>` without the type | warning: "<script> without type="text/x-swf" is ignored (browser JavaScript does not run in Flash)" | `<script type="text/x-swf">` | OK |
| `function SetTitle(t)` called from C++ | **silent**: not in the XML, so the call is lost | `export function SetTitle(t)` | OK, listed in the XML |

Notes:
- **Run code every frame:** wrap the runtime tick instead of replacing `_root.onEnterFrame`, as `Examples/MenuFadeTransition.html` does: `var tick = UiKit_Tick; UiKit_Tick = function() { tick(); MyUpdate(); };`. Do the same with `UiKit_Emit` to react to widget events in the script.
- **Timing:** use `getTimer()` differences, not frame counts, so the speed does not depend on the frame rate.
- **Numbers from the engine:** they may arrive as strings. Convert them with `Number(value)` before doing arithmetic.
- **`_alpha` and scale values are 0 to 100**, not 0 to 1.

## 5. Converter messages and what to do

| Message | Meaning | Fix |
|---|---|---|
| `Unexpected 'X'` / `Expected 'X' but found 'Y'` | JavaScript outside the subset (section 4) | Rewrite with the supported syntax |
| `Unknown data-widget "X"; supported: ...` | Misspelt or unsupported widget type | Use one of the listed types |
| `X is not supported` / `X is ignored` | CSS feature without an SWF equivalent | Use the alternative from section 2 |
| `border-style X is drawn as solid` | Approximation | Accept it, or build the pattern from boxes |
| `Character 'X' (U+....) is not in font ...` | Missing glyph | Pick a font that has it |
| `data-tab points to a missing id` | A tab names a page that does not exist | Fix the id |
| `Cannot load image` / `Cannot read stylesheet` / `Cannot read script` | Wrong relative path | Paths are relative to the HTML file |

## 6. Checklist before converting

1. The body has `data-swf-stage` and `data-swf-name`.
2. Everything the engine or the script moves has an `id`, `position: absolute` and `transform-origin: 0 0`.
3. Runtime texts use `data-bind` and have a width.
4. The script uses only the subset, and the functions the engine calls are `export`.
5. `HtmlToSwf validate page.html --json` reports no `error`, and you have read every `warning`.
6. `HtmlToSwf preview page.html` looks right. Then `deploy` and check the page in the game.
