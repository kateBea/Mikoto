# Reflection Probes

Reflection probes for indoor and local reflections: box and sphere probes, parallax correction, blending between probes, realtime and scripted refresh.

Open `Scene/Reflection_Probes.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ) and orbit with the right mouse button. The probes capture when the scene loads, so the reflections appear after a few frames.

## Stations

1. **A box probe.** A closed room with red and blue walls, a light strip and a near-mirror floor. Its probe is a box over the room ( *Shape: Box* ). The floor, the chrome sphere and the lacquered block reflect the room, not the sky. *Parallax correction* projects each reflected ray onto the probe's proxy box, so the reflections stay on the walls as you walk. Select the probe to see its volumes in the viewport: blue is the influence ( where surfaces use it ), white the proxy ( the shape it projects onto ), the cross the capture point.
2. **No probe.** The same room without one: every reflection falls back to the sky, which glows on the floor indoors. Indoor reflections need indoor captures.
3. **Parallax correction off.** The first room again with *Parallax correction* off: the cube is treated as infinitely far, like the sky, so the reflections slide as you move and don't meet the walls. That suits large outdoor probes.
4. **Realtime, every frame.** A sphere probe ( *Mode: Realtime*, *Refresh: Every frame*, *Time slicing: No time slicing* ) captures all six faces every frame, so the chrome sphere follows the spinning totem without lag. Each face renders the scene once more, six a frame here, so realtime probes are best kept few and small ( 128 here ). Switch *Time slicing* to compare: *Individual faces* captures a face per frame and updates the reflection after all six ( the cheapest, about six frames behind ); *Refilter each face* also captures a face per frame but updates the reflection every frame.
5. **Realtime, via scripting.** *Refresh: Via scripting*: the probe captures only when a script asks. `ProbeRefresher.cs` moves the block every three seconds and then calls `ReflectionProbe.RenderProbe()`. Between moves the reflection holds still and costs nothing.
6. **Roughness.** One 512 probe over five steel spheres from mirror to rough. Each mip of the probe's cube is prefiltered for a roughness, as the sky's is, so rougher spheres read blurrier mips.
7. **Blending.** A wide courtyard box probe ( priority 0, no parallax correction ) covers the yard, with the chrome sphere and puddle in it, up to the rooms' front walls. The room probes have priority 1: inside a room its probe wins, and around each doorway it fades into the courtyard's over its *Blend distance*. Room 2 is outside every probe, which is why it sees the sky.

## Static actors

The *Static* box right of an actor's name ( Unity's Static flag ) says it doesn't move at runtime. Baked probes capture only static actors: the walls, floors, posts and signs here are static, while the spheres, blocks and the player are not, so they leave no ghost in the room probes ( an object inside a probe would otherwise be box-projected onto the floor as a smeared copy ). Realtime probes capture everything, which is how the totem and the scripted block show up in stations 4 and 5.

## Settings ( Inspector, Reflection probe )

- **Shape**, **Proxy** and **Influence**: the box or sphere it projects onto, and the volume where surfaces use it ( usually a little larger, so the fade ends outside the walls ).
- **Blend distance**: the metres inside the influence over which it fades in.
- **Priority**: where probes overlap, the higher one is used first; equal priorities favor the smaller volume.
- **Mode**: *Baked* captures once on load; *Realtime* follows *Refresh*: *On load*, *Every frame*, or *Via scripting*, and *Time slicing* ( *Individual faces*, *Refilter each face*, *No time slicing* ).
- **Resolution** ( 128, 256, 512 per face ), **Capture offset**, **Near** and **Far plane**, **Intensity**.
- **Capture now** recaptures the probe in the editor, for example after moving things around it.

## Scripts ( C# )

- `Spinner.cs`: turns and bobs the totem for the realtime probe.
- `ProbeRefresher.cs`: moves the block and calls `ReflectionProbe.RenderProbe()` after each move.
- `ThirdPersonPlayer.cs`: the character controller and orbit camera shared by the demos.

The `ReflectionProbe` class is also in Lua and C++ ( Mode, RefreshMode, TimeSlicingMode, Intensity, Importance, BlendDistance, BoxProjection, Size, RenderProbe ).

## Notes

- Probes are specular only: diffuse ambient light still comes from the sky light.
- Captures use no screen-space reflections, but they do see the probes already captured, so reflections of reflections build up over a few captures.
- Baked probes are captured when the scene loads, not saved to disk yet.
