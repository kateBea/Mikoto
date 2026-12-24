# Frame Graph Stress

A walkable city ( about 1 600 objects ) behind occluder walls, with shadows, SSAO, GPU particles, glass in the transparency grid and text all running, to watch the frame graph and GPU culling. Turn on the renderer info overlay and walk around.

Stations, left to right ( a black wall explains each one ):

0. Intro: what the overlay shows.
1. Occlusion culling: a wall with gates hides the city from the station row. Walk its streets, or climb to the terrace on the right to look over it.
2. Barriers and order: reordering, read groups and barrier groups, each with a switch in Renderer panel > Frame graph.
3. Workload switches: the Group workloads switch.
4. Concurrent writes: glass and smoke adding into one extinction grid.
5. Async compute: compute windows on the compute queue.

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets.
