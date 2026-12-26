# Shadows

One sun and four lamps, and everything that is hard about their shadows: thin things, wide edges, and a shadow a kilometer long.

Press Play and walk with WASD. *Sun's shadows* chooses how they are made, and the sun turns with its two sliders.

## Stations

### Near and far

The sun isn't a point: seen from here it is half a degree wide. So the shadow of the mast's foot is sharp, and that of the top sign has an edge several centimeters wide. *Ray traced* gets this right by itself.

### Thin things

Wires of 8 mm and leaves with holes. A shadow map is a picture, too: when a wire is thinner than its pixel, the shadow breaks. *Virtual shadow map* makes the pixels as small as those on your screen.

### A long way

Columns for 800 meters. *Cascades* are four maps, one behind the other, each coarser than the last, and they end somewhere. *Virtual* has a map for each distance and fills only the parts that you see: *Shadow pages* shows them.

### Lamps

A lamp in a turning cage throws its bars all around: a shadow map with six sides. The spotlight needs only one. Both have a size, so their shadows get softer the farther they fall.

### Contact

Coins on a table, 4 mm high. A shadow that starts a little too late lets them float. That gap is there to keep surfaces from shading themselves, and it shrinks with the size of the shadow map's pixels.

## Which one to take

- **Cascades** run everywhere, OpenGL and D3D11 included. *Shadow distance* and *Shadow quality* in the project's settings say how far and how fine.
- **Virtual shadow map** suits large scenes with much detail. What doesn't move is kept from frame to frame.
- **Ray traced** has the right softness and no maps at all. It needs a graphics card with ray tracing, and a denoiser cleans it.
