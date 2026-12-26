# A Thousand Lamps

A night market under a thousand lanterns. Each one is a light of its own, and each one casts shadows.

Press Play and walk with WASD. *Lanterns* chooses how many are lit, and **G** lets them swing.

## Stations

### The square

A thousand lanterns light the ground at once. For each pixel, the engine first finds out which lamps reach it at all: a few dozen. Then it takes the few that matter most and asks only those whether something is in between.

### A stall

Every fruit has several faint shadows, one from each lantern near it. Turn *Lanterns* down to 50 and they become few and hard.

### The wall

Bars in front of a wall. Each lantern draws its own set of stripes, and with **G** all of them move.

### Along the strings

Colors mix on the paving between two lanterns. The far ones are lights as well: none of them is painted on.

## How it works

A lamp's reach ( *Range* ) decides how many pixels it costs, not its brightness. Here it is 7 meters.

- Without ray tracing, the lamps that matter most get a shadow map each, and the rest shine without shadows. *Shadow quality* sets how many.
- With **Ray-traced shadows**, every pixel sends a few rays to lamps it picks by chance, the brighter the likelier. A denoiser evens out the noise, which *Noise* shows.
