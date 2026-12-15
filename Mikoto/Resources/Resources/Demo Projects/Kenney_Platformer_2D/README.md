# Kenney Platformer 2D

A small 2D platformer from Kenney's New Platformer Pack: a main menu, a level select, settings, two levels, pause, level complete and game over, with fades between scenes.

Press Play in the main menu scene. Run with A and D ( or the arrows, the D-pad or the left stick ), jump with Space, W or the gamepad's A; a longer press jumps higher. Stomp enemies from above, avoid the spikes and their sides, collect coins ( 1 ) and gems ( 5 ), and reach the flag. Escape or Start pauses.

## How it is made

- **Scenes**: `MainMenu`, `Level_1` ( Grassland ) and `Level_2` ( Sky Climb ), each a 2D scene on Box2D ( Simulation Settings ).
- **Game Instance** ( Project Settings > Game classes ): `PlatformerGame` keeps lives, coins and the unlocked levels across scenes and loads them with `SceneManager.LoadScene` and a fade.
- **Levels**: a tile map with a Tilemap Collider 2D, sprites from the pack's sheets with frame animations, Box2D bodies with the 2D colliders.
- **Scripts** ( C# ): `Player2D` ( run, variable jump, coyote time, stomp bounce, blinking safety after a hit ), `Enemy2D` ( patrols, turns at walls and ledges, squashed from above ), `Pickup2D`, `Hazard2D`, `Goal2D`, `Follow2D`, and the menus shared with the 3D game: `MainMenu`, `LevelFlow`, `SettingsScreen`, `Sound`.
- **Menus**: buttons, a level list, dropdowns, toggles and a slider, driven by mouse, keys or a gamepad. The settings change `GameSettings` and are saved on Back.
- **Sounds**: the pack's OGG effects converted to WAV in `Assets/Audio`; the originals stay in the pack.

## Assets

`Assets/ThirdParty/Kenney/kenney_new-platformer-pack-1.1` is the whole pack as Kenney ships it, license included: Kenney ( https://kenney.nl ), CC0.
