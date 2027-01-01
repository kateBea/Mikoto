# Scripting in Mikoto {#scripting}

Gameplay code in Mikoto is a **behaviour**: a class attached to an actor that the engine calls at set moments. You can write behaviours in **C#**, **Lua** or **C++**. All three languages share one API, and one actor can mix them. The model follows Unity's MonoBehaviour for the API and messages. Native C++ uses Unreal's reflection macros.

- **API reference:** generated from `Api/ScriptApi.yaml` at build time as `<build>/Generated/ScriptApi/ScriptingApi.md`. It lists every type, property and function in all three languages.
- **Demos:** Scripting Basic, Scripting Medium and Scripting Advanced (`Mikoto-Editor/Resources/Demos/Scripting_*`). Each shows every feature in the three languages side by side.

## Where scripts live

A project keeps its scripts under `Assets/Scripts`:

| Language | Folder | Built by | A class is |
|---|---|---|---|
| C# | `Assets/Scripts/CSharp` | `dotnet build` of `Mikoto.Scripts.csproj`, in the background | a `Behaviour` subclass |
| Lua | `Assets/Scripts/Lua` | nothing: loaded as is | a file returning a class table |
| C++ | `Assets/Scripts/Cpp` | CMake, in the background, as one module per project | an `MKT_CLASS` deriving from `mikoto::script::Behaviour` |

Script graphs (`.mkscriptgraph`) compile to Lua and run as Lua behaviours.

**Window > Compiler Status** shows the C# and C++ builds. Play waits while a language the scene uses is building, and refuses to start when that build failed.

**To add a behaviour:** use the Inspector's *Behaviours* section, or *Add Component > Scripting*. *Add Component* also adds whatever the class's `RequireComponent` names. You can also drop a script file onto an actor.

**To create a script:** right-click in the Content Browser and choose *Create > Script*. The menu writes a template in the chosen language.

## Messages

The engine calls these methods by name, in Unity's order:

| Message | When |
|---|---|
| `Awake` | once, when the behaviour is created, before any `Start` |
| `OnEnable` / `OnDisable` | when the behaviour or its actor becomes active / inactive |
| `Start` | once, before the behaviour's first `Update` |
| `FixedUpdate` | every physics step (`Time.FixedDeltaTime`) |
| `Update` | every frame |
| `LateUpdate` | every frame, after every `Update` (cameras go here) |
| `OnDestroy` | when the behaviour or its actor is destroyed |
| `OnCollisionEnter` / `Stay` / `Exit` | while touching another collider |
| `OnTriggerEnter` / `Stay` / `Exit` | while overlapping a trigger collider |
| `OnControllerColliderHit` | every frame, for each thing the actor's character controller touches |
| `OnJointBreak` | a joint of the actor needed more force than its `BreakForce` |
| `OnBreak` | pieces came off the actor's `Destructible`, or a hard hit marked it |
| `OnMouseEnter` / `Over` / `Exit` | the pointer comes onto, stays on or leaves a collider of the actor |
| `OnMouseDown` / `Drag` / `Up` | the left button goes down on a collider of the actor, is held, is released |
| `OnBecameVisible` / `OnBecameInvisible` | the actor's meshes come into the main camera's view or leave it |
| `OnTransformParentChanged` / `OnTransformChildrenChanged` | the actor gets another parent, or gains or loses children |
| `OnAudioFinished` / `OnVideoFinished` | the actor's sound or video played to its end |
| `OnParticleSystemStopped` | the last particle of the actor's particle system is gone |
| `OnSceneLoaded` | a level or sub-scene finished loading |
| `OnApplicationFocus` / `Pause` / `Quit` | the game gains or loses the focus, is minimized or restored, or ends |

A message no behaviour implements costs nothing: the engine doesn't look for it. The Scripting Events demo shows each of them.

**Execution order.** Behaviours run in class order: a lower `ExecutionOrder` runs first, and the default is 0. The project table in *Preferences > Project > Script execution order* overrides the order a class declares.

## The same class in three languages

```csharp
using Mikoto;

[RequireComponent(typeof(Renderer))]
public sealed class Spinner : Behaviour
{
    [Tooltip("Degrees per second.")]
    [Range(0f, 360f)]
    public float Speed = 90.0f;

    private void Update() => Transform.Rotate(new Vector3(0.0f, Speed * Time.DeltaTime, 0.0f));
}
```

```lua
local Spinner = {
    RequireComponent = { "Renderer" },
    Properties = {
        Speed = { Default = 90.0, Range = { 0, 360 }, Tooltip = "Degrees per second." },
    },
}

function Spinner:Update()
    self.Transform:Rotate( Vector3( 0, self.Speed * Time.DeltaTime, 0 ) )
end

return Spinner
```

```cpp
#include <MikotoScript.hh>

MKT_CLASS( RequireComponent = ( "Renderer" ) )
class Spinner final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Update() -> void override {
        GetTransform().Rotate( mikoto::script::Vector3{ 0.0f, Speed * mikoto::script::Time::GetDeltaTime(), 0.0f } );
    }

    MKT_PROPERTY( Tooltip = "Degrees per second.", Range = ( 0, 360 ) )
    float Speed{ 90.0f };
};
```

In C++, each property `X` has a getter `GetX()` and a setter `SetX( value )`. Component lookups return `std::optional`. `MikotoMath.hh` adds vector and colour operators, plus `Mathf`, `Dot`, `Cross`, `Lerp` and `Slerp`.

## Fields and the Inspector

Saved fields show in the Inspector. You can edit them during Play, and the running behaviour takes the new value at once.

| What | C# | Lua | C++ |
|---|---|---|---|
| saved field | public field, or `[SerializeField]` private | an entry of `Properties` | `MKT_PROPERTY()` member |
| group heading | `[Header("...")]` | `Header = "..."` | `Header = "..."` (or `Category`) |
| hover text | `[Tooltip("...")]` | `Tooltip = "..."` | `Tooltip = "..."` |
| slider | `[Range(a, b)]` | `Range = { a, b }` | `Range = ( a, b )` |
| lower bound | `[Min(a)]` | `Min = a` | `ClampMin = a` |
| text box | `[Multiline(n)]` | `Lines = n` | `Multiline = n` |
| hidden | `[HideInInspector]` | `Hidden = true` | `HideInInspector` |
| order in Lua | — | `Order = n` (tables have no order) | — |

**Field types:**
- values: bool, int, float, string, Vector2/3/4, Quaternion and Color;
- enums: C# enums, Lua `Type = "Enum", Values = { ... }`, and C++ `MKT_ENUM()` enums;
- references: an actor, an engine component (`Light`, `Rigidbody`, …), a behaviour, or a project file (`Texture`, `Material`, `Model`, `Prefab`, `SceneAsset`, `AudioClip`, `VideoClip`; a shader is a `ComputeShader` or `ShaderMaterial` in C# and a `ShaderFile` in C++);
- scriptable assets;
- lists of any of these.

**Class options:**

| | C# | Lua | C++ |
|---|---|---|---|
| execution order | `[ExecutionOrder(n)]` | `ExecutionOrder = n` | `ExecutionOrder = n` |
| needs a component | `[RequireComponent(typeof(T))]` | `RequireComponent = { "T" }` | `RequireComponent = ( "T" )` |
| one per actor | `[DisallowMultipleComponent]` | `DisallowMultiple = true` | `DisallowMultiple` |
| runs in the editor | `[ExecuteInEditMode]` | `ExecuteInEditMode = true` | `ExecuteInEditMode` |
| Add Component path | `[AddComponentMenu("...")]` | `Menu = "..."` | `Menu = "..."` |

## Other behaviours

Behaviours find each other on an actor as they find components:
- C#: `GetComponent<Spinner>()`;
- Lua: `actor:GetBehaviour( "Spinner" )`;
- C++: `GetBehaviour<Spinner>( actor )`.

Each lookup finds behaviours of its own language only. Across languages, behaviours talk through the scene: components, active actors, triggers or text.

## Adding and removing components

Scripts can give an actor engine components at runtime, with the values the Add Component menu starts with:

| | C# | Lua | C++ |
|---|---|---|---|
| add | `actor.AddComponent<Light>()` | `actor:AddComponent( "Light" )` | `actor.AddComponent<Light>()` |
| remove | `actor.RemoveComponent<Light>()` | `actor:RemoveComponent( "Light" )` | `actor.RemoveComponent<Light>()` |

AddComponent returns the component, or the one the actor already has. It returns null ( nil, nothing ) for Transform, every actor's; for Collider and Renderer, which stand for several components; and for a physics component the scene's physics engine cannot simulate.

**Behaviours while the game runs.** In C#, `actor.AddComponent<Spinner>()` adds a behaviour and returns it, with its Awake and OnEnable run; in C++ `AddBehaviour<Spinner>( actor )` does. In any language, `actor.AddBehaviour( "Spinner" )` adds a behaviour of any language by its class name ( Lua: the file's name ).

**Behaviours of another language.** `HasBehaviour`, `SetBehaviourEnabled`, and `GetBehaviourFloat`, `Bool`, `String` with their setters reach a behaviour's saved fields by class and field name: `actor.SetBehaviourFloat( "Counter", "PerSecond", 2 )`.

## Tags and layers

Each actor has a tag and a layer, picked in the Inspector under its name. Project Settings > Tags and layers lists the project's tags and names its 32 layers. Layer 0 is Default; layer 1 is Ignore Raycast, which physics queries skip unless their mask asks for it.

| | C# | Lua | C++ |
|---|---|---|---|
| compare | `actor.CompareTag("Player")` | `actor:CompareTag( "Player" )` | `actor.CompareTag( "Player" )` |
| find | `Actor.FindWithTag("Player")` | `Actor.FindWithTag( "Player" )` | `Actor::FindWithTag( "Player" )` |
| mask | `LayerMask.GetMask("Ground, Water")` | `LayerMask.GetMask( "Ground, Water" )` | `LayerMask::GetMask( "Ground, Water" )` |
| query | `Physics.Raycast(origin, dir, out hit, 50, mask)` | `Physics.Raycast( origin, dir, 50, mask )` | `Physics::Raycast( origin, dir, hit, 50.0f, mask )` |

A mask has bit n set for layer n, so masks combine with `|`. `Actor.FindActorsWithTag` returns every actor with a tag, and `LayerMask.NameToLayer` and `LayerToName` convert between numbers and names. Setting `Tag` to a tag the project lacks is an error.

## Drawing while testing

`Debug.DrawLine`, `DrawRay`, `DrawBox` and `DrawSphere` draw lines in the scene, depth tested, in the editor only; a built game skips them. Each takes a colour and a duration in seconds of gameplay time. With no duration a line lasts its frame, so draw it every frame to keep it:

```csharp
if (Physics.Raycast(Transform.Position, Transform.Forward, out var hit, 20))
{
    Debug.DrawLine(Transform.Position, hit.Point, Color.Red);
}
```

## Waiting: coroutines and async

| | C# | Lua | C++ |
|---|---|---|---|
| start | `StartCoroutine(Routine())`, `IEnumerator Routine()` | `self:StartCoroutine( function() ... end )` | `StartCoroutine( *this, Routine() )`, `auto Routine() -> Coroutine` |
| wait | `yield return new WaitForSeconds(1)` | `coroutine.yield( WaitForSeconds( 1 ) )` | `co_await WaitForSeconds{ 1.0f }` |
| stop | `StopCoroutine(handle)` | `self:StopCoroutine( handle )` | `StopCoroutine( handle )` |
| async | `await Awaitable.WaitForSecondsAsync(1)` | — | — |

The waits are `WaitForSeconds`, `WaitForSecondsRealtime`, `WaitForFixedUpdate`, `WaitForEndOfFrame`, `WaitUntil` and `WaitWhile`. Scaled waits follow `Time.TimeScale`. Coroutines stop when their behaviour is destroyed.

## Scriptable assets

A scriptable asset is data in a `.mktasset` file of its own, like Unity's ScriptableObject. Every field that names the same file shares one copy.

| | C# | Lua | C++ |
|---|---|---|---|
| declare | `[CreateAssetMenu(MenuName = "...", FileName = "...")] class X : ScriptableAsset` | `Kind = "ScriptableAsset", Menu = "...", FileName = "..."` | `MKT_CLASS( Menu = "...", FileName = "..." ) class X : public mikoto::script::ScriptableAsset` |
| refer to one | `public X? Data;` | `Data = { Type = "ScriptableAsset", Of = "X" }` | `MKT_PROPERTY() const X *Data{};` |

- **To create one:** right-click in the Content Browser and choose *Create > Scriptable asset*.
- **To edit one:** double-click the file.

## Scenes and the game framework

Mikoto follows Unreal's game framework. A game plays in one world from Play to Stop.

**What lives where:**
- **The game layer** outlives every level. It holds the project's **GameInstance** ( Project Settings > Game classes ) and every **GameInstanceSubsystem** class.
- **Each level** gets its own **GameMode**, **GameState** and every **WorldSubsystem** class. A level uses the scene's own GameMode and GameState ( set in Project Settings > Game classes > This scene ), or the project's defaults.
- These objects are script classes of their own kinds, and the engine creates them:
  - in C#, derive from `GameInstance`, `GameInstanceSubsystem`, `GameMode`, `GameState` or `WorldSubsystem`;
  - in Lua, set `Kind = "GameMode"` and so on;
  - in C++, derive from `mikoto::script::GameMode` and so on.
- Their `Awake` is Unreal's Init, and their `OnDestroy` is Shutdown.

**Finding them.**
- C#: `GameInstance.GetSubsystem<T>()` or `GameMode.Get<T>()`.
- Lua: `Game.InstanceActor:GetBehaviour( "Name" )`.
- C++: `GetSubsystem<T>()` or `GetLevelObject<T>()`.

**Changing scenes.**
- `SceneManager.LoadScene( path, fadeSeconds )` opens another level. `LoadSceneWithLoadingScreen` shows a loading scene in between.
- `LoadSceneAdditive` and `UnloadScene` stream sub-scenes in and out.
- `FadeOut`, `FadeIn`, `LoadingProgress`, `IsSceneLoaded` and `ActiveScene` complete the set.
- Two scenes loaded together need different actor ids. The editor's ids are random, so this holds for scenes it saved.

There is no DontDestroyOnLoad. Whatever must persist belongs in the Game Instance or a subsystem.

## The mouse, the cursor and the gamepad

`Input.MouseViewportPosition` says where the mouse is in the picture, and a camera turns that into a line in the world:

```luau
local ray = camera:ViewportPointToRay( Input.MouseViewportPosition )
local isHit, hit = Physics.Raycast( ray.Origin, ray.Direction, 100 )

if isHit then
    self.Transform:LookAt( Vector3( hit.Point.X, self.Transform.Position.Y, hit.Point.Z ) )
end
```

- `camera:WorldToViewportPoint( position )` goes the other way, for a name over a character's head. Its `Z` is how far ahead the place is, and negative behind the camera.
- `camera.IsOrthographic` and `camera.OrthographicHeight` belong to flat games: a smaller height brings the camera closer. Both functions work with either kind of camera.
- `Cursor.Visible` hides the cursor for one of your own. `Cursor.LockState` keeps it inside the game ( `Confined` ), or in its middle for looking around ( `Locked`, with `Input.MouseDelta` ).
- In the editor both take effect while the game view has the keyboard. *Escape* gives the cursor back until the next click into the picture.
- `Input.Rumble( gamepad, low, high, seconds )` shakes a gamepad.

## Sprites and pixel art

A sprite sheet is one file with many sprites and their animations. Mikoto reads four kinds:

- **Any picture**, cut in the editor: right-click it in the Content Browser and pick *Cut into sprites...*. This writes a `.sprites` file beside it.
- **Drawings of Aseprite** ( `.aseprite`, `.ase` ), as they are. Their tags are the animations, each picture shows for its own time, and the text in a cel's *User Data* is an event. A drawing that is saved again changes in the running editor.
- **TexturePacker's** `.xml` files, and a picture alone as one sprite.

```luau
function Samurai:Attack()
    self.Sprite:Play( "slash" )
end

function Samurai:OnAnimationEvent( name )
    if name == "hit" then
        self:Strike()
    end
end
```

- An animation without a loop ends at its last picture, and `IsPlaying` is false then. `Play` with the same name starts it again.
- `camera.PixelArt` draws the world in large pixels that all have the same size, `camera.PictureHeight` of them from top to bottom. The camera and the sprites move in whole pixels then, so that nothing shimmers. The interface stays sharp.

### Tile maps

`Tilemap.SetTile( x, y, symbol )` puts a tile of the map's legend into a cell, and a space empties it. Tiles with edges choose the one that fits their neighbors by themselves, so a script can let a pond grow or a wall fall with nothing but `SetTile`. Mixed tiles look the same in the same cell each time the game runs.

### Light on sprites

Switch on *Lit* on a sprite or tile map ( `IsLit` in scripts ), and it belongs to the same world as everything else: lamps, the sun, shadows and fog reach it, and it throws shadows itself. A picture beside the sheet with `_n` behind its name, such as `walls_n.png`, is its normal map.

- **Standing sprites** in a tilted view need nothing else.
- **Flat games**, seen straight from the front: *Add > Light > 2D light* is a lamp a little in front of the picture. The closer it is, the more a normal map shows. Turn the sky's light down for dark places.
- **Walls that stop light:** add a *Shadow caster 2D* to the tile map, sprite or 2D collider. It stops light behind its solid cells, its visible part or its shape, and stays lit itself.
- **A hit:** `sprite.Flash = Color( 1, 1, 1, 1 )` shows the sprite in white until you set it back to `Color( 0, 0, 0, 0 )`.

## Finding the way

Add a *Navigation surface* to any actor of the scene, and a *Navigation agent* to everybody who should walk by themselves. The surface is where can be walked. It is made from the colliders and terrains of the scene in the background, follows every change by itself, and is kept in a folder beside the scene. Switch on *Show navigation* in the Scene view's overlay settings to see it.

```lua
local Demon = {}

function Demon:Start()
    self.Agent = self.Actor:GetComponent( "NavigationAgent" )
    self.Agent.Speed = 3.5
    self.Agent.StoppingDistance = 1.2
    self.Player = Actor.FindWithTag( "Player" )
end

function Demon:Update()
    self.Agent:MoveTo( self.Player.Transform.Position )

    if self.Agent.HasArrived then
        -- close enough to hit
    end
end

return Demon
```

- **Who moves the actor:** its character controller, so that walls hold it and gravity pulls it. Without one the agent moves a dynamic rigid body, and without that the actor itself. `agent.Velocity` tells a walking animation how fast.
- **Others:** agents walk around each other. A group that is sent to one place stands around it, and everybody counts as arrived.
- **Doors and broken walls:** once something that stood in the way has come to rest somewhere else, the tiles around it are made again, and everybody looks for another way.
- **What counts:** static and kinematic colliders on the layers of the surface. Dynamic bodies, and whoever has an agent, a character controller or a vehicle, do not. Give a player who is a kinematic body a layer of its own and switch it off in the surface.
- **2D scenes:** the drawn tiles of the tile maps are the ground, seen from above. Solid tiles of a map with a tile map collider and all other 2D colliders stand in the way. Without a tile map, set the area of the surface to *Box*.
- **Large and small ones:** a surface is made for one size. For a giant, add a second surface with a larger radius; each agent takes the one that fits it best.
- **World partition:** in the editor, load all of the world and press *Build again*. While playing, only what changes near something is made again.

Without an agent, a script can ask for itself:

| | C# | Lua | C++ |
|---|---|---|---|
| a way | `Navigation.FindPath(from, to)` | `Navigation.FindPath( from, to )` | `Navigation::FindPath( from, to )` |
| the nearest place | `Navigation.FindNearest(position, out var place)` | `local found, place = Navigation.FindNearest( position )` | `Navigation::FindNearest( position, place )` |
| somewhere near | `Navigation.FindRandomPoint(center, 8, out var place)` | `local found, place = Navigation.FindRandomPoint( center, 8 )` | `Navigation::FindRandomPoint( center, 8, place )` |

A way is a list of its corners, both ends included. It is empty if there is none.

## Faces: expressions, blinking and talking

Models of characters often bring *morph targets*, also called blend shapes: other shapes of a mesh, such as closed eyes or a smile. Mikoto reads them from glTF and FBX files. A model with some gets a **Morph targets** component when it is placed, with a slider for each; one name moves every part of the face that has it. A scene made earlier needs the component added by hand.

```lua
function Hero:OnHit()
    self.Face = self.Actor:GetComponent( "MorphTargets" )
    self.Face:SetWeight( "Angry", 1.0 )
end

function Hero:Calm()
    self.Face:ResetWeight( "Angry" )
end
```

- `Animator` has `SetMorph` and `GetMorph` for the same, so a script that holds the animator needs nothing else.
- A name that no mesh has is an error. `Has` tells before.
- **Clips** move faces along: files bring their own curves, and in the *Clips* panel **Add morph target** makes one. Where a script and a clip ask for the same target, the larger value counts.
- **Blinking** closes the eyes now and then while the game runs. It finds the right target by its name, also by the Japanese ones of MMD models.
- **Lip sync** opens the mouth as loud as an *Audio Source* speaks, however far away the listener is.
- In the *Sequencer* an actor with a face has **Add > Morph target**.

## Saved games

A save is a file in the player's own folder, one for each slot. The editor keeps its saves apart from those of the built game.

| | C# | Lua | C++ |
|---|---|---|---|
| save | `SaveGame.Write("slot1", data)` | `SaveGame.Write( "slot1", { Level = 7 } )` | `SaveGame::WriteText( "slot1", text )` |
| load | `SaveGame.Read<Data>("slot1")` | `SaveGame.Read( "slot1" )` | `SaveGame::ReadText( "slot1" )` |
| all slots | `SaveGame.List()` | `SaveGame.List()` | `SaveGame::GetSlots()`, one per line |

- **What can be saved:** numbers, texts, yes and no, vectors, quaternions, colors, and lists and tables of them; in C# also classes and structs with such public fields and properties. C++ writes its own text, for instance with `json::Value`.
- **What can't:** actors and components, because they are other ones the next time the game runs. Save what they are instead, such as a name and a position. Trying it is an error that says where in the data it is.
- **Loading** gives `nil` ( `null` in C# ) without a save.
- **A crash** while saving leaves the old save, because the new file only takes its place at the end.
- **For a menu:** `GetTime` is when a slot was written. `TakePicture` takes a small picture of the next frame, and `canvas:SetPicture( "Slot1", SaveGame.GetPicture( "slot1" ) )` shows it in an Image element. Take it before the menu covers the game.

## Playing together

One machine decides what happens: the *server*, or a *host* that also plays. A game that is played alone is its own
server, so the same scripts run with and without others.

```csharp
public sealed class Door : Behaviour
{
    // What the server has here, everybody has. Each machine hears of the change.
    [Replicated(OnChanged = nameof(OnMoved))]
    public bool IsOpen;

    // Runs on the server. Without RequiresOwner = false only the player who owns the actor may call it.
    [ServerCall(RequiresOwner = false)]
    public void Use()
    {
        Actor? player = Network.FindPlayerActor(Network.Caller);

        if (player is not null && (player.Transform!.Position - Transform.Position).Magnitude < 3f)
        {
            IsOpen = !IsOpen;
            CallClients(nameof(Creak));
        }
    }

    // Runs for every player who has the actor.
    [ClientCall(Unreliable = true)]
    private void Creak() => GetComponent<AudioSource>()!.Play();

    private void OnMoved(bool before) => GetComponent<Animator>()!.SetBool("Open", IsOpen);
}
```

- The actor needs a **Network actor** component. Its position, scale, animator parameters and whether it is active travel
  by themselves; the Inspector chooses component properties, and `[Replicated]` marks fields of scripts.
- On a client such an actor of the scene sleeps until the server has sent it, so another actor's `Start` may come before
  its `Awake`. What the rest of the scene builds on belongs on an actor without the component.
- `Network.Host`, `Network.Connect` and `Network.SearchGames` start and find games. The server gives a player an actor in
  `OnPlayerReady(int player)` by setting its `NetworkActor.Owner`. Only prefabs and actors of the scene can travel.
- A character that shouldn't wait for the server is a `PredictedBehaviour<TInput>`: `ReadInput` says what the player wants,
  and `Simulate` makes one step of it, on the player's machine at once and on the server when the input is there. Fields that
  carry over from step to step are `[Replicated(Predicted = true)]`. With a CharacterController, `Simulate` doesn't read
  `Transform.Position`: the controller has moved further by then. It may set the rotation, from a field that carries over.
- `Network.Raycast` is for shots: the server puts everybody else back to where the shooting player saw them.
- Nothing a player sends is believed. A `ServerCall` checks what it is told, such as how far away the player stands.

In Lua the calls are the tables `ServerCalls` and `ClientCalls`, and a property has `Replicated = true`; a behaviour with
`ReadInput` and `Simulate` is predicted. In C++ they are `MKT_FUNCTION( ServerCall )`, `MKT_PROPERTY( Replicated )` and
`mikoto::PredictedBehaviour<Input>`.

The button beside Play runs the game for up to four players in the editor. They are one program, so static fields are
shared between them: what belongs to one game stays in fields of a behaviour. The demo *Arena* has all of this.

## Your own shaders

A `.slang` file in the project is a shader of its own, compiled when something first uses it and again whenever it is saved.
*Create > Shader* in the Content Browser makes one that already runs. Double-click it for the *Shaders* panel, with its
parameters, its errors and a preview.

```slang
#include "Mikoto.slang"

struct Bird {
    float3 position;
    float3 velocity;
};

struct Flock {
    RWBuffer<Bird> birds;
    float deltaTime;
    [Range( 0, 10 )] float speed = 4;
};
MKT_SHADER_PARAMETERS( Flock, flock );

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void Fly( uint3 id : SV_DispatchThreadID ) {
    Bird bird = flock.birds[id.x];
    bird.position += bird.velocity * flock.speed * flock.deltaTime;
    flock.birds[id.x] = bird;
}
```

`Mikoto.slang` brings the parameter types ( `Buffer<T>`, `RWBuffer<T>`, `Texture`, `RWTexture`, `RayScene` ) and what a shader
asks the engine: `GetTime`, `ToScreen`, `SampleDepth`, `SampleNormal` and others. `[Range( a, b )]` and `[Color]` are for the
editor, and an initializer is the value when nobody sets one.

```csharp
public sealed class Birds : Behaviour
{
    public ComputeShader Simulation = null!;   // files, chosen in the Inspector
    public ShaderMaterial Look = null!;

    private GraphicsBuffer<Bird> _birds = null!;

    private void Start() => _birds = new GraphicsBuffer<Bird>(10_000);

    private void Update()
    {
        Simulation.Set("birds", _birds);
        Simulation.Set("deltaTime", Time.DeltaTime);
        Simulation.Dispatch("Fly", 10_000);              // threads, not groups

        Look.Set("birds", _birds);
        Graphics.DrawProcedural(Look, vertices: 3, instances: 10_000);
    }

    private void OnDestroy() => _birds.Dispose();
}
```

- **Calls run in order.** Each dispatch sees what the ones before it wrote, and everything is drawn after all of them.
- **Buffers and textures** stay until `Dispose`. When Play ends the rest goes, and the Console says how many were forgotten.
  `ReadAsync` brings a buffer back a few frames later, without a wait.
- **What is drawn** ( `DrawProcedural`, `DrawMesh` ) comes after the scene and is hidden behind nearer things. It writes light
  before tone mapping, where 1 is about white paper in daylight. It casts no shadow and is in no reflection.
- **A screen effect** needs no script: a struct that implements `IScreenEffect`, chosen in a post-process material whose
  category is *Custom*.
- **A pass of your own** is a `RenderPass`: `Register` declares textures and tasks with everything they read and write, and
  `View.Main.AddPass( pass, ViewStage.AfterToneMapping )` puts it into the frame. In C++ it is `AddRenderPass( *this, pass, stage )`.
  Only passes can trace rays, with `view.Scene`.
- **A mistake** never stops the game. A shader that doesn't compile goes on as it was before; a call that doesn't fit is left
  out, and the Console says why, once.

In Lua, `ComputeShader.Load( "Assets/Shaders/Flock.slang" )`, `SetNumber`, `SetVector`, `SetBuffer` and `Dispatch` do the same;
the data of a buffer is a `buffer`, or a table of numbers. Passes are for C# and C++. In C++ a field is a `ShaderFile`, and
`ComputeShader::Load( file.mPath )` makes the shader.

On Direct3D 11 and OpenGL, a project's shaders draw: screen effects, `DrawProcedural` and `DrawMesh`, with numbers, up to eight
textures and buffers that scripts fill. Compute shaders, render textures and passes need Vulkan or Direct3D 12;
`Graphics.SupportsCompute` tells. Effects get no surface directions there. The demo *Shader Lab* has all of this.

## Hot reload

You can save a script during Play:
- **Lua** reloads at once. The editor also checks the project's Lua scripts, for syntax and types, and reports in Compiler Status.
- **C# and C++** rebuild in the background, then swap in.

Running behaviours are re-created with their fields kept.

## Lua

Mikoto's Lua is [Luau](https://luau.org): Lua 5.1 with types, string interpolation, `+=`, `continue` and `if a then b else c` as a value. Scripts end in `.lua` or `.luau`.

- **`Vector3` is a value**, like a number: it makes no garbage, and it can't be changed in place. Write `v = Vector3( v.X, 2, v.Z )`, not `v.Y = 2`. `==` compares it exactly.
- **A whole-number field says so.** `Count = { Default = 3 }` is a Float; `Count = { Type = "Int", Default = 3 }` is an Int.
- **Every script has globals of its own.** What scripts share goes in the table `Shared`, or in a behaviour they find.
- **No `require`.** Get other behaviours with `actor:GetBehaviour( "Name" )`.
- **Not in Luau:** the operators `& | ~ << >>` ( use `bit32` ), `goto`, integers as a type of their own ( every number is a double ), and the libraries `io` and `package`.

**Types** are optional. The engine's API is known to the checker, so a misspelled property shows in Compiler Status even in a script without a type. `--!strict` on the first line checks everything, `--!nocheck` nothing:

```lua
--!strict
local Turret = {
    Properties = {
        Target = { Type = "Actor" },
        Range = { Default = 6 },
    },
}

type Turret = typeof( Turret ) & Behaviour & { Target: Actor?, Range: number }

function Turret.Update( self: Turret )
    if self.Target then
        self.Transform:LookAt( self.Target.Transform.Position )
    end
end

return Turret
```

A type error does not stop a script from running; a syntax error does.

**Endless loops** end by themselves: a call into a script that runs for over two seconds is stopped with an error that names the line, and the game goes on. `lua_time_limit` in `app-config.toml` changes the time. Built games have no limit.

**Native code.** A script that starts with `--!native` is compiled to machine code when it loads. That helps loops that do maths ( a simulation, procedural geometry ), often several times over. It does nothing for calls into the engine. Say what the types are ( `position: Vector3` ), as the compiler then needs no checks. Compiler Status says whether a script runs as native code, and why not.

**Visual Studio Code.** Install the extension Luau Language Server ( JohnnyMorganz.luau-lsp ). The editor writes the engine's types to `Scripts/Lua/mikoto.d.luau` in the project's cache folder. In the workspace settings:

```json
{
  "luau-lsp.platform.type": "standard",
  "luau-lsp.types.definitionFiles": { "@mikoto": "Assets/.cache/Scripts/Lua/mikoto.d.luau" },
  "files.associations": { "*.lua": "luau" }
}
```

The demo Lua Lab shows all of this.

### Debugging Lua

Open a script in the editor and click beside a line: a red dot is a breakpoint. When the game comes to that line during Play, everything stands still, the workspace *Script* comes up, and the *Debugger* panel shows the variables, which functions called this one, and the project's breakpoints. Behind the lines above is what they set.

| Key | What it does |
| --- | --- |
| F5 | goes on to the next breakpoint |
| F10 | runs the line, with everything it calls |
| F11 | goes into the function that the line calls |
| Shift+F11 | runs the rest of the function and stops where it was called |
| Shift+F5 | ends the game, as always |

While the panel is open, an error that no `pcall` catches stops the game where it happens, with the variables of that moment. *Stop at errors* turns that off. *Pause* stops at the next line that any script runs.

- The editor goes on working while a script stands still: you can look around in the scene, select actors and read other scripts. The world itself waits, physics and animation included.
- A breakpoint at a line without code stops at the next one that has some. It is pale until the game has loaded the script.
- A `local` that never changes and holds a number, text or `true` is no variable for the compiler. It puts the value where the name is, so it isn't in the list.
- Breakpoints are kept in `Breakpoints.json` in the project's work folder, not in the scripts.
- `--!native` scripts run without machine code while there are breakpoints or the panel is open, so they are slower then. Built games have no debugger.

**From Visual Studio Code.** Turn on *Preferences > Script editor > Debug from other editors*. Then the editor speaks the [Debug Adapter Protocol](https://microsoft.github.io/debug-adapter-protocol/) at port 4712, which only programs on the same computer can reach. Visual Studio Code needs a small extension for it, which is beside the editor in `Resources/Scripting/VSCode`: run the command *Developer: Install Extension from Location...* and choose that folder. Start Play, then the debugger in Visual Studio Code with F5, or the other way round. With a `launch.json` you can name another port:

```json
{
  "version": "0.2.0",
  "configurations": [
    { "type": "mikoto", "request": "attach", "name": "Mikoto editor", "port": 4712 }
  ]
}
```

Other editors with the protocol, such as Neovim with nvim-dap, connect to the port with the request `attach`.

## C#

**Debugging.** Start the game with Play, then attach a debugger for .NET to the process `MikotoEditor`: in Visual Studio with *Debug > Attach to Process* and the code type *Managed (.NET Core)*, in Rider with *Run > Attach to Process*. Scripts are loaded with their `.pdb`, so breakpoints in `.cs` files hit. The whole editor stands still then, as the debugger stops the process. After a rebuild during Play, the breakpoints go to the new build.

## Native modules

The editor writes the C++ module's `CMakeLists.txt` into the project cache. Before compiling, MikotoHeaderTool reads the `MKT_` markers in the headers, the way Unreal Header Tool does. It writes each class's description and registers the class. Keep reflected classes in headers (`.hh`, `.h`, `.hpp`) and their code in `.cpp` or `.cc` files.

**Debugging.** Start the editor from Visual Studio, or attach to it, and set breakpoints in your `.cpp` files. You can save and rebuild while the debugger is attached: the editor runs a copy of the module with its own `.pdb`, so the build can write the originals.
