# Tanegashima Highlands

An island of 40 square kilometers: mountains, 27,000 trees, a lake, roads and the sea around it. It's also what Mikoto's renderer is measured with.

Press Play and fly. One unit is one meter.

## Stations

### The meadow's edge

Where measurements start. Everything up to the horizon is real geometry or a picture baked from it.

### The lake

Still water with foam at its shore. It bends the ground you see through it.

### The coast road

Roads are meshes laid over the ground, with a verge that hides the seam.

### The mountains

The highest place of the island. Its shape comes from a heightmap of 1,025 by 2,049 points, with ridges and valleys worn into it.

### Above the forest

From here, most trees are a few pixels tall. Those are cards: each shows the three nearest of 256 pictures of its tree. *Try it* has the other switches that make this cheap.

## Try it

- **Virtual geometry** draws the trunks and rocks from clusters that fit their size on screen.
- **Level of detail** is the error in pixels: at 4 you see what it saves, at 1 you shouldn't see it.
- **Triangles** in the picture's view shows what is really drawn.

The pictures of the trees are taken when the scene opens for the first time in the editor. That takes a moment for each kind of tree, and the editor stays usable. To compare, select a tree and switch off *Card far away* under *Levels of detail*.

## Credits

- Fir trees: [Realistic fir trees pack](https://sketchfab.com/3d-models/realistic-fir-trees-pack-lods-gameready-f58e8b6d733e4b0586e5b7db847b89e7) by LOLIPOP, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
- Other plants and rocks: `../Shared/Vegetation/Island/ATTRIBUTION.txt`.
- Ground: [Forest Ground 01](https://polyhaven.com/a/forrest_ground_01) by Rob Tuytel, Poly Haven, CC0.
- Heightmap: `Assets/Textures/Tanegashima_Mountain_Height.attribution.txt`. The mountains are made up; the real island is flatter.
- After Toni Macaroni's [forest](https://youtu.be/uR5EvBWxN14).
