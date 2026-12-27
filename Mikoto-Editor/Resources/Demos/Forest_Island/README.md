# Forest Island

An island of 10 square kilometers: a mountain ridge 325 meters high, 6,750 trees, a lake, 22 km of roads and the sea around it. *Tanegashima Highlands* is the same idea at four times the size.

Press Play and fly. One unit is one meter.

## Stations

### The meadow's edge

Grass up to the trees. It grows on the GPU, 48 blades to the square meter, and gives way to flowers, bushes and rocks.

### The lake

Still water that bends the ground below it, with foam at its shore and light patterns on its bed.

### The coast road

Roads are meshes that follow the ground, and grass keeps off their verges.

### The mountains

The shape comes from a heightmap with ridges and valleys worn into it. Rock, forest floor and grass mix by height and slope.

### Above the forest

Each fir has a trunk and needles from one model, and the engine draws simpler ones the smaller they get, and pictures of them in the end. *Try it* shows which.

## Try it in the editor

- Select the landscape: *Generate*, *Sculpt* and *Paint* in the Landscape panel work on it, and its layers are in the Inspector.
- The heightmap is `Assets/Textures/Forest_Island_Eroded_Height.png`. A gray value is a height: -40 m for black and 510 m for white.
- Select a tree, *Levels of detail*, *Card far away*: the pictures that replace it far away. They are taken when the scene opens for the first time.
- Clouds, wind, haze and both waters are actors of their own.

## Credits

- Fir trees: [Realistic fir trees pack](https://sketchfab.com/3d-models/realistic-fir-trees-pack-lods-gameready-f58e8b6d733e4b0586e5b7db847b89e7) by LOLIPOP, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
- Other plants and rocks: `../Shared/Vegetation/Island/ATTRIBUTION.txt`.
- Ground: [Forest Ground 01](https://polyhaven.com/a/forrest_ground_01) by Rob Tuytel, Poly Haven, CC0. Rock: Rock063, [ambientCG](https://ambientcg.com/view?id=Rock063), CC0.
- Heightmap: `Assets/Textures/Forest_Island_Height.attribution.txt`.
- After Toni Macaroni's [forest](https://youtu.be/uR5EvBWxN14).
