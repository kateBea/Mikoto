//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.


namespace Mikoto;

// The game framework's script objects, as Unreal has them:
// https://dev.epicgames.com/documentation/unreal-engine/gameplay-framework-in-unreal-engine
// The engine creates them on the game layer's actors ( Game.InstanceActor, Game.LevelActor ),
// never on a level's: they are behaviours with Unity's messages, so Awake is Unreal's Init or
// Initialize and OnDestroy its Shutdown or Deinitialize. They run before every level behaviour.

/// <summary>The game's own object, from Play start to stop, across every level ( Unreal's
/// UGameInstance ). Project Settings > Game classes names the project's class.</summary>
public abstract class GameInstance : Behaviour
{
    /// <summary>The Game Instance as T, or null when the project's class is another.</summary>
    public static T? Get<T>() where T : GameInstance => Game.InstanceActor?.GetComponent<T>();

    /// <summary>The game instance subsystem of type T, or null.</summary>
    public static T? GetSubsystem<T>() where T : GameInstanceSubsystem => Game.InstanceActor?.GetComponent<T>();
}

/// <summary>A service that lives as long as the Game Instance ( Unreal's
/// UGameInstanceSubsystem ): every class derived from it is created once, at Play start, with no
/// registration. Scores, saves and settings belong here.</summary>
public abstract class GameInstanceSubsystem : Behaviour
{
    /// <summary>The subsystem of type T, or null.</summary>
    public static T? Get<T>() where T : GameInstanceSubsystem => Game.InstanceActor?.GetComponent<T>();
}

/// <summary>The rules of a level ( Unreal's AGameMode ), created with each level: the scene's
/// own class ( Scene settings ), else the project's default.</summary>
public abstract class GameMode : Behaviour
{
    /// <summary>The level's GameMode as T, or null.</summary>
    public static T? Get<T>() where T : GameMode => Game.LevelActor?.GetComponent<T>();
}

/// <summary>The state of a level that its scripts share ( Unreal's AGameState ), created with
/// each level.</summary>
public abstract class GameState : Behaviour
{
    /// <summary>The level's GameState as T, or null.</summary>
    public static T? Get<T>() where T : GameState => Game.LevelActor?.GetComponent<T>();
}

/// <summary>A service of one level ( Unreal's UWorldSubsystem ): every class derived from it is
/// created with each level and destroyed with it.</summary>
public abstract class WorldSubsystem : Behaviour
{
    /// <summary>The level's subsystem of type T, or null.</summary>
    public static T? Get<T>() where T : WorldSubsystem => Game.LevelActor?.GetComponent<T>();
}
