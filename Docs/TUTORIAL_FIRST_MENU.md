# Tutorial: HTML → SWF for CRYENGINE

The tool is separate from the engine and the project. It is not a plugin and it is not code inside them. It only reads the HTML and writes the UI files (`.swf`, `.xml`, `.lua`).
The full rule reference is in `HTML_REFERENCE.md`.

## 1. Three ways to convert

1. **Drag and drop:** drop the `.html` file onto `HtmlToSwf_DragAndDrop.bat`. The `.swf`, `.xml`, `.lua` and `.png` files appear next to the HTML.
   To install straight into the game, write the path of the `.cryproject` on the first line of `HtmlToSwf_Project.txt`.
2. **Window:** open `Bin\HtmlToSwfStudio.exe`, then **File > Open HTML** (or drag the HTML onto the window).
   - Each time you save the HTML, the conversion runs again.
   - **F6** installs into the project.
3. **Command** (for scripts and AI tools):
   ```
   Bin\HtmlToSwf.exe convert MyHud.html
   Bin\HtmlToSwf.exe deploy MyHud.html --project E:\MyGame\MyGame.cryproject
   ```

To start from scratch, use **File > New HTML from template** or `Bin\HtmlToSwf.exe scaffold MyHud.html`.

## 2. The required skeleton

```html
<!DOCTYPE html>
<html><head><meta charset="utf-8">
<style>
  body { margin: 0; width: 1920px; height: 1080px; font-family: "Segoe UI", sans-serif; color: white; }
  .panel { position: absolute; left: 40px; bottom: 40px; padding: 16px; border-radius: 12px; background: rgba(0,0,0,0.7); }
</style></head>
<body data-swf-stage="1920x1080" data-swf-name="MyHud">
  <div class="panel"> ... components ... </div>
</body></html>
```

Golden rules:
- Use sizes in `px`, build the layout with `flex` or `position: absolute`, and use installed `.ttf` fonts.
- Each component gets `data-widget` and an `id`. Its inner parts get `data-part`.
- Visual states come from the CSS itself: `:hover` (mouse over), `:active` (pressed) and `:checked` (on).
- Regular JavaScript does not run. For logic, use `<script type="text/x-swf">` (see section 4).

## 3. Minimal components

### Button
```html
<button id="Play" class="btn" data-event="OnPlay">PLAY</button>
<style>
  .btn { padding: 10px 20px; border-radius: 8px; background: #2a8fd6; color: white; }
  .btn:hover { background: #45a6ea; }
  .btn:active { background: #1d6fae; }
</style>
```

### Toggle (on/off)
```html
<div data-widget="toggle" id="Subtitles" class="sw" data-checked><div class="ball"></div></div>
<style>
  .sw { position: relative; width: 58px; height: 30px; border-radius: 15px; background: #333; }
  .sw .ball { position: absolute; left: 4px; top: 4px; width: 22px; height: 22px; border-radius: 50%; background: #aaa; }
  .sw:checked { background: #5ee08a; }
  .sw:checked .ball { left: 32px; background: white; }
</style>
```
With `data-widget="checkbox"`, it works the same way. With `data-widget="radio" name="group"`, only one item of the group stays checked.

### Slider
```html
<div data-widget="slider" id="Volume" class="sl" data-min="0" data-max="100" data-value="40" data-step="5">
  <div data-part="track" class="track"><div data-part="fill" class="fill"></div></div>
  <div data-part="thumb" class="dot"></div>
  <span data-part="value" style="position:absolute; left:310px">40</span>
</div>
<style>
  .sl { position: relative; width: 300px; height: 30px; }
  .track { position: absolute; left: 0; right: 0; top: 13px; height: 4px; background: #333; }
  .fill { position: absolute; left: 0; top: 0; bottom: 0; width: 40%; background: #4cc2ff; }
  .dot { position: absolute; left: 40%; top: 50%; width: 18px; height: 18px; margin: -9px 0 0 -9px; border-radius: 50%; background: white; }
</style>
```
For a vertical slider, use `data-orient="vertical"` and an upright track. For a rotary knob, use `data-widget="knob"` with the parts `dial`, `pointer` and `value`.

### Bar (health) and a bar that refills from 0 to 100 %
```html
<div data-widget="progress" id="Health" class="bar" data-value="72"><div data-part="fill" class="fills"></div></div>
<div data-widget="progress" id="Reload" class="bar" data-loop="2.5" data-event="OnReloaded"><div data-part="fill" class="fills"></div></div>
<style>
  .bar { position: relative; width: 300px; height: 20px; border-radius: 10px; background: #333; }
  .fills { position: absolute; left: 0; top: 0; bottom: 0; width: 50%; border-radius: 10px; background: linear-gradient(90deg, #d7263d, #ff7a59); }
</style>
```
The `data-loop="seconds"` attribute makes the bar fill in a loop and fires the event on each cycle.

### Curved bar (ring or speedometer)
```html
<div data-widget="ring" id="Shield" class="ring" data-value="65" data-thickness="10" data-color="#ff5d8f" data-cap="round">
  <span data-part="value">65</span>
</div>
<style> .ring { width: 150px; height: 150px; display: flex; align-items: center; justify-content: center; font-size: 28px; } </style>
```
For a half arc, use `data-start="-120" data-sweep="240"`. `data-loop` also works here.

### Dropdown (resolution)
```html
<div data-widget="dropdown" id="Resolution" class="dd" data-value="1920x1080">
  <span data-part="value">1920 x 1080</span>
  <div data-part="list" class="list">
    <div data-part="option" class="option" data-value="1280x720">1280 x 720</div>
    <div data-part="option" class="option" data-value="1920x1080">1920 x 1080</div>
  </div>
</div>
<style>
  .dd { position: relative; width: 240px; height: 36px; background: #222; }
  .list { position: absolute; left: 0; top: 40px; width: 240px; background: #111; }
  .option { padding: 6px 12px; } .option:hover { background: #333; }
</style>
```
For the ◀ value ▶ selector, use `data-widget="cycler"` with `data-options="Low|Medium|High"` and the parts `prev`, `value` and `next`.
For a number with − and +, use `data-widget="stepper"` with the parts `dec`, `value` and `inc`.

### Tabs
```html
<div data-widget="tabs" id="Tabs" class="tabs">
  <div class="tab" data-tab="VideoPage" checked>VIDEO</div>
  <div class="tab" data-tab="AudioPage">AUDIO</div>
</div>
<div id="VideoPage" class="page"> ... </div>
<div id="AudioPage" class="page"> ... </div>
<style>
  .tabs { display: flex; } .tab { padding: 12px 20px; color: #888; }
  .tab:checked { color: #4cc2ff; border-bottom: 3px solid #4cc2ff; }
  .page { position: absolute; left: 0; top: 60px; right: 0; }
</style>
```

### Text that the engine changes, and animation
```html
<span data-bind="Objective">Find the key</span>
<div class="spinner" data-animate="spin" data-speed="1"></div>
```

## 4. Talking to the engine

- **Engine → SWF:** use `SetValue`, `SetText`, `SetVisible`, `SetEnabled` and `SetOptions`, plus the `export` functions of your script. Lua example:
  ```lua
  UIAction.CallFunction("MyHud", 0, "SetValue", "Health", 30)
  ```
- **SWF → engine:** every component fires `OnWidget(Id, Value)`. Components with `data-event` also fire that event.

The generated `.lua` already listens to every event and writes each one to the log. To show the screen, use `UIAction.StartAction("MyHud", {})`.

```html
<script type="text/x-swf">
  export function SetHealth(v) { SetValue("Health", v); }
</script>
```

## 5. If something did not convert

The Studio **Rule check** panel, or the `.bat` output, shows the line and the reason. Errors block the SWF. Warnings mark an approximation, for example `flex-wrap`, `grid`, `@keyframes` and dashed borders. The list of what is and is not supported is in `HTML_REFERENCE.md`.
