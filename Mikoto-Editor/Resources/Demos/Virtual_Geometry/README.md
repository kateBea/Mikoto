# Virtual Geometry

Four hundred dragons of 871,000 triangles each: 348 million, and the picture has two.

Press Play and fly. *Virtual geometry* turns it off and on, and *Dragons* chooses how many stand there.

## Stations

### One dragon

Fly up to a scale on its neck. The model has 871,306 triangles, and near the eye all of them are there. No normal map helps.

### The army

Each dragon is cut into clusters of about a hundred triangles, and into coarser ones for a distance. The graphics card picks the clusters whose error is under a pixel, so a dragon at the back takes a few hundred triangles.

### Between the rows

Whatever stands behind something else is left out cluster by cluster, not dragon by dragon.

### What is drawn

Set *Shown* to *Clusters*, *Cluster levels* or *Triangles* and fly backwards. The pattern on the screen stays the same size: that is the whole idea.

## Using it for your own models

Turn on **Virtual geometry** in a model's import settings ( `dragon.gltf.mktimport` is this one's ). Importing takes longer, and the model needs room on disk; the finest clusters are read from there only when something comes near.

It is made for solid, still, detailed things: statues, rocks, buildings. Leaves, glass and characters use levels of detail instead. *Level of detail* sets the error in pixels for both.

It needs Vulkan or D3D12. Elsewhere the same model is drawn with its levels of detail.

## Credits

Dragon: Stanford Computer Graphics Laboratory, [The Stanford 3D Scanning Repository](https://graphics.stanford.edu/data/3Dscanrep/), by way of [Morgan McGuire's archive](https://casual-effects.com/data/).
