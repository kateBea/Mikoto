# Decals

Projected decals on every surface: sort order, channels, fades, spawned decals, footprints, emission, terrain, parented, mesh and material decals, atlases and flipbooks.

Open `Scene/Decals.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ) and orbit with the right mouse button. The left mouse button leaves a bullet hole where the camera looks; Q leaves a scorch mark.

## Stations

### Sort order

A concrete wall with two posters, a graffiti tag and grime, overlapping by sort order ( 0 to 3 ). Each decal changes only its channels: the tag colour and roughness, the posters their normals too. The polished steel panel's material receives no decals ( Material Inspector, *Receive decals: None* ), so the tag and grime stop at its edge.

### Channels

Puddles on pavers. One has only the normal and roughness channels ( albedo mix 0 ): the pavers keep their colour and turn glossy, with rain rings from a 4 x 4 flipbook atlas ( *Frames: Grid* ) playing over it. The other darkens the colour too.

### Fades

A hazard-stripe decal over stairs and another over a sphere. The angle fade hides the stripes on faces turned away from the projection ( risers, the sphere's sides ); the depth fade softens the box's ends. Select a decal in the editor to see its box; drag the squares on its faces to resize it ( Shift keeps the centre, Ctrl snaps to 10 cm ).

### Spawned decals

A sentry fires at a wall and `Decals.Spawn` leaves bullet holes. The pool keeps 160 and recycles the oldest; each fades out at the end of its lifetime. Your shots use the same pool ( `DecalGun.cs` ). The pink sticker above the wall walks on two frames of Kenney's character sheet ( *Frames: Sprite sheet*, the TexturePacker XML from the Sprites 2D demo ).

### Footprints and layers

A character walks a circle, spawning a footprint each step, with a blob-shadow decal as its child. Skinned meshes receive no decals by default ( decal layers ), so neither lands on the body.

### Emission

An emission map and strength make the sign glow, before lighting like every channel; the point light adds its spill.

### Parented decals

A cart shuttles along a track; its badge and shadow are child actors and move with it.

### Mesh and material decals

The trim around a doorway is thin meshes set as mesh decals ( Inspector, Mesh, *Mesh decal* ), pulled toward the eye in depth so they lie on the wall without z-fighting, casting no shadow. The sides are *Blended*: drawn lit with the transparent surfaces, their material's Blend letting the chipped paint show the wall. The top is *DBuffer*: it changes only the channels ticked ( colour, roughness, metallic ) of the wall beneath, which keeps its own normals and lighting. The rust on the right pillar is a material decal: its decal asset names a surface material ( `Rust_Decal.mktmtl` ), evaluated in decal space and drawn through the DBuffer. Both DBuffer kinds are raster only.

### Decals on terrain

A road across a small terrain: asphalt, a dashed centre line and tyre tracks, three long decal boxes tiled along the road. The terrain's *Decal layers* and *Receive decals* ( Terrain, Layers ) choose which decals land on it and what they change.

### Compare in the path tracer

Project Settings > Renderer > Path Tracing renders this scene again: the same decal function runs at every ray hit, so reflections, global illumination and the path tracer all show the decals. Mesh decals are traced as the meshes their materials make them, without raster's depth pull.

To see how decals are binned, pick *Decal clusters: Heatmap* or *Overlay* in the viewport's render output menu: blue clusters hold few decals, red ones are full, and magenta stripes mark clusters with more decals than their list holds. The Stats panel shows the most decals in one cluster and how many clusters are full.

## Scripts ( C# )

- `DecalGun.cs`: shoots along the camera's view with `Physics.RaycastStatic` and spawns a decal at the hit with `Decals.Spawn`.
- `Sentry.cs`: fires at random points of the target wall and shows `Decals.Count` and `Decals.Capacity`.
- `Walker.cs`: moves the character round its circle and spawns a footprint per step on the ground below each foot.
- `Shuttle.cs`: eases the cart back and forth.
- `ThirdPersonPlayer.cs`: the character controller and orbit camera shared by the demos.

## Assets and credits

- Decal assets are in `Assets/Decals` ( `.mktdecal` ). Create your own from the Content Browser ( Create > Decal ) or drag one onto a surface in the viewport.
- The decal textures in `Assets/Textures/Decals` were generated for this demo by script.
- The poster art uses sprites from Kenney's New Platformer Pack ( CC0, www.kenney.nl ), in `Assets/ThirdParty/Kenney/NewPlatformerPack` with its licence.
