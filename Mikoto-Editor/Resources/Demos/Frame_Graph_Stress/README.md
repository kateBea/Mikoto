# Frame Graph Stress

A walkable city ( about 1 600 objects ) behind occluder walls, with shadows, SSAO, GPU particles, glass in the transparency grid and text all running, to watch the frame graph and GPU culling. Turn on the renderer info overlay and walk around.

## Stations

### Occlusion culling

Two-phase Hi-Z culling on the GPU: last frame's visible set draws first, builds a depth pyramid, then everything else is tested against it. The wall hides most of the city from the station row; the draws behind it never reach the rasterizer.

Renderer panel > Culling: the debug camera freezes the cull view so you can fly around and see what was rejected.

### Barriers and order

Passes move to the earliest level their resources allow, so independent passes sit together. Reads of one resource share a barrier ( read groups ) and neighboring passes record theirs in one call ( barrier groups ).

Renderer panel > Frame graph: switch Reorder passes, Merge read barriers and Group pass barriers off one at a time and compare the overlay's barrier counts.

### Workload switches

Each change between draws, dispatches and copies on the graphics queue is a subchannel switch: the GPU drains before the new kind of work starts. Group workloads sorts each level by kind and moves lone passes to a level of their kind.

Overlay: Workload switches. Toggle Renderer panel > Frame graph > Group workloads and compare.

### Concurrent writes

The glass and the smoke here both add into one extinction grid with atomic adds. Those passes declare concurrent writes, so they run back to back with one barrier before the group instead of one between each pair.

With Transparency > Method set to Sorted those passes are gone; compare the pass and barrier counts.

### Async compute

Compute passes that share nothing with the graphics work around them can leave for the compute queue in windows. The overlay counts them ( Async compute: passes in windows ).

Renderer panel > Frame graph > Async compute. GPU particles, the transparency grid and the cloud and wind passes are the usual candidates.

## Controls

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets.
