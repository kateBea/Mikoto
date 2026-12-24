# Game Settings

The player's graphics and audio settings from scripts, on a small courtyard that shows what each setting changes: shadows, ambient occlusion in the creases, bloom on the glowing spheres, anti-aliasing on the thin edges. Open it from the World selector, press Play, then click the Game view.

The panel on the screen lists every setting with its key: 1-4 pick a quality preset ( Low, Medium, High, Ultra ); Q, W, E, R, T and Y change shadows, ambient occlusion, anti-aliasing, the render resolution, bloom and ray-traced shadows one at a time ( the preset becomes Custom ); O, P, U and I change the window mode, the window size, VSync and the frame cap; - and + the master volume, M the game's own "Music" volume. S saves, L loads, Backspace resets to the defaults.

The settings live in a file per user and per project ( SDL's preference folder: `%APPDATA%/Mikoto/<project>/Settings.yaml` on Windows ), which the built game reads and applies at startup. In the editor the window, VSync and frame cap are kept and saved but not applied, so Play never resizes the editor, and Play uses its own file ( `Settings ( Editor Play ).yaml` ).

`SettingsPanel` drives `GameSettings`; `MusicVolume` applies the named "Music" volume to a looping AudioSource. `Assets/Audio/Music.wav` is a short synthesized loop made for this demo.
