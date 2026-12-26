# Mesh Volumes

Smoke and mist in the shape of a mesh: three bunnies, a teapot with mist in its walls, and a knot.

Press Play and fly. The gallery is path traced and clears up while the camera rests.

## Stations

### Soft

Light that enters goes on in every direction alike. It looks like steam. Density 0.65.

### Smoke

This one swallows more light than it passes on, so it is dark. A second grid breaks up its density.

### Amber

It takes out blue and lets red through, so the thick parts turn orange.

### Hollow teapot

The mist is only inside the teapot's walls, because the model has walls. It needs twelve times the density to show.

### Blue knot

A knot made by a formula, 128 cells wide. The bunnies and the teapot have 160.

## Try it in the editor

Select a volume and open its material: absorption, scattering, density and where the light goes ( *Anisotropy* ). In *Cloud authoring* the *Closed mesh* layer names the model; **Bake cloudscape** fills it again.

## Credits

- Bunny: [Stanford Computer Graphics Laboratory](https://graphics.stanford.edu/data/3Dscanrep/). Free for research and for passing on with this note; commercial use needs their permission.
- The Utah teapot. The knot and the gallery are made for this demo.
- Font: Rajdhani, SIL Open Font License ( `Assets/Fonts/OFL.txt` ).
- After Alex Tardif, [GPU Tracing Participating Media](https://alextardif.com/ParticipatingMedia.html), and [PBRT](https://pbr-book.org/4ed/Volume_Scattering/Media).
