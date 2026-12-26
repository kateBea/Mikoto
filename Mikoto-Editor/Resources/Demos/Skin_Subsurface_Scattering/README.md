# Skin

One head twice: on the left with an ordinary surface, on the right with light that goes into the skin and comes out somewhere else.

Press Play and fly. The scene is path traced and clears up while the camera rests.

## Stations

### Side by side

Same model, same maps, same lamps. On the right the edges of shadows turn soft and red.

### Ordinary surface

Light bounces off where it hits. The nose and the ears look like painted plaster.

### Skin

Red light travels farthest under the skin, blue hardly at all. Look at the ears and the sides of the nose against the warm lamp behind.

## Try it in the editor

Open the right head's material: *Subsurface* has the weight, the color and the radius of each color.

## Credits

Head: [Infinite, 3D Head Scan](https://ir-ltd.net/) by Lee Perry-Smith, [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/).

## Sources

[PBRT: BSSRDF](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.h) has the light transport, and [its media table](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/media.cpp) the measured skin.
