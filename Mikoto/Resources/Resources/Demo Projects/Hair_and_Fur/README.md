# Hair and Fur ( raster )

Strand hair drawn as camera-facing ribbons and lit with Karis' far-field hair model, self-shadowed through each groom's density grid, with the sun's cascades on top. The path-traced twin is Hair_and_Fur_PathTraced.

Stations, left to right ( a black wall explains each one ):

0. Intro: controls, and the fur you wear. The Xbot's body grows fur bound to its skin; it rides the animation and swings when you run or jump.
1. Guides and simulation: long hair on a mannequin inside a gusty wind area, with a warm back light. Guides integrate gravity and wind drag, then global shape, local shape, follow-the-leader length and head collision.
2. Melanin and colour: blond, brown, black, red ( pheomelanin ) and a dyed colour solved for absorption.
3. Curls, clumps, roughness: straight and shiny, wavy, tight curls, clumped and rough.
4. Fur on meshes: a simulated ginger ball, a short dark block with simulation off, and a long white ball.
5. Level of detail: the same groom at 6 to 51 m down the row on the right. Far strands are thinned with a prime stride and widened to keep their coverage; sub-pixel strands are dithered.

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets. The character controller, orbit camera and foot placement are the demos' shared ThirdPersonPlayer behaviour.

Every groom is a Hair and fur component; select one to change its shape, appearance, simulation and level of detail live. Character model attribution is in Assets/Models/Character/license.txt.
