# Scene Flow

Unreal's gameplay framework on Mikoto: a Game Instance that outlives every level, a GameMode and GameState per level, a sub-scene that streams in and out, fades between scenes and a loading scene.

The title scene opens first. Press Enter: the screen fades to the loading scene while Level 1 reads in the background, then to Level 1. Collect the coins and walk onto the green exit to reach Level 2; its exit returns to the title, which shows the totals of the run.

In Level 1 the orange pad streams the bonus room ( `Scene/Bonus_Room.mktscn` ) in beside the level, and out again.

## Stations

### Level 1

Five coins and a green exit. The total at the top comes from a GameInstanceSubsystem, so it goes on counting in the next level, while this level's GameMode and GameState end with it. The orange pad brings in the bonus room.

### Level 2

The same rules, made anew. Its exit goes back to the title.

## What runs where

- `FlowGame` is the Game Instance ( Project Settings > Game classes ). It starts with Play and ends with it.
- `ScoreSubsystem` is a GameInstanceSubsystem: created automatically, it keeps the coins and levels across every `SceneManager.LoadScene`.
- `LevelMode` ( the default GameMode ) and `LevelState` ( the default GameState ) are rebuilt with each level. `Goal` asks the GameMode to end the level; `Coin` counts in the GameState.
- `StreamSwitch` calls `SceneManager.LoadSceneAdditive` and `UnloadScene`; `TitleMenu` calls `SceneManager.LoadSceneWithLoadingScreen`; `LoadingScreen` shows `SceneManager.LoadingProgress`.
- During Play the Hierarchy shows the game layer under `Game`: `Game Instance`, `Level rules` and `Screen fade`.

WASD walks, Shift runs, Space jumps; hold the right mouse button to orbit.
