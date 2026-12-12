# Performance Debug (example plugin)

A native Win64 CRYENGINE 5.7.1 plugin that opens an in-game settings menu (key **I**) and changes renderer settings live: graphics presets, VSync, frame cap, internal resolution scale, anti-aliasing, global illumination, ambient occlusion, reflections and more. The menu is `UI/PerformanceDebug.html`, converted to an SWF with HtmlToSwf. The plugin owns all input and state and sends the panel contents to the SWF. [Docs/TUTORIAL_PERFORMANCE_DEBUG.md](../../Docs/TUTORIAL_PERFORMANCE_DEBUG.md) explains how it works.

The graphics presets are the engine's own quality levels: Low, Medium, High and Very High set `sys_spec_Full` to 1, 2, 3 and 4, so all twelve quality groups follow the preset.

Rows whose console variables do not exist in your engine build are hidden. Some ray tracing, AO and upscaler rows only appear in engine builds that add those variables.

## Build

From a Visual Studio 2022 developer prompt, against a configured CRYENGINE 5.7.1 source tree:

```
cmake -S . -B <build folder> -G "Visual Studio 17 2022" -A x64 -DCRYENGINE_ROOT=<CRYENGINE> -DCRYENGINE_PROFILE_BUILD=<CRYENGINE>/solutions_cmake/win64
cmake --build <build folder> --config Profile --target CryPerformanceDebug
```

Use `--config Release` for a Release DLL. Only the plugin module is compiled; the engine is not rebuilt.

## Install

1. Copy `CryPerformanceDebug.dll` to `<project>/bin/win_x64/CryPerformanceDebug/`.
2. Add the plugin to `require.plugins` in your `.cryproject`:

   ```json
   { "path": "<project>/bin/win_x64/CryPerformanceDebug/CryPerformanceDebug", "platforms": ["Windows"], "type": "EPluginType::Native" }
   ```
3. Convert and install the menu:

   ```
   Bin\HtmlToSwf.exe deploy Examples\PerformanceDebug\UI\PerformanceDebug.html --project <project>.cryproject --no-lua --layer 20 --align dynamic --no-cursor
   ```
4. Start the GameLauncher with `-project <project>.cryproject`. The log shows `Performance Debug: native Win64 Profile plugin initialized`.

## Controls

| Key | Action |
|---|---|
| I | Open or close |
| Up / Down, mouse wheel | Move through the list |
| Left / Right | Change the value; arrows stop at the ends |
| Enter | Run "Restore settings changed by this menu" |
| Esc | Close |

The mouse works too: click a category to scroll it to the top, click the arrows, drag sliders and the scroll bar.

## Console

| Command / variable | Effect |
|---|---|
| `pd_menu open`, `pd_menu close` | Open or close the menu |
| `pd_menu status` | Print every row and its value |
| `pd_menu focus "Internal scale"` | Select a row by name |
| `pd_menu restore` | Restore the settings changed by the menu |
| `pd_menu motion` | Print the scroll and fade state (for tests) |
| `pd_ui_scale 50..200` | Menu size in percent |
| `pd_menu_swf 0/1` | 1 uses the SWF, 0 a simple debug overlay |
