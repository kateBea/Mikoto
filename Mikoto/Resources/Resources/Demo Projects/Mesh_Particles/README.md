# Mesh Particles

Particles born on the surface of a mesh, still or animated, and effects whose values actors and scripts change.

Open `Scene/Mesh_Particles.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ) and orbit with the right mouse button. Every script is in `Assets/Scripts/CSharp`.

## Stations

1. **Surface or vertices**. The same box twice. *Mesh location* set to *Surface* spreads particles evenly over the area, so the long sides get more than the ends. Set to *Vertices*, they are born on the corners only.
2. **Surface normals**. *Initial velocity* in *Surface normal* mode sends particles straight away from where they were born: the sun's corona. The bunny's shell stands still; *Offset along normal* holds it 12 cm off the stone.
3. **Animated meshes**. The flames follow the runner's skin in its current pose. They are on an actor of their own whose *Mesh source* is the runner; with a source that has several meshes, the largest is used. The flames simulate on the GPU, the walker's wisps on the CPU.
4. **User parameters** ( `ElementSwitch.cs` ). Every bunny plays the same effect, which exposes *Rate*, *Size*, *Tint* and *Rise*. The three small ones have values of their own in the Inspector, without any script. Keys **1** to **4** make the big one fire, ice, poison or arcane light with `ParticleSystem.SetFloat`, `SetColor` and `SetVector`.
5. **Turned to dust** ( `VanishingStatue.cs` ). **G** starts a burst of 9,000 grains on the statue's surface and hides the statue under them; **G** again brings it back.

**Q** anywhere wraps you in an aura born on your own animated mesh ( `PlayerAura.cs` ); it only changes the effect's *Rate*.

## Making one

Add **Particle effect** to an actor with a mesh and edit it. In the *Particle spawn* stack, add *Mesh location* and remove *Shape location* ( the later of the two places the particle ). For flames that leave the surface, set *Initial velocity* to *Surface normal*. To emit from another actor, choose it as *Mesh source* in the Inspector, which also names the mesh it found.

## Assets

The sky is the Prefab Playground's. Particle textures are Kenney's Particle Pack from the Particle Museum demo, and `Arcane.wav`, `Reform.wav` and `Aura.wav` are Kenney's sound effects ( https://kenney.nl ), all CC0. The other sounds were generated for this demo.
