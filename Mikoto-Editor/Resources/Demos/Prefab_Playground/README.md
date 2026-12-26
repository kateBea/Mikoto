# Prefab Playground

One character saved as a prefab, and three copies of it in the scene.

Press Play and walk with WASD. **Tab** goes to the next character; the camera goes with you.

## Stations

### A prefab is a hierarchy

Select a green root in the Hierarchy and open it: a controller, a model and its skinned meshes, all ordinary actors. Each copy has IDs of its own and moves on its own; meshes and materials exist once.

### Create, save and spawn

Right-click any root and choose *Save hierarchy as prefab*. The file goes anywhere under `Assets`. Double-click it in the Content Browser, or drag it into the Scene, for another copy.

### Drive and inspect

One character listens to the keys at a time, and the camera belongs to it. **I** puts the feet on uneven ground or leaves them.

### Work with instances

*Prefab instance* in the Inspector names the file a copy came from. What you change on a copy stays in this scene. *Save hierarchy as prefab* over the same file changes it for new copies; *Unpack* cuts the tie and keeps every actor.

## Try it in the editor

1. Open `Assets/Prefabs` in the Content Browser and drag *Character_Controller* into the Scene.
2. Press Play: Tab now reaches the new one, too.
3. Change one copy in the Inspector. The others stay as they are.
