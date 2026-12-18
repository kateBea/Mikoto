---
name: play-test
description: Run the game in the Mikoto editor and test it: play, drive it with input, read the console, take screenshots, stop.
---

# Play-testing

1. Build scripts that changed: `build_scripts`; fix the errors it returns first.
2. `play`. The scene runs as the game; edits are refused until `stop`.
3. Drive it with `send_input`: the project's actions ( Horizontal, Vertical, Jump… ) with values from -1 to 1, or keys and mouse buttons, for some frames.
4. Watch: `screenshot` with view game, `read_console` for what scripts print, `run_lua` ( when the user allowed it ) to query state.
5. For precise checks, `pause`, then `step_frames` and screenshot between steps. `set_time_scale` slows the game down.
6. `stop` when done: the scene returns to how it was.
7. Report what you saw and what you think is wrong, with the screenshots that show it.
