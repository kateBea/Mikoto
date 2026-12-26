# Demolition

Things that break: a brick wall, a shop window, crates, a roof on columns and a bridge. They were cut into pieces beforehand, and hits and weight decide which of them come loose.

Press Play and walk with WASD. **T** throws a cannonball, **G** sets off a blast where you look, and **B** makes everything whole again.

## Stations

### Brick wall

Every brick is a piece, and mortar holds them together. A cannonball takes the mortar around the hole; the bricks above stay up as long as their neighbors carry them.

### Window

Glass is cut in rings and spokes. It takes little to break it, and a hit reaches far, so most of the pane goes at once. What still touches the frame stays in it.

### Crates

Six hollow boxes of boards that nothing holds in place: *Held by: Nothing* makes them loose bodies from the start. They tumble, and break where they are hit hard, along the grain.

### Pavilion

Six columns and a roof, and here weight counts too. Any one column can go. Take both in the middle, and the span is twice as long: the roof breaks under its own weight.

### Bridge

It bears its own weight, and you. **N** takes you here and drops five tonnes on it. *Bridge strength* says how much its concrete takes: at 1 it doesn't even bear itself.

### Wrecking ball

Five tonnes on a rope. **V** takes you here and lets it go. What breaks takes some of its swing: the second wall gets what the first one left.

## Try it in the editor

- Select the brick wall and press **Cut into pieces** in the Inspector: the *Fracture* panel shows how it was cut. *Spread apart* looks inside.
- Take a box of your own, open the *Fracture* panel and press *Make it breakable*. Choose what it is made of, then *Cut*.
- *Breaks under weight* costs time for every step in which the load changes. The bricks and crates do without it.
- It runs on Box3D as well: *Simulation Settings*, *Engine*. There, *Record* keeps a run, and you can go through it afterwards step by step, with every contact.

## Scripts

`Demolition.cs` needs one line for a blast: `Destruction.ApplyDamage(point, radius, energy, push)`. A script on a breakable actor hears `OnBreak` with the place, the energy and how many pieces came off.
