# HtmlToSwf: HTML rules

An HTML file that follows these rules becomes a SWF (SWF 8, ActionScript 2) that Scaleform 4 in CRYENGINE 5.7.1 loads through FlashUI.
Working examples are in `Examples/`. To get a starting point, use `HtmlToSwf scaffold New.html` or **File > New HTML from template** in the Studio.

The converter checks the rules and lists errors and warnings with the line number (CLI or the **Rule check** panel in the Studio). An error blocks the SWF. A warning marks an approximation.

## 1. Page

| Rule | Example |
|---|---|
| The stage size comes from `<body>` | `<body data-swf-stage="1920x1080">` (default 1920x1080) |
| Element name in the engine | `data-swf-name="MyHud"` (default: file name) |
| Animation frames per second | `data-swf-fps="60"` (default 30) |
| Extra events that the script fires | `data-swf-events="OnA, OnB"` |
| CSS | Inside `<style>` or `<link rel="stylesheet" href="file.css">` |
| Images | Local PNG/JPG, path relative to the HTML (`<img src>` and `background: url()`) |
| Fonts | TrueType only (`.ttf`/`.ttc` with `glyf` outlines). Installed in Windows or through `@font-face { font-family: X; src: url(font.ttf) }` |

In FlashUI the SWF is scaled to the screen (`Align mode="fullscreen"`). Design at the stage size and use `px`.

Fonts are embedded in the SWF. Only the characters in use are included, plus the full Latin-1 set for text that changes at run time (`data-bind`, `data-part="value"`). A character missing from the font gives a warning and is not drawn.

## 2. Supported CSS

- **Selectors:** tag, `.class`, `#id`, `[attribute]`, `[attribute=value]`, descendant (`a b`), child (`a > b`). Pseudo-classes `:hover`, `:active`, `:checked`, `:first-child`, `:last-child`, `:nth-child()`, `:disabled` and `:root`. `:focus` is treated as `:hover`. Normal specificity and `!important` apply.
- **Variables:** `--name: value` and `var(--name, default)`, with inheritance.
- **Units:** `px`, `%`, `em`, `rem`, `vw`, `vh`, `vmin`, `vmax`, `pt`, `calc()`.
- **Box:** `display` (`block`, `inline`, `inline-block`, `flex`, `inline-flex`, `none`), `width`, `height`, `min-*`, `max-*`, `margin` (with `auto` to center), `padding`, `border`, `box-sizing`.
- **Position:** `position: relative | absolute | fixed`, `top/right/bottom/left`, `inset`, `z-index`.
- **Flex:** `flex-direction` (with `-reverse`), `justify-content`, `align-items`, `align-self`, `gap`, `flex-grow`, `flex-shrink`, `flex-basis` and `flex`. No `flex-wrap`: everything stays on one line.
- **Background:** color, `linear-gradient()` (angle or `to side`), `radial-gradient()` (`circle`/`ellipse`, `at` and sizes), multiple layers, `url()` with `background-size` (`cover`, `contain`, size) and `background-position`. Gradients with up to 15 colors.
- **Border:** width and color per side, `border-radius` per corner. A round element with different colors per side becomes ring quarters (spinner).
- **Effects:** outer `box-shadow` (with blur and spread), `text-shadow` (the first shadow), `opacity`, `filter: blur() drop-shadow()`, `mix-blend-mode` and `transform` (`translate`, `scale`, `rotate`) with `transform-origin`.
- **Text:** `color`, `font-family`, `font-size`, `font-weight` (bold ≥ 600), `font-style`, `letter-spacing`, `line-height`, `text-align`, `text-transform`, `white-space` (`normal`, `nowrap`, `pre`, `pre-wrap`) and HTML entities (`&rsaquo;`, `&minus;`, `&deg;` etc.).

## 3. What is not supported (and the alternative)

| Not supported | Do this instead |
|---|---|
| `grid` | Nested `flex` or `position: absolute` |
| `flex-wrap` | Separate rows |
| `@media`, `@supports` | One fixed stage per file |
| `@keyframes`, `transition` | `data-animate` or a `<script type="text/x-swf">` |
| `::before`, `::after`, `+`, `~` | Real elements in the HTML |
| `box-shadow: inset`, `backdrop-filter` | Gradient or image |
| `dashed`/`dotted`/`double` border | It is drawn solid (with a warning) |
| `background-repeat` | The image is drawn once |
| 3D `transform`, `skew`, `matrix` | Only `translate`, `scale` and `rotate` |
| Full JavaScript | Only `<script type="text/x-swf">` (section 6) |
| OTF/CFF fonts, fonts loaded by URL | Local `.ttf` file |
| Video, `<canvas>`, `<svg>`, `<iframe>` | Image or CSS shapes |

## 4. Widgets

A widget is an element with `data-widget="type"` and an `id`. `<button>`, `<input type="range|checkbox|radio">` and `<progress>` also become widgets on their own.
Inner parts are marked with `data-part`. Visual states come from CSS: `:hover`, `:active` and `:checked` on the widget itself or on the part.

| Type | Parts | Attributes | Event value |
|---|---|---|---|
| `button` | any content | `data-event` | `1` |
| `toggle`, `checkbox` | any content; checked look with `:checked` | `data-checked` (starts checked) | `0` or `1` |
| `radio` | same as above | `name` (group), `data-checked` | `1` on the selected one |
| `slider` | `track` > `fill`, `thumb`, `value` | `data-min`, `data-max`, `data-value`, `data-step`, `data-orient="vertical"`, `data-format="{v}%"`, `data-decimals` | number |
| `knob` | `dial`, `pointer`, `value` | `data-min/max/value/step`, `data-start` (-135), `data-sweep` (270) | number |
| `stepper` | `dec`, `value`, `inc` | `data-min/max/value/step`, `data-wrap="1"` | number |
| `cycler` | `prev`, `value`, `next` | `data-options="A\|B\|C"`, `data-value` (text or index), `data-wrap` | option text |
| `dropdown` | `value`, `list` > `option` (with `data-value`) | `data-value` | `data-value` of the option |
| `tabs` | children with `data-tab="pageId"`, one with `checked` | — | page id |
| `progress` | `track` (optional), `fill`, `value` | `data-min/max/value`, `data-loop="seconds"` (refills from 0 to 100 % in a loop), `data-orient` | `loop` on each cycle |
| `ring` (curved bar) | `value` and free text | `data-value`, `data-max`, `data-thickness`, `data-color`, `data-track-color`, `data-start`, `data-sweep`, `data-cap="round"`, `data-loop` | `loop` on each cycle |
| `pips` (segments) | repeated `pip` | `data-value` (how many are lit), `data-dim` (opacity of unlit ones, 25) | — |

Other attributes:
- `data-event="OnSomething"`: the widget also fires this event, in addition to the general `OnWidget` event.
- `data-bind="Name"` on any text: it becomes a field that the engine changes with `SetText("Name", ...)`.
- `id` on any element: it becomes a MovieClip that the engine can hide or show (`SetVisible`).
- `data-animate="spin|pulse|blink|bob|breathe"` with `data-speed`: continuous animation.
- `data-swf-hidden`: starts hidden.

Widget rules:
- In a `slider`, the `fill` sits inside the `track` and starts at its beginning. The `thumb` uses `position: absolute` inside the widget, which needs `position: relative`.
- In a `dropdown`, the `list` must be `position: absolute`. The rows are drawn at conversion time: `SetOptions` only hides extra rows.
- Tab pages can overlap in the same place (`position: absolute`). The converter draws all of them and shows only the page of the checked tab.

## 5. Communication with the engine

The converter generates the UIElement XML with these functions (engine → SWF):

| Function | Parameters | What it does |
|---|---|---|
| `SetValue` | `Id`, `Value` | Value of a widget (number, index, option value or tab id), without firing an event |
| `SetText` | `Id`, `Text` | Text of a `data-bind` or of a widget `value` |
| `SetVisible` | `Id`, `Visible` | Shows or hides a widget or an element with an `id` |
| `SetEnabled` | `Id`, `Enabled` | Enables or disables (disabled is shown at 40 %) |
| `SetOptions` | `Id`, `Options` | Replaces the options of a `cycler` (`"A\|B\|C"`) |
| `SetPaused` | `Id`, `Paused` | Pauses a looping `progress` or `ring` |
| `Call` | `Name`, `Arg1..3` | Calls a function of the page script |
| `export` functions | the ones in the script | See section 6 |

And these events (SWF → engine):

| Event | Parameters | When |
|---|---|---|
| `OnWidget` | `Id`, `Value` | Any interaction on any widget |
| `OnUiReady` | `Name` | The SWF has started |
| each `data-event` | `Id`, `Value` | Interaction on the widget that declared it |
| each name in `data-swf-events` | `Arg1..3` | When the script calls `flash.external.ExternalInterface.call(name, ...)` |

Lua example:
```lua
UIAction.CallFunction("MyMenu", 0, "SetValue", "Brightness", 80)
UIAction.RegisterElementListener(self, "MyMenu", -1, "OnWidget", "OnWidget")
```
The generated `.lua` already registers all events and writes each one to the log. It is only created in the project if it does not exist yet, so your edits are preserved.

## 6. Page script (`<script type="text/x-swf">`)

A JavaScript subset compiled to ActionScript 2. It runs after the widgets are registered.
- **Supported:** `var`/`let`/`const`, `function` (declaration and expression, with closures), `if`/`else`, `while`, `do`/`while`, `for`, `break`, `continue`, `return`, objects, arrays, `new`, `this`, `typeof`, common operators, `?:`, `&&`, `||`, comments.
- **Not supported:** `switch`, `for...in`/`of`, classes, arrow functions, template strings, `try`, regex, spread and destructuring.
- `export function Name(a, b)` publishes the function in the XML, so the engine can call it.
- Available Flash functions: `Math`, `String`, `Number`, `getTimer()`, the MovieClip/TextField API and `flash.external.ExternalInterface.call(event, ...)`.
- Available runtime functions: `SetValue`, `SetText`, `SetVisible`, `SetEnabled` and `UiKit_Widgets[id]` (the widget object). To observe all events, wrap `UiKit_Emit`, as the showcase does.

## 7. Outputs

| File | Where it goes in the project |
|---|---|
| `Name.swf` | `<assets>/Libs/UI/FlashAssets/Name/Name.swf` |
| `Name.xml` (UIElement) | `<assets>/Libs/UI/UIElements/Name.xml` |
| `Name.lua` (sample UIAction) | `<assets>/Libs/UI/UIActions/Name.lua`, only if it does not exist |
| `Name.png` | Preview, only next to the HTML |

`<assets>` is the first folder of `content.assets` in the `.cryproject`.
To show the element in the engine: `UIAction.StartAction("Name", {})` or `UIAction.ShowElement("Name", 0)`, in Lua or in the Flow Graph.

The PNG preview uses the same geometry as the SWF. The blur in the preview is approximate.
