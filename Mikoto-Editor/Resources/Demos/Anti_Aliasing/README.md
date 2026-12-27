# Anti-aliasing

Five things whose edges are hard to draw, and seven ways to smooth them.

Press Play, walk with WASD and switch *Anti-aliasing* under *Try it*. Stand still first, then walk past: a method can look good in one and bad in the other.

## Stations

### Thin wires

Each wire is 4 mm thick, less than a pixel from here. Without help it breaks into dots that crawl when you walk. MSAA catches some of them, because it looks at several points of a pixel. Temporal looks at another point each frame and blends them, so a wire stays whole.

### Slanted edges

Bars at every angle. The nearly level and nearly upright ones are the worst: one step is many pixels long. This is what MSAA was made for.

### Leaves

A leaf is a picture on a card with holes in it. MSAA smooths only the card's own edge, not the holes, unless the material counts them as coverage. Temporal treats both alike.

### Glints

The sun on polished beads: a very bright spot smaller than a pixel. It flickers when it comes and goes between two frames. No edge is involved, so MSAA can't help at all.

### Things that move

Temporal has to know where each point was a frame ago. If it is wrong, a wheel leaves a trail. *Ultra* costs the most and blurs least. *Motion* shows what it knows.

## Which one to take

| | Smooths | Costs |
|---|---|---|
| MSAA | the edges of meshes, also in a still picture | memory and time with every triangle; draws forward |
| Temporal | everything | a fixed time; a little sharpness |
| DLAA | everything, by NVIDIA's network; Temporal on other cards | more time than Temporal, less sharpness lost |
| SMAA | the edges it sees in the finished picture | very little; wires and glints still flicker |

*Project Settings > Renderer* has the choice for your game, and `GameSettings.AntiAliasing` gives it to players.

## Credits

Plants: `../Shared/Vegetation/Island/ATTRIBUTION.txt`.
