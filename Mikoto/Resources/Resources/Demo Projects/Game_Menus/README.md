# Game Menus

A game's menus from the canvas's widgets: a main menu with a level list, a settings screen, credits, and a pause menu.

Press Play. Use the mouse, or the keyboard ( arrows move between controls, Enter or Space activates, Escape goes back, Tab steps through ), or a gamepad ( D-pad or left stick, A activates, B goes back, the shoulders step through ). Pick Play, then Escape or the gamepad's Start pauses.

## What it shows

- **Widgets** ( Inspector: Canvas > Add widget ): buttons, toggles, sliders, and the new **dropdown** and **list**, whose options are the text's lines. A closed dropdown steps through its options with left and right; activating it opens its list.
- **Focus navigation**: arrows and the stick move to the nearest control in that direction; held directions repeat. The focused control has a gold outline.
- **Settings**: the dropdowns, toggles and slider change `GameSettings`: window mode, resolution ( filled from the display with `SetOptions` ), quality preset, frame cap, VSync, bloom and master volume. Back saves them.
- **Credits** are built by the script with `Canvas.AddElement`, `SetParent`, `SetColor` and `SetFontSize`.
- **Back**: `Canvas.WasCancelled` reports Escape or the gamepad's B; the pause key while playing comes from `Input`, as nothing on screen has the focus then. The pause menu sets `Time.TimeScale` to zero.
- **Quit** calls `Application.Quit`: a built game closes; Play in the editor logs it and keeps running.
