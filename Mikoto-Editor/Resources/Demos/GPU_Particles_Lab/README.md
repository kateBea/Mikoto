# GPU Particles Lab

The particle system: emitters as module stacks ( emitter spawn, emitter update, particle spawn, particle update ), simulated on the GPU by default with the CPU path kept as a fallback.

## Stations

### GPU and CPU, one description

Two identical fountains. The left one simulates on the GPU, the right one on the CPU ( Simulation mode in the inspector ). They should look the same: the stacks compile to the same module list for both.

Watch Stats: the CPU fountain costs main-thread time and an upload; the GPU one costs one dispatch.

### Depth-buffer collision

Balls fall onto steps and a ramp and bounce off them. The collision module tests each particle against the depth buffer and its normal, so any visible surface is a collider, with no physics shapes. Responses: bounce, stop or kill.

Particles behind something, or outside the view, cannot see the surface: they pass through, by design.

### Curves over life

Size and color follow keyed curves across each particle's life: the flame grows then shrinks and runs white, yellow, orange, red, then dark smoke. Keys are [ time, value ] pairs, edited in the Particles panel's curve editor.

The smoke above shares nothing with the flame but its origin: an effect holds several emitters.

### Bursts and counts

A looping burst of 4 000 particles every two seconds, plus a steady stream of 2 000 per second. The GPU path spawns, ages and compacts them in compute and draws with indirect arguments: no CPU readback of the count.

Raise Capacity in the inspector to push it; the overlay ( Renderer info ) shows the dispatches.

### Particles and glass

Alpha-blended particles splat into the order-independent transparency grid together with glass. Here steam rises behind and through two tinted panes.

Switch Renderer panel > Transparency > Method to Sorted: the panes then hide the steam as whole objects.

## Controls

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets. Particle textures are Kenney's ( CC0 ), in Shared/Particles.
