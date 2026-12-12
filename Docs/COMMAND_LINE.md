# HtmlToSwf: command line (scripts, .bat files and AI agents)

Executable: `Bin\HtmlToSwf.exe`. All output can be JSON with `--json`, so a script or an AI agent can read the result without parsing free text.

**Exit codes:**
- `0`: success.
- `1`: error in the HTML (rules) or while writing.
- `2`: wrong usage.

## Commands

| Command | What it does |
|---|---|
| `convert <file.html> [--out folder] [--name Name] [--project p]` | Generates `.swf`, `.xml`, `.lua` and `.png` (next to the HTML, or in `--out`). With `--project` (or `HTMLTOSWF_PROJECT`), it also installs into the project |
| `deploy <file.html> --project <.cryproject or folder>` | Converts and installs directly into `<assets>/Libs/UI/...` |
| `validate <file.html>` | Only checks the rules and compiles |
| `inspect <file.html>` | Lists widgets, clips, functions, events and fonts |
| `preview <file.html> [--out img.png]` | Only the PNG preview |
| `scaffold <new.html> [--stage 1280x720]` | Creates a starter HTML that follows the rules |
| `run <job.json>` | Runs several jobs (format below) |
| `help` | Help |

**Options:**
- `--json`
- `--layer n` (GFx layer, default 5)
- `--align fullscreen|dynamic|fixed`
- `--no-cursor`
- `--no-lua`
- `--no-preview`

**Environment variable:** `HTMLTOSWF_PROJECT` sets the default project.

## JSON output (`convert`, `deploy`, `validate`, `inspect`)

```json
{
  "ok": true, "exitCode": 0, "name": "MyMenu", "width": 1920, "height": 1080, "swfBytes": 77412,
  "input": "F:\\...\\MyMenu.html",
  "diagnostics": [ { "level": "warning", "line": 42, "message": "flex-wrap is not supported; items stay on one line" } ],
  "widgets": [ { "id": "Brightness", "kind": "slider", "clip": "Settings.Brightness", "event": "OnSlider",
                 "options": { "min": "0", "max": "100", "value": "55" } } ],
  "functions": [ { "name": "SetValue", "params": ["Id", "Value"] } ],
  "events": [ { "name": "OnWidget", "params": ["Id", "Value"] } ],
  "fonts": ["segoeui.ttf", "segoeuib.ttf"],
  "written": ["F:\\...\\MyMenu.swf", "..."]
}
```

## Job file (`run job.json`)

Relative paths start from the folder of the `.json` file.

```json
{
  "jobs": [
    { "html": "Menus/MainMenu.html", "command": "convert", "out": "Build/UI" },
    { "html": "Hud/Hud.html", "command": "deploy", "project": "E:/MyGame/MyGame.cryproject", "name": "GameHud", "lua": false }
  ]
}
```

**Fields of each job:**
- `html` (required).
- `command`: `convert`, `deploy`, `validate`, `inspect` or `preview`. Default: `convert`.
- `out`
- `name`
- `project`
- `lua` (default `true`)
- `preview` (default `true`)
- `layer`
- `align`
- `cursor`

The response is `{ "ok": ..., "jobs": [ result of each one ] }`.

## Workflow for a script or AI agent to create or change a screen

1. Write or edit the HTML following `HTML_REFERENCE.md`. For a new screen, start from `scaffold` or copy parts of the pages in `Examples/`.
2. Run `HtmlToSwf validate screen.html --json` and fix every `error`. Each `warning` is an approximation: decide whether it is acceptable.
3. Run `HtmlToSwf preview screen.html --out screen.png` and look at the image.
4. Run `HtmlToSwf deploy screen.html --project <.cryproject> --json` and check `written`.
5. In the engine:
   - show the screen with `#UIAction.StartAction('Name', {})` (console with `-devmode`);
   - change values with `#UIAction.CallFunction('Name', 0, 'SetValue', 'Id', value)`;
   - follow the `[Name] OnWidget ...` lines in the log, written by the generated `.lua` (`gfx_uiaction_log 1` shows the dispatch in C++).

## Related tools

- `HtmlToSwf_DragAndDrop.bat`: drag one or more `.html` files onto it. If `HtmlToSwf_Project.txt` (next to the `.bat`) has the path of a `.cryproject` on its first line, the files are also installed into the project.
- `Bin\HtmlToSwfStudio.exe [file.html]`: a user interface in the style of the Sandbox editor. It converts on save, shows the preview, the widget list, the engine API and the rule check, and installs into the project (F5 converts, F6 installs).
- `Build.bat`: rebuilds both executables in `Bin\` (Qt 5.12 from the CRYENGINE SDK and Visual Studio 2022).
