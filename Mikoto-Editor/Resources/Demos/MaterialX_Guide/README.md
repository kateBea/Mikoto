# MaterialX Guide

A walk through Mikoto's MaterialX support: importing `.mtlx` documents, how MaterialX's surface models and nodes become Mikoto materials, color spaces, textures, variants, and exporting back to MaterialX.

## What MaterialX is

[MaterialX](https://materialx.org) is an open standard for describing materials as node graphs, maintained by the Academy Software Foundation and used by Blender, Houdini, Maya, Unreal and USD tools. A `.mtlx` document holds node graphs ( textures, maths, noise ), surface shaders ( Standard Surface, [OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/), glTF PBR, UsdPreviewSurface ) and the materials that use them.

Mikoto translates a document into its own material graph instead of running MaterialX's shaders. The result is an ordinary Mikoto material, so it works in raster, in the path tracer and in the compatibility renderer, and you can open and edit its graph like any other material.

## Getting started

### MaterialX in Mikoto

The project opens on `Scene/Start.mktscn`, with a sign for each of these steps.

### Import

In the Content Browser, open `Assets/MaterialX`.
- Double-click a `.mtlx` card to import that document.
- Or right-click empty space and choose **Validate MaterialX documents** to import every document in the folder at once.

Imports run in the background; the status bar shows their progress. Each MaterialX material becomes `<document>_<material>.mktmtl` beside its `.mtlx`, and the `.mtlx` card shows the first material's thumbnail. Right-click › Refresh if the new files do not show yet.

### Walk the stations

Double-click `Scene/Validation.mktscn` ( it needs the materials from step 1 ). The guide tells about each station while you walk. Turn on Renderer panel › Path tracing to see the same materials path traced. Double-click any imported `.mktmtl` to open its graph. The import log ( Console ) lists everything that was approximated.

### Export and re-import

Right-click an imported `.mktmtl` and choose **Export to MaterialX**: it writes the material back as a `.mtlx`. Change a color in that file with any text editor, and the Content Browser imports it again.

Press Play and walk with WASD.

## How the import works

- **Surface shaders** ( Standard Surface, OpenPBR, glTF PBR, UsdPreviewSurface, Disney Principled ) map onto Mikoto's Principled node. Coat, sheen ( OpenPBR's fuzz ), transmission, subsurface, thin film, specular and the further OpenPBR lobes become the material's own properties; see *Lobes and layers* below.
- **One shading model per material.** If a document asks for several, transmission wins over subsurface, which wins over coat, and the import log names each dropped layer. Inputs with no Mikoto lobe ( such as a coat's own anisotropy or normal ) are logged when a document sets them.
- **Pattern nodes** map onto Mikoto's node library ( maths, vectors, mixing, conditionals, textures, geometry ). MaterialX's noise nodes map onto Mikoto's port of MaterialX's own noise, so patterns match other MaterialX renderers.
- **Node definitions** written in the document become material functions ( `<document>_<node>.mfunc` ). Library nodes with a node-graph implementation ( `place2d`, `checkerboard`, `ramp4`, the glTF image nodes, ... ) become shared functions in `MaterialX_Library/` beside the document, one file per typed definition ( `ND_ramp4_color3.mfunc` ), so imported graphs stay readable. A definition with pins functions cannot carry ( strings ) is expanded into the material instead. `hsvtorgb`, `rgbtohsv`, `ramplr` and `ramptb`, which the library implements only in shading languages, map onto Mikoto's own nodes ( HSV to RGB, RGB to HSV, Lerp ); `hextiledimage` reads as a plain repeating image.
- **Geometry spaces:** `position` and `normal` honour their `space` input. Object space ( MaterialX's default ) reads Mikoto's Object Position and Object Normal inputs, so 3D noise stays on a moving object; `model` space reads as object space, and object-space tangents as world space.
- **Uniform settings** ( fractal octaves, Worley's style, `extract`'s index ) resolve through constant nodes and graph inputs; only a value the graph computes falls back to the default, and is logged.
- **Color spaces** convert to Mikoto's linear Rec.709: sRGB, gamma 2.2/1.8/2.4 Rec.709, ACEScg, AP1, Adobe RGB and Display P3. Color images in sRGB use the sampler's decoding; other curves and primaries are added to the graph.
- **Parameters and variants:** node-graph inputs, and inputs a variant changes, become material parameters. Each variant becomes a material instance, `<document>_<material>_<variant set>_<variant>.mktmtl`.
- **Units:** OpenPBR emission in nits ( 1000 nits = strength 1 ) and thin-film thickness in micrometers ( converted to nanometers ).

## Lobes and layers

Mikoto's material model follows [OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/). These lobes render in raster and in the path tracer; the material inspector shows them under **Lobes**.

- **Diffuse roughness** ( `base_diffuse_roughness`, Standard Surface's `diffuse_roughness` ): the energy-preserving Oren–Nayar model, [EON](https://jcgt.org/published/0014/01/06/) ( Portsmouth, Kutz and Hill, 2025 ). Zero is Lambert; one gives the flat, chalky look of clay and plaster without losing energy.
- **Specular anisotropy** ( `specular_roughness_anisotropy`, Standard Surface's `specular_anisotropy` and `specular_rotation`, glTF's `anisotropy_strength` and `anisotropy_rotation` ): the highlight stretches along the first UV set's tangent, turned by the rotation. glTF's strength is matched by the ratio of the two roughnesses at the material's roughness.
- **Coat color, IOR and darkening**: the coat tints what lies under it, reflects by its own index ( OpenPBR's default 1.6 ), and darkens the base by the light it traps ( `coat_darkening`, one in OpenPBR; zero for glTF's clear coat ).
- **Transmission volume** ( `transmission_depth`, `transmission_color`, `transmission_scatter` and its anisotropy ): the color is what light keeps after the depth inside, and the interior scatters. A depth of zero makes the color a tint at the surface. The path tracer traces the volume; raster tints by its absorption.
- **Dispersion** ( OpenPBR's Abbe number and scale, Standard Surface's `transmission_dispersion`, glTF's `dispersion` ): the spectral path tracer splits light by wavelength ( Cauchy's equation through the Abbe number ); raster and RGB path tracing ignore it.
- **Subsurface radius** ( `subsurface_radius` and its scale ): the mean free path in scene units per channel, with `subsurface_color` as the volume's albedo ( van de Hulst's inversion ).
- **Thin walled**: glass becomes a thin shell. Thin-walled subsurface has no diffuse transmission in Mikoto: it scatters as a solid volume, and the import log says so.
- **Layers driven by a graph:** coat, transmission, sheen ( fuzz ) and thin-film weights may come from a node graph. They feed the Principled node's Coat Weight, Transmission, Sheen Weight and Thin Film Weight pins and vary per pixel; colors, roughness, IOR and thickness stay material properties. A variant can change these weights too.
- **Disney Principled** maps exactly where the models agree ( the specular amount, anisotropy's stretch, the quarter-strength coat ); its sheen and its diffuse subsurface are approximations, and logged.

## Image nodes

Each image sample keeps the document's `uaddressmode` and `vaddressmode` ( periodic, clamp, mirror, constant ) and `filtertype`. Clamp and mirror stay half a texel inside the edges, constant reads black outside the image ( not the node's `default` value, which is logged ), closest reads one texel, and cubic filtering reads as linear. The Sample Texture node shows the same settings.

## Exporting

Right-click a `.mktmtl` › **Export to MaterialX ( OpenPBR )** writes `<material>.mtlx` beside it as an OpenPBR surface with the graph that feeds it; **Export to MaterialX ( Standard Surface )** writes Autodesk Standard Surface instead. OpenPBR carries every lobe above; Standard Surface has no coat darkening and turns its anisotropy by an angle, so anything it cannot carry is listed in the log. Material functions the graph calls are written into the same document as MaterialX node definitions, so the stripes in station 8 survive the round trip.

- **Volumes:** a glass's attenuation color, distance and scattering export as `transmission_color`, `transmission_depth` and `transmission_scatter`; without a volume, the base color that tints Mikoto's glass becomes the transmission tint. Subsurface exports its mean free path as radius and scale.
- **Alpha mask:** MaterialX has no cutoff, so a masked material writes its opacity as `ifgreatereq( alpha, cutoff, 1, 0 )`. The importer recognises that pattern and reads it back as a mask.
- **Layer weights** a graph drives export as graph inputs of the weights.

**Validate MaterialX documents** does a full round trip for a folder. It imports every `.mtlx`, exports each result into `materialx-validation/`, checks the exported documents against MaterialX's library, and writes `materialx-validation.txt` with everything that was approximated. To see the round trip, run it a second time inside `materialx-validation/`, then open `Scene/Round_Trip.mktscn`: each plinth has the imported sphere at the bottom and the round-tripped one on top.

## Current limits

- One shading model per material: transmission, subsurface and coat do not stack.
- Only layer weights take a graph; a coat's color, a film's thickness or a volume's depth from a graph keeps its default ( logged ).
- No coat anisotropy or coat normal, and thin-walled subsurface is a solid volume. Anisotropy follows the first UV set's tangent, so OpenPBR's `geometry_tangent` is logged.
- Hair ( Chiang ) and unlit surface shaders are not imported; their materials keep Principled defaults ( logged ).
- Export writes surface materials only; volume shaders ( `volumematerial` ) have no Mikoto counterpart.

## Testing against real documents

`Assets/MaterialX_External` holds real-world sets for **Validate MaterialX documents**: physicallybased.info's 122 measured materials as OpenPBR, MaterialX's own example documents, and a `GPUOpen` folder for packages from [AMD's MaterialX library](https://matlib.gpuopen.com). Right-click empty space in one of its folders and choose **Validate MaterialX documents**; the report `materialx-validation.txt` lists everything approximated. Its README says where each set comes from.

## Stations

### Surface models

( `Surface_Models.mtlx` )

MaterialX describes surfaces with several shading models. Mikoto imports Standard Surface, OpenPBR, glTF PBR, UsdPreviewSurface and Disney Principled onto its Principled node, so the same look renders the same whichever model a file uses: compare along each column.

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

**Disney Principled**

- **Disney Principled red plastic**: Looks like the Standard Surface sphere in its column.
- **Disney Principled gold**: Looks like the Standard Surface sphere in its column.
- **Disney Principled glass**: Looks like the Standard Surface sphere in its column.
- **Disney Principled car paint**: A fainter coat than its column: Disney's clear coat is a quarter-strength layer.

### OpenPBR lobes

( `OpenPBR_Lobes.mtlx` )

OpenPBR builds a surface from layers ( lobes ). The second row adds OpenPBR's further lobes: rough diffuse, anisotropy, coat color, IOR and darkening, volumes, dispersion and subsurface radius. Compare each with the sphere named on its label.

**Base lobes**

- **Plain base ( reference )**: Gray, rough dielectric.
- **Metal**: Polished gold.
- **Transmission**: Green-tinted glass.
- **Subsurface**: A soft, waxy skin tone.
- **Coat**: Red under a glossy coat.
- **Fuzz ( sheen )**: Velvet: a soft rim on dark red.
- **Thin film 0.5 um**: Soap-bubble colors on a dark base.
- **Emission 1000 nits**: Glows orange at strength 1.

**Further lobes**

- **Diffuse roughness 1 vs Plain**: Flatter and chalkier than Plain: the rough diffuse ( EON ) lights the rim facing the sun more and the terminator less.
- **Anisotropy 0.9 vs Metal**: A highlight stretched along the UV direction, where Metal's is round.
- **Blue coat color vs Coat**: White seen through a blue coat: the coat tints what lies under it.
- **Coat IOR 2.5 vs Coat**: A brighter coat reflection than Coat, and a darker red under it ( coat darkening ).
- **Transmission depth + scatter vs Glass**: Path tracer: green and milky through its thickness, clearer at the thin edges. Raster tints it.
- **Dispersion vs Glass**: Spectral path tracer: rainbow fringes along the edges. Raster and RGB path tracing: plain glass.
- **Subsurface radius red vs Subsurface**: Path tracer: red light bleeds further than in Subsurface, green and blue stay near the surface.
- **Thin walled vs Subsurface**: Solid like Subsurface: Mikoto has no diffuse transmission for a thin shell ( logged ).
- **Coat IOR 2.5, darkening 0**: The same coat as Coat IOR 2.5 with the base as bright as Coat: darkening off.

### One shading model per material

( `Shading_Models.mtlx` )

A Mikoto material has one shading model. When a file asks for several, transmission wins over subsurface, which wins over coat. Sheen combines with any model.

- **Coat only ( reference )**: Red under a glossy coat.
- **Subsurface + coat**: Subsurface wins: the coat is not drawn, and the import log names it.
- **Transmission + subsurface + coat**: Transmission wins: plain glass; the log names the dropped subsurface and coat.
- **Transmission + sheen**: Glass with a pink sheen rim: sheen works with any model.

### Lobes driven by a graph

( `Graph_Lobes.mtlx` )

A graph can drive how much coat, transmission, sheen and thin film a surface has: Principled's weight pins. Their color, roughness, IOR and thickness stay material properties, so a thickness from a graph is logged and kept constant.

- **Coat = 1 ( reference )**: Glossy coat.
- **Coat from noise**: The coat comes and goes in soft blotches.
- **Transmission from noise**: Glass in blotches, opaque white between them.
- **Sheen from noise**: The pink sheen rim shows only in blotches.
- **Thin film thickness from noise**: One soap-bubble color: a thickness is still a constant ( logged ); only the weight takes a graph.
- **Thin film weight from noise**: Soap-bubble colors in blotches on a dark base.
- **Base color from noise**: Red and yellow blotches: graphs into base color, roughness, metalness, emission and normal work.

### Color spaces

( `Color_Spaces.mtlx` )

Colors convert from their color space to Mikoto's linear Rec.709 on import. Authored: one orange in each space. Reference: the same orange in lin_rec709. No conversion: the authored numbers read as linear. Unknown spaces are left as they are and logged.

**Authored**

- **srgb_texture**: The same orange as the middle row: converted on import.
- **g22_rec709**: The same orange as the middle row: converted on import.
- **rec709_display**: The same orange as the middle row: converted on import.
- **acescg**: The same orange as the middle row: converted on import.
- **g22_ap1**: The same orange as the middle row: converted on import.
- **adobergb**: The same orange as the middle row: converted on import.
- **lin_displayp3**: The same orange as the middle row: converted on import.
- **srgb_displayp3**: The same orange as the middle row: converted on import.
- **srgb_texture from its node graph**: The same orange: the constant inherits its node graph's color space.
- **studio_log ( unknown )**: An unknown color space is left as is ( logged ): it matches the No conversion sphere.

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

- **no conversion**: The same numbers without conversion: what you would get if the color space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the color space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the color space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the color space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the color space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the color space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the color space were ignored.
- **no conversion**: The same numbers without conversion: what you would get if the color space were ignored.
- **no conversion**: The same numbers without conversion.
- **no conversion**: The same numbers without conversion.

### Images

( `Images.mtlx` )

Image nodes become texture samples. Color images convert from their color space; data images are read linear. Each sample keeps its address modes ( periodic, clamp, mirror, constant ) and closest filtering.

**Color images**

- **srgb_texture ( reference )**: The chart as painted: gray steps and saturated patches.
- **raw**: Lighter and washed out: raw reads the file as linear data.
- **g22_rec709**: Almost the same as srgb_texture: a 2.2 curve in the graph.
- **adobergb**: More saturated patches: Adobe RGB's wider primaries.

**Other images**

- **3x tiling, clamp address**: The chart once in a corner, its edge texels stretched over the rest.
- **3x tiling, mirror address**: Repeats 3x3, every other copy flipped, so the copies meet without seams.
- **3x tiling, constant address**: The chart once in a corner, black elsewhere.
- **40x tiling, closest filter**: Sharp, pixelated patches: each sample reads one texel.
- **Roughness image**: Gold with alternating sharp and blurry stripes.
- **Normal map**: A grid of round bumps, lit from the sun's side.
- **camera_log ( unknown )**: Read as linear data like raw: unknown color spaces are logged.

### Noise nodes

( `Noise.mtlx` )

MaterialX's noise nodes import onto Mikoto's port of MaterialX's own noise, so patterns match other MaterialX renderers. An octave count from a constant or a graph input is resolved; only a computed one reads as 3.

- **noise2d ( UV x 8 )**: Soft blobs that follow the UVs.
- **noise3d**: Soft 3D blobs, continuous across the sphere.
- **fractal3d 5 octaves**: Detailed, cloudy.
- **cellnoise3d**: Hard-edged blocks of flat color, one random value per cell.
- **worleynoise3d distance**: Distance to the nearest cell point: dark centers, bright borders.
- **worleynoise3d solid**: Irregular flat cells.
- **fractal3d, octaves from a graph input**: As detailed as the 5-octave sphere or more: the count, 7, comes from the graph's 'detail' input and is resolved.

### Node definitions

( `Functions.mtlx` )

A node the file defines ( stripes ) becomes a material function, Functions_stripes.mfunc. Library nodes with a graph ( checkerboard, ramp4 ) become shared functions in MaterialX_Library/. hsvtorgb, rgbtohsv, ramplr and ramptb map onto Mikoto's own nodes.

- **stripes ( own definition )**: Red and white bands. Open the material: its graph calls Functions_stripes.mfunc.
- **stripes again, other inputs**: Thinner blue and yellow bands from the same function, with other inputs.
- **checkerboard ( library )**: A UV checkerboard. Its graph calls MaterialX_Library/ND_checkerboard_color3.mfunc, shared by every document in the folder.
- **ramp4 ( library )**: A four-corner gradient over the UVs, from MaterialX_Library/ND_ramp4_color3.mfunc.
- **hsvtorgb ( native node )**: Light blue ( hue 0.6, saturation 0.8, value 0.9 ): Mikoto's HSV to RGB node.
- **ramplr ( native nodes )**: Orange to blue across U: a lerp of the clamped U coordinate.
- **surface_unlit ( unsupported )**: Plain white-gray: surface_unlit is not supported, so the material keeps its defaults ( logged ).

### Variants and parameters

( `Variants.mtlx` )

Node-graph inputs, and inputs a variant changes, become material parameters. Each variant of 'Finish' becomes a material instance of Paint. Select a sphere and look at its parameters in the inspector.

- **Paint ( parent )**: Speckled red. Its parameters ( tint, grain, specular_roughness ) show in the inspector.
- **Finish: Cobalt**: Speckled blue: an instance of Paint that overrides tint.
- **Finish: Rough**: Speckled red, matte and finer: it overrides roughness and grain.
- **Finish: Lacquered**: Speckled green under a glossy coat: coat is a layer weight, so a variant can turn it on.

### Units and alpha

( `Units_and_Alpha.mtlx` )

OpenPBR measures emission in nits and thin film in micrometers; Mikoto converts both, so each pair matches. glTF alpha modes and opacity become masked or blended materials.

**Units**

- **Standard Surface emission 1**: Glows orange.
- **OpenPBR 1000 nits**: As bright as its left neighbor: 1000 nits is strength 1.
- **Standard Surface thin film 500 nm**: Soap-bubble colors.
- **OpenPBR thin film 0.5 um**: The same colors as its left neighbor: 0.5 um is 500 nm.

**Alpha**

- **glTF alpha mask**: Round, hard-edged holes: alpha mask with a 0.5 cutoff. Exported, it becomes ifgreatereq( alpha, 0.5, 1, 0 ) and imports back as a mask.
- **glTF alpha blend 0.4**: Translucent blue.
- **Standard Surface opacity 0.5**: Half-transparent orange ( blended ).
- **USD specular workflow**: Green plastic with a white highlight: the specular workflow is read as metallic-roughness ( logged ).

### Re-import

( `Reimport_Test.mtlx` )

Open Reimport_Test.mtlx in a text editor, change base_color and save. The Content Browser notices and imports it again; the swatch takes the new color.

- **Reimport_Test**: Edit its color in Reimport_Test.mtlx and save: the sphere follows.

The textures in `Assets/MaterialX/textures` ( color chart, roughness stripes, normal bumps, alpha cutout ) were generated for this project.
