# GPU Particles Lab

The phase 33 particle system: emitters as module stacks ( emitter spawn, emitter update, particle spawn, particle update ), simulated on the GPU by default with the CPU path kept as a fallback.

Stations, left to right ( a black wall explains each one ):

0. Intro: the four stages and the modules.
1. GPU and CPU: two identical fountains, one per simulation mode.
2. Depth-buffer collision: balls bouncing down steps and a ramp; sparks that stop where they land.
3. Curves over life: a flame whose size and colour follow keyed curves, with smoke from a second emitter.
4. Bursts and counts: a 4 000-particle burst every two seconds and a 2 000-per-second stream.
5. Particles and glass: steam through tinted panes, ordered by the transparency grid.

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets. Particle textures are Kenney's ( CC0 ), from Particle_Museum.
