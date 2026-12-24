# Kenney Platformer 3D

A small 3D platformer from Kenney's Platformer Kit: a main menu, a level select, settings, two levels, pause, level complete and game over, with fades between scenes.

Press Play in the main menu scene. Move with WASD ( or the arrows, or the left stick ), sprint with Shift ( or X ), jump with Space ( or A ), orbit the camera with the right mouse button ( or the right stick ). Collect coins and jewels, ride the moving platforms, bounce on springs, keep clear of spikes and saws, and reach the flag. Escape or Start pauses.

## How it is made

- **Scenes**: `MainMenu`, `Level_1` ( Meadow ) and `Level_2` ( Peaks ), 3D scenes on Jolt.
- **Game Instance** ( Project Settings > Game classes ): `PlatformerGame` keeps lives, coins and the unlocked levels across scenes and loads them with `SceneManager.LoadScene` and a fade.
- **The hero**: `character-oobi.glb` with a Character Controller; `Player3D` plays the kit's `idle`, `walk`, `sprint`, `jump` and `fall` clips, rides moving platforms and orbits the camera without passing through walls.
- **The level**: the kit's GLB blocks with box colliders; `MovingPlatform` ( kinematic bodies on an eased path ), `Spinner`, and `Zone3D` for coins, jewels, spikes, saws, springs and the goal, measured against the player without physics triggers.
- **Menus and settings**: the same `MainMenu`, `LevelFlow` and `SettingsScreen` as the 2D game, plus ray-traced shadows where the GPU has them.
- **Sounds**: the New Platformer Pack's effects, as WAV in `Assets/Audio`.

## Assets

`Assets/ThirdParty/Kenney/kenney_platformer-kit` is the whole kit as Kenney ships it, license included: Kenney ( https://kenney.nl ), CC0. The sounds come from Kenney's New Platformer Pack, also CC0.
