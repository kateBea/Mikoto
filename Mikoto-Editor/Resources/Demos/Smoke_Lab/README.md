# Smoke Lab

Smoke, steam and fire that are simulated while you play: they drift with the wind, go around things and are lit from all sides.

Press Play and walk with WASD. **E** sets off an explosion, and **F** turns the fan.

## Stations

### Chimney

Warm smoke rises, mixes with air and cools. The world's wind takes hold of it above the rim. Its shadow on the ground is part of the same simulation.

### Campfire

Fire is the hottest part of the smoke, and glows by its heat. Where it cools down it is only smoke. *Fire* sets how bright it glows. The light on the stones is a lamp that flickers; the smoke itself doesn't light the ground.

### Steam

Three jets through a grate. Walk through: you push it aside, and it closes behind you. Steam scatters more light forward than smoke, so it glows when the sun is behind it.

### Explosion

One line of script: *Burst* puts hot smoke into a small ball for a tenth of a second and drives it outwards. Everything after that happens by itself.

### Smoke and a fan

The fan blows smoke through a gap and around a pillar. Smoke can't go through walls: it piles up, turns and curls behind them.

## Try it in the editor

- Select a smoke actor. *Size* and *Voxel size* set what it costs: half the voxels in each direction is an eighth of the work.
- *Sources* are the places where smoke comes in, up to 16. Drag them in the viewport.
- *Mode: Clip* plays a file that was simulated elsewhere, such as in Blender. It costs far less than a live one, but nothing changes it.
