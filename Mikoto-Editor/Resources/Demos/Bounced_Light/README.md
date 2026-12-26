# Bounced Light

Four rooms that are lit by light from their own walls.

Press Play and walk with WASD. *Bounced light* chooses where it comes from, and *Skylight* opens the first room's roof.

## Stations

### The red wall

The sun reaches only a patch of the floor. From there it goes to the walls, takes on their red and green, and brings the color to the white block and the ball. Close the skylight and the room goes dark.

### Around the corner

No sunlight gets in here, and neither does the sky. What you see came through the door and turned the corner: two bounces or more. With *Sky*, the engine doesn't know that the room is closed, so it is much too bright.

### A lamp behind a screen

The lamp stands behind a black screen, so this side of the room gets light only from the wall and the ceiling behind it. One lamp becomes a large, soft one.

### Glowing walls

There is no lamp in here, only three panels whose material emits light. With *Ray traced* they light the room; with *Sky* they glow and that's all.

## The three sources

- **Sky**: every surface gets the sky's light, minus what ambient occlusion guesses. It costs nothing and is right outdoors.
- **Baked**: probes in a box remember the light that arrived when they were baked. Works on every graphics card. Select *Probe volume* and press **Bake** once; until then it shows the sky. Baked light stays as it was when you move the sun or the skylight.
- **Ray traced**: rays find out in each frame what light arrives. It follows the sun, the skylight and glowing walls. *Its quality* sets how fine it is.
