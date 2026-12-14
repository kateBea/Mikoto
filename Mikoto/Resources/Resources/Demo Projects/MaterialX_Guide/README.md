# MaterialX Guide

A walk through Mikoto's MaterialX support: importing `.mtlx` documents, how MaterialX's surface models and nodes become Mikoto materials, colour spaces, textures, variants, and exporting back to MaterialX.

## What MaterialX is

[MaterialX](https://materialx.org) is an open standard for describing materials as node graphs, maintained by the Academy Software Foundation and used by Blender, Houdini, Maya, Unreal and USD tools. A `.mtlx` document holds node graphs ( textures, maths, noise ), surface shaders ( Standard Surface, [OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/), glTF PBR, UsdPreviewSurface ) and the materials that use them.

Mikoto translates a document into its own material graph instead of running MaterialX's shaders. The result is an ordinary Mikoto material, so it works in raster, in the path tracer and in the compatibility renderer, and you can open and edit its graph like any other material.

## Getting started

The project opens on `Scene/Start.mktscn`, which repeats these steps on its walls.

1. **Import the documents.** In the Content Browser, open `Assets/MaterialX`.
   - Double-click a `.mtlx` card to import that document.
   - Or right-click empty space and choose **Validate MaterialX documents** to import every document in the folder at once.

   Imports run in the background; the status bar shows their progress. Each MaterialX material becomes `<document>_<material>.mktmtl` beside its `.mtlx`, and the `.mtlx` card shows the first material's thumbnail. Right-click › Refresh if the new files do not show yet.
2. **Walk the stations.** Double-click `Scene/Validation.mktscn` ( it needs the materials from step 1 ). Each station has a wall explaining what it shows. Turn on Renderer panel › Path tracing to see the same materials path traced.
3. **Look inside.** Double-click any imported `.mktmtl` to open its graph. The import log ( Console ) lists everything that was approximated.

Press Play and focus Game to walk: WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets.

## How the import works

- **Surface shaders** map onto Mikoto's Principled node. Constant coat, sheen ( OpenPBR's fuzz ), transmission, subsurface, thin film and specular settings become the material's own properties.
- **One shading model per material.** If a document asks for several, transmission wins over subsurface, which wins over coat.
- **Pattern nodes** map onto Mikoto's node library ( maths, vectors, mixing, conditionals, textures, geometry ). MaterialX's noise nodes map onto Mikoto's port of MaterialX's own noise, so patterns match other MaterialX renderers.
- **Node definitions** written in the document become material functions ( `.mfunc` ). Nodes from MaterialX's standard library are expanded from their node graphs into the material.
- **Colour spaces** convert to Mikoto's linear Rec.709: sRGB, gamma 2.2/1.8/2.4 Rec.709, ACEScg, AP1, Adobe RGB and Display P3. Colour images in sRGB use the sampler's decoding; other curves and primaries are added to the graph.
- **Parameters and variants:** node-graph inputs, and inputs a variant changes, become material parameters. Each variant becomes a material instance, `<document>_<material>_<variant set>_<variant>.mktmtl`.
- **Units:** OpenPBR emission in nits ( 1000 nits = strength 1 ) and thin-film thickness in micrometres ( converted to nanometres ).

## Exporting

Right-click a `.mktmtl` › **Export to MaterialX** writes `<material>.mtlx` beside it, as a Standard Surface with the graph that feeds it. Material functions the graph calls are written into the same document as MaterialX node definitions, so the stripes in station 8 survive the round trip.

**Validate MaterialX documents** does a full round trip for a folder. It imports every `.mtlx`, exports each result into `materialx-validation/`, checks the exported documents against MaterialX's library, and writes `materialx-validation.txt` with everything that was approximated. To see the round trip, run it a second time inside `materialx-validation/`, then open `Scene/Round_Trip.mktscn`: each plinth has the imported sphere at the bottom and the round-tripped one on top.

## Current limits

- Coat, transmission, sheen and thin film must be constants; a lobe driven by a graph keeps its default.
- These OpenPBR lobes are not supported yet: diffuse roughness, specular anisotropy, coat colour, coat IOR, coat darkening, transmission depth and scatter, dispersion, subsurface radius and thin-walled surfaces.
- Image address and filter modes come from the material's sampler, not the document.
- Nodes without a node-graph implementation ( such as `hsvtorgb` ) and unsupported surface shaders ( such as `surface_unlit` ) are logged and read as defaults.
- Export writes surface materials only.

## The stations

### 1. Surface Models ( `Surface_Models.mtlx` )

MaterialX describes surfaces with several shading models. Mikoto imports Standard Surface, OpenPBR, glTF PBR and UsdPreviewSurface onto its Principled node, so the same look renders the same whichever model a file uses: compare along each column.

**Standard Surface**

- **Standard Surface red plastic**: Red, glossy.
- **Standard Surface gold**: Gold metal.
- **Standard Surface glass**: Clear glass ( dielectric ).
- **Standard Surface car paint**: Dark blue under a sharp clear coat.

**OpenPBR**

- **OpenPBR red plastic**: Looks like the Standard Surface sphere in its column.
- **OpenPBR gold**: Looks like the Standard Surface sphere in its column.
- **OpenPBR glass**: Looks like the Standard Surface sphere in its column.
- **OpenPBR car paint**: Looks like the Standard Surface sphere in its column.

**glTF PBR**

- **glTF PBR red plastic**: Looks like the Standard Surface sphere in its column.
- **glTF PBR gold**: Looks like the Standard Surface sphere in its column.
- **glTF PBR glass**: Looks like the Standard Surface sphere in its column.
- **glTF PBR car paint**: Looks like the Standard Surface sphere in its column.

**UsdPreviewSurface**

- **UsdPreviewSurface red plastic**: Looks like the Standard Surface sphere in its column.
- **UsdPreviewSurface gold**: Looks like the Standard Surface sphere in its column.
- **UsdPreviewSurface glass ( opacity )**: UsdPreviewSurface has no transmission, so this is an alpha-blended sphere.
- **UsdPreviewSurface car paint**: Looks like the Standard Surface sphere in its column.


### 2. OpenPBR Lobes ( `OpenPBR_Lobes.mtlx` )

OpenPBR builds a surface from layers ( lobes ). Supported: lobes Mikoto renders. Not supported yet: each of these renders like the sphere named on its label, without that lobe.

**Supported**

- **Plain base ( reference )**: Grey, rough dielectric.
- **Metal**: Polished gold.
- **Transmission**: Green-tinted glass.
- **Subsurface**: A soft, waxy skin tone.
- **Coat**: Red under a glossy coat.
- **Fuzz ( sheen )**: Velvet: a soft rim on dark red.
- **Thin film 0.5 um**: Soap-bubble colours on a dark base.
- **Emission 1000 nits**: Glows orange at strength 1.

**Not supported yet**

- **Diffuse roughness 1 vs Plain**: Renders like Plain, without the flatter, chalky look.
- **Anisotropy 0.9 vs Metal**: A round highlight like Metal instead of a stretched one.
- **Blue coat colour vs Coat**: The coat stays clear instead of tinting blue.
- **Coat IOR 2.5 vs Coat**: The coat reflects like Coat, not more strongly.
- **Transmission depth + scatter vs Glass**: Clear glass, without the milky depth.
- **Dispersion vs Glass**: No rainbow fringes.
- **Subsurface radius red vs Subsurface**: Renders like Subsurface, without the redder bleed.
- **Thin walled vs Subsurface**: Solid like Subsurface rather than a thin shell.


### 3. One Shading Model Per Material ( `Shading_Models.mtlx` )

A Mikoto material has one shading model. When a file asks for several, transmission wins over subsurface, which wins over coat. Sheen combines with any model.

- **Coat only ( reference )**: Red under a glossy coat.
- **Subsurface + coat**: Subsurface wins: the coat is not drawn.
- **Transmission + subsurface + coat**: Transmission wins: plain glass, no subsurface and no coat.
- **Transmission + sheen**: Glass with a pink sheen rim: sheen works with any model.


### 4. Lobes Driven By A Graph ( `Graph_Lobes.mtlx` )

Coat, transmission, sheen and thin film are constant material properties in Mikoto. If a file drives one from a node graph, it keeps its default and the import log says so. Graphs into base colour and the other Principled inputs work ( last sphere ).

- **Coat = 1 ( reference )**: Glossy coat.
- **Coat from noise**: No coat: a coat driven by a graph is not supported, and the import log says so.
- **Transmission from noise**: Opaque white: graph-driven transmission is not supported ( logged ).
- **Sheen from noise**: No sheen: graph-driven sheen is not supported ( logged ).
- **Thin film from noise**: No thin film: a graph-driven thickness is not supported ( logged ).
- **Base colour from noise**: Red and yellow blotches: graphs into base colour, roughness, metalness, emission and normal work.


### 5. Colour Spaces ( `Color_Spaces.mtlx` )

Colours convert from their colour space to Mikoto's linear Rec.709 on import. Authored: one orange in each space. Reference: the same orange in lin_rec709. No conversion: the authored numbers read as linear. Unknown spaces are left as they are and logged.

**Authored**

- **srgb_texture**: The same orange as the middle row: converted on import.
- **g22_rec709**: The same orange as the middle row: converted on import.
- **rec709_display**: The same orange as the middle row: converted on import.
- **acescg**: The same orange as the middle row: converted on import.
- **g22_ap1**: The same orange as the middle row: converted on import.
- **adobergb**: The same orange as the middle row: converted on import.
- **lin_displayp3**: The same orange as the middle row: converted on import.
- **srgb_displayp3**: The same orange as the middle row: converted on import.
- **srgb_texture from its node graph**: The same orange: the constant inherits its node graph's colour space.
- **studio_log ( unknown )**: An unknown colour space is left as is ( logged ): it matches the No conversion sphere.

**Reference**

- **lin_rec709 reference**: The reference orange, authored in lin_rec709.
- **lin_rec709 reference**: The reference orange, authored in lin_rec709.
- **lin_rec709 reference**: The reference orange, authored in lin_rec709.
- **lin_rec709 reference**: The reference orange, authored in lin_rec709.
- **lin_rec709 reference**: The reference orange, authored in lin_rec709.
- **lin_rec709 reference**: The reference orange, authored in lin_rec709.
- **lin_rec709 reference**: The reference orange, authored in lin_rec709.
- **lin_rec709 reference**: The reference orange, authored in lin_rec709.
- **lin_rec709 reference**: The reference orange, authored in lin_rec709.

**No conversion**

- **no conversion**: The same numbers without conversion: what you would get if the colour space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the colour space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the colour space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the colour space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the colour space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the colour space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the colour space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the colour space were ignored.
- **no conversion**: The same numbers without conversion.
- **no conversion**: The same numbers without conversion.


### 6. Images ( `Images.mtlx` )

Image nodes become texture samples. Colour images convert from their colour space; data images such as roughness and normal maps are read linear. Textures are in textures/.

**Colour images**

- **srgb_texture ( reference )**: The chart as painted: grey steps and saturated patches.
- **raw**: Lighter and washed out: raw reads the file as linear data.
- **g22_rec709**: Almost the same as srgb_texture: a 2.2 curve in the graph.
- **adobergb**: More saturated patches: Adobe RGB's wider primaries.

**Other images**

- **3x tiling, clamp address**: Repeats 3x3: address and filter modes come from the material's sampler, not the document ( logged ).
- **Roughness image**: Gold with alternating sharp and blurry stripes.
- **Normal map**: A grid of round bumps, lit from the sun's side.
- **camera_log ( unknown )**: Read as linear data like raw: unknown colour spaces are logged.


### 7. Noise Nodes ( `Noise.mtlx` )

MaterialX's noise nodes import onto Mikoto's port of MaterialX's own noise, so patterns match other MaterialX renderers. A linked octave count reads as 3.

- **noise2d ( UV x 8 )**: Soft blobs that follow the UVs.
- **noise3d**: Soft 3D blobs, continuous across the sphere.
- **fractal3d 5 octaves**: Detailed, cloudy.
- **cellnoise3d**: Hard-edged blocks of flat colour, one random value per cell.
- **worleynoise3d distance**: Distance to the nearest cell point: dark centres, bright borders.
- **worleynoise3d solid**: Irregular flat cells.
- **fractal3d, linked octaves**: Smoother than the 5-octave sphere: a linked octave count reads as 3 ( logged ).


### 8. Node Definitions ( `Functions.mtlx` )

A node the file defines itself ( stripes ) becomes a material function, Functions_stripes.mfunc. Nodes from MaterialX's library ( checkerboard, ramp4 ) are copied into the graph. Nodes with no graph read zero.

- **stripes ( own definition )**: Red and white bands. Open the material: its graph calls Functions_stripes.mfunc.
- **stripes again, other inputs**: Thinner blue and yellow bands from the same function, with other inputs.
- **checkerboard ( library )**: A UV checkerboard. Library nodes are copied into the graph, so there is no .mfunc.
- **ramp4 ( library )**: A four-corner gradient over the UVs, copied into the graph.
- **hsvtorgb ( no node graph )**: Black: hsvtorgb has no node-graph implementation, so it reads zero ( logged ).
- **surface_unlit ( unsupported )**: Plain white-grey: surface_unlit is not supported, so the material keeps its defaults ( logged ).


### 9. Variants And Parameters ( `Variants.mtlx` )

Node-graph inputs, and inputs a variant changes, become material parameters. Each variant of 'Finish' becomes a material instance of Paint. Select a sphere and look at its parameters in the inspector.

- **Paint ( parent )**: Speckled red. Its parameters ( tint, grain, specular_roughness ) show in the inspector.
- **Finish: Cobalt**: Speckled blue: an instance of Paint that overrides tint.
- **Finish: Rough**: Speckled red, matte and finer: it overrides roughness and grain.
- **Finish: Lacquered**: Speckled green without a coat: variants can only change parameters, and coat is a material property ( logged ).


### 10. Units And Alpha ( `Units_and_Alpha.mtlx` )

OpenPBR measures emission in nits and thin film in micrometres; Mikoto converts both, so each pair matches. glTF alpha modes and opacity become masked or blended materials.

**Units**

- **Standard Surface emission 1**: Glows orange.
- **OpenPBR 1000 nits**: As bright as its left neighbour: 1000 nits is strength 1.
- **Standard Surface thin film 500 nm**: Soap-bubble colours.
- **OpenPBR thin film 0.5 um**: The same colours as its left neighbour: 0.5 um is 500 nm.

**Alpha**

- **glTF alpha mask**: Round, hard-edged holes: alpha mask with a 0.5 cutoff.
- **glTF alpha blend 0.4**: Translucent blue.
- **Standard Surface opacity 0.5**: Half-transparent orange ( blended ).
- **USD specular workflow**: Green plastic with a white highlight: the specular workflow is read as metallic-roughness ( logged ).


### 11. Re-Import ( `Reimport_Test.mtlx` )

Open Reimport_Test.mtlx in a text editor, change base_color and save. The Content Browser notices and imports it again; the swatch takes the new colour.

- **Reimport_Test**: Edit its colour in Reimport_Test.mtlx and save: the sphere follows.

The textures in `Assets/MaterialX/textures` ( colour chart, roughness stripes, normal bumps, alpha cutout ) were generated for this project.
