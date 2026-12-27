# Shadows

One sun, forty lamps, and everything that is hard about their shadows: thin things, wide edges, a street a kilometer long and a mountain.

Press Play and walk with WASD. *Sun's shadows* chooses how they are made, and the sun turns with its two sliders.

## Stations

### Near and far

The sun isn't a point: seen from here it is half a degree wide. So the shadow of the mast's foot is sharp, and that of the top sign has an edge several centimeters wide. *Ray traced* gets this right by itself. Shadow maps do it too, from *Shadow quality: High* on: they first look how far away the thing is that casts the shadow.

### Thin things

Wires of 8 mm and leaves with holes. A shadow map is a picture, too: when a wire is thinner than its pixel, the shadow breaks. *Virtual shadow map* makes the pixels as small as those on your screen.

### A long way

Columns for 800 meters. *Cascades* are four maps, one behind the other, each coarser than the last, and they end somewhere. *Virtual* has a map for each distance and fills only the parts that you see: *Shadow pages* shows them.

### Street in the evening

Thirty lamps, all with shadows. Turn *Sun's height* all the way down to see them. They share one texture, which *Lamp shadows* shows: the more of your picture a lamp lights, the larger its part. *Shadow quality* says how large the texture is.

### Lamps

A lamp in a turning cage throws its bars all around: a shadow map with six sides. The spotlight needs only one. Both have a size, so from *Shadow quality: High* on their shadows get softer the farther they fall.

### Contact

Coins on a table, 4 mm high. A shadow that starts a little too late lets them float. That gap is there to keep surfaces from shading themselves, and it shrinks with the size of the shadow map's pixels. *Contact shadows* find the rest in the picture itself.

### Ten lamps in a room

Every lamp here casts shadows in all directions: sixty small maps. Only one thing moves, so *Kept shadows* is blue almost everywhere: those maps still hold from an earlier frame. Around the turning arm they are drawn anew.

### A mountain

It stands 260 meters away, and the maps end long before it. Still it shades the whole valley once the sun is behind it: lower *Sun's height* to 10° and watch the shadow come over the ground. What lies between a map and the sun counts, however far away it is.

## Which one to take

- **Cascades** run everywhere, OpenGL and D3D11 included. *Shadow distance* and *Shadow quality* in the project's settings say how far and how fine. *Shadow texels* shows whether that is enough: green is as fine as your screen, red is too coarse.
- **Virtual shadow map** suits large scenes with much detail. What doesn't move is kept from frame to frame.
- **Ray traced** has the right softness and no maps at all. It needs a graphics card with ray tracing, and the grain that a single ray leaves is smoothed as wide as the shadow's edge.
