# Scripting Events

The messages scripts get about what happens around them, a station for each group.

Open `Scene/Scripting_Events.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ), orbit with the right mouse button and click things with the left one. The list at the top left shows the messages as they come.

## Stations

### Pointer

`OnMouseEnter`, `OnMouseExit`, `OnMouseDown`, `OnMouseDrag`, `OnMouseUp`. Point at the blocks, press one, and drag to turn it.

### In view

`OnBecameVisible`, `OnBecameInvisible`. Look away from the statue and back.

### Pushing

OnControllerColliderHit comes for everything your character touches. Walk into the crates.

### Breaking joint

`OnJointBreak`. Each click on the weight adds 15 kg until the rope breaks; a new one holds it after a few seconds.

### Finished playing

`OnAudioFinished`, `OnParticleSystemStopped`. Click a bell: each starts the next. The burst starts again elsewhere once its last particle is gone. ( `OnVideoFinished` works the same for a video. )

### Hierarchy

`OnTransformParentChanged`, `OnTransformChildrenChanged`. Click an orb to attach it to the turning basket, and again to let it go.

### Other languages

C# reads and changes the fields of a Lua behaviour, and gives the cube a C# and a Lua behaviour while the game runs. Click the console.

### Layers that collide

Click the console: the balls' layer and the gate's stop colliding, so the balls fall through.

The application's own messages show in the list too: click another window for `OnApplicationFocus`, minimize the built game for `OnApplicationPause`. `OnApplicationQuit` writes to the Console when Play ends.

## Notes

- A behaviour gets a message by having a method with its name; what no behaviour listens to costs nothing.
- The mouse messages go to the actor whose collider is first under the pointer. Triggers and the Ignore Raycast layer don't count.
- Which layers collide is a table in Preferences > Assets > Tags and layers. `Physics.IgnoreLayerCollision` changes it for the running game only.
- `BreakForce` is on every joint in the Inspector; 0 never breaks.

## Scripts

`Assets/Scripts/CSharp` has one class per station ( `PointerBlock`, `ShyStatue`, `PushCrates`, `OverloadedRope`, `BellRelay`, `PuffLoop`, `Basket`, `BasketOrb`, `LanguageBridge`, `LayerGate` ), the list ( `EventLog` ) and the shared player. `Assets/Scripts/Lua` has `Counter` and `Bobbing` for station 7.
