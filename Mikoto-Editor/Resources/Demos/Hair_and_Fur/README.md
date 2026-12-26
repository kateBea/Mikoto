# Hair and Fur

Strand hair drawn as camera-facing ribbons and lit with Karis' far-field hair model, self-shadowed through each groom's density grid, with the sun's cascades on top. *Renderer* under *Try it* switches to path tracing, where every strand is traced as two crossed strips and lit with the Chiang hair model. Moving hair starts the traced picture over, so turn a groom's simulation off, or pause, for a clean one.

## Stations

### Guides and simulation

A gusty wind area blows over this head ( WindAreaComponent ).

Each guide takes a Verlet step under gravity and drag toward the wind, a = g + k ( w - v ). Then, per constraint iteration:

- global shape pulls points near the root toward the pose
- local shape keeps each segment's bend relative to its parent
- length follow the leader ( Mueller et al. 2012 )
- collision the head's sphere

The first two points stay pinned to the scalp.

Followers add their guide's displacement to their own pose. Inspector: Hair and fur > Simulation ( stiffness, damping, wind ).

### Melanin and color

Fibres absorb light by their melanin ( d'Eon et al. 2011 ):

- sigma_a = eumelanin ( 0.419, 0.697, 1.37 ) + pheomelanin ( 0.187, 0.4, 1.05 ) per unit radius

Low eumelanin gives blond, high black; pheomelanin turns red.

Or pick a color: sigma_a is solved from it and the azimuthal roughness ( Chiang et al. 2016, eq. 9 ).

The raster model uses the single-pass color C = exp( -4 sigma_a ): TT ~ C^( 0.5 ... ), TRT ~ C^( 0.8 / cos theta_d ), R stays white.

### Curls, clumps, roughness

Procedural grooms ( Hair and fur > Shape ):

- curl radius and turns wind a helix around each strand
- clumping gathers tips toward their clump's guide
- droop falls with gravity, frizz bends every segment

Longitudinal roughness beta_m widens the highlights along the fibre ( 0.12 sharp, 0.5 soft ); azimuthal roughness beta_n spreads light around it. The cuticle tilt alpha ( 2 degrees ) shifts R toward the root and TRT toward the tip: two separate highlights.

Imported grooms: double-click an .abc in the Content Browser ( Alembic curves -> .mkgroom ), then drag it onto a groom.

### Fur on meshes

Fur grows from the entity's mesh ( source: Fur on mesh ): roots spread by triangle area, growing along the interpolated normal, one guide per clump.

On a skinned mesh ( you ) each guide root is bound to its nearest skinned vertex's four strongest joints; every frame the root frame is the linear blend of their palette matrices.

Self-shadowing: each groom splats its strands' projected area into a 32^3 grid; light is attenuated by marching through it, so the inside of the fur stays dark.

### Level of detail

Look down the row on the right: the same groom at 6 to 51 m.

Once a strand projects thinner than 1/4 pixel ( strand pixels ), only a fraction f of the strands is drawn, picked by a prime stride so they spread over the whole groom, each 1 / f wider: the projected coverage stays the same ( Huang et al. 2025, UE5 groom LOD ). Strands thinner than a pixel are drawn one pixel wide with their coverage as opacity, blended without sorting ( weighted blended OIT, McGuire and Bavoil 2013 ).

Inspector: Hair and fur > Level of detail.

## Controls

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets. The character controller, orbit camera and foot placement are the demos' shared ThirdPersonPlayer behaviour.

Every groom is a Hair and fur component; select one to change its shape, appearance, simulation and level of detail live. Character model attribution is in Assets/Models/Character/license.txt.
