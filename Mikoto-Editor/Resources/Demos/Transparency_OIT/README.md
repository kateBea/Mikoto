# Transparency ( order-independent )

Scene-wide order-independent transparency with AVBOIT. The project starts in Order independent; switch Renderer panel > Transparency > Method to Sorted to compare.

## Stations

### Panes that cross

Three colored panes cut through each other. Sorting draws whole objects back to front, so one pane is always wrong where they intersect, and the order flips as you walk around them.

With the grid, each pixel blends by depth inside the cell, so the crossing lines stay put from every side. Walk around the stand.

### Glass inside glass

A clear box holds an amber sphere, which holds a violet cube. Every surface is seen through the ones around it: objects sorted by their centers cannot order surfaces that share one.

Color stays separate per channel ( Transparency > Colored ): turn it off to see the single-channel fallback.

### Smoke through glass

GPU-simulated smoke rises through a horizontal glass shelf and between tinted panes. Particles splat into the same grid as the meshes, so the shelf hides the smoke above it only where it is in front, never by a whole-object decision.

Additive sparks draw after the resolve, dimmed by the transmittance in front of them.

### Near and far

Look down the row: eight panes from 2 to 56 m. Slices are spaced logarithmically, so near panes get thin slices and far ones share wider ones; only occupied slices are integrated.

Transparency > Maximum distance ends the grid; beyond it blended surfaces fall back to the far slice. Fewer slices ( Slices ) merge neighboring panes earlier.

### Stained glass

Twelve colored panes in a frame, in front of a white board. Light through two panes multiplies their colors; the board behind takes the product of every pane in front of it.

Debug view > Transmittance shows the integrated grid: white is clear, colors are what survives through the stack.

### Hair, smoke and glass

Strand hair is a client of the same grid: its coverage is its opacity. A smoked pane stands in front of the head and a smoke plume rises behind it, and each layer stays in its own place.

Before this grid, hair had its own weighted blend, which could not order itself against glass or particles.

## Controls

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets. The sky is Animation Playground's daylight HDR; the Xbot and particle textures come from Animation_Playground and Particle_Museum.
