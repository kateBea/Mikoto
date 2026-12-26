# Instancing

Up to 512,000 cubes, each an actor of its own with its own place and one of 64 materials. All of them share one mesh, so they are drawn together.

Press Play and fly. *Cubes per side* goes from 10 to 80, which is from 1,000 to 512,000 cubes. The largest grid takes a while to open.

## Stations

### The whole grid

Turn on *GPU times* and move the slider. The graphics card sorts out for itself which cubes are in view and which are hidden behind others, so the time grows much slower than the count.

### Between the cubes

In here, the nearest cubes hide nearly everything. What is hidden costs next to nothing: the depth of the last frame tells which cubes can't be seen.

## How it works

`CubeGrid.cs` shows and hides groups of cubes. Nothing else runs on the cubes: they are ordinary actors that don't move, so only what changed goes to the graphics card.
