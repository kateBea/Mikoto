# Hair and Fur ( path traced )

Every strand is traced as two crossed triangle strips ( DOTS ) and shaded with the Chiang hair BSDF ( PBRT v4 HairBxDF ). Moving hair restarts accumulation: pause Play, or turn simulation off on a groom, for a converged image. The raster twin is Hair_and_Fur.

Stations, left to right ( a black wall explains each one ):

0. Intro: controls, and the fur you wear. The Xbot's body grows fur bound to its skin; it rides the animation and swings when you run or jump.
1. Guides and simulation: long hair on a mannequin inside a gusty wind area, with a warm back light. Guides integrate gravity and wind drag, then global shape, local shape, follow-the-leader length and head collision.
2. Melanin and colour: blond, brown, black, red ( pheomelanin ) and a dyed colour solved for absorption.
3. Curls, clumps, roughness: straight and shiny, wavy, tight curls, clumped and rough.
4. Fur on meshes: a simulated ginger ball, a short dark block with simulation off, and a long white ball.
5. Traced strands: how the strips are built from the simulated points and how h, the offset across the fibre, comes from the hit. Strand counts are lower than in the raster twin, since every traced strand costs two strips of ray-tracing memory.

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets. The character controller, orbit camera and foot placement are the demos' shared ThirdPersonPlayer behaviour.

Every groom is a Hair and fur component; select one to change its shape, appearance, simulation and level of detail live. Character model attribution is in Assets/Models/Character/license.txt.
