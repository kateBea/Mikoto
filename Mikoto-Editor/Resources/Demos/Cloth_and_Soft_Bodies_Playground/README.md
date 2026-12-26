# Cloth and Soft Bodies

Five flags in the wind, four tablecloths, two cloths over spheres and two soft balls, all simulated by Jolt.

Press Play and fly along the plaza.

## Stations

### Flags

Flags of 6 by 4 meters on 14 meter poles: Spain, Japan, France, Germany and Italy. Only the seam at the pole is held. The rest moves by the **Wind area** over the plaza, whose gusts travel from one flag to the next.

### Tablecloths

Ivory cotton, blue linen, a coral square and a soft teal cloth. Nothing holds them: weight and friction keep them on their tables, so they can slide off.

### Drapes

The same cotton falls over a sphere twice and finds its folds by itself.

### Soft bodies

Two balls filled with air. The left one has little pressure and sags, the right one is tight and bounces.

## Try it

- Select *Plaza wind* and change gusts and direction while it plays.
- Select a cloth: weight, stretch, bend and damping are in the Inspector.
- The dot overlay on a selected cloth shows its points; the held ones stand out.

A cloth doesn't collide with itself, so folds pushed together by strong wind can pass through each other.

## Credits

- Flags: [Flagpedia](https://flagpedia.net/download/api), from Wikimedia Commons ( [Spain](https://commons.wikimedia.org/wiki/File:Flag_of_Spain.svg), [Japan](https://commons.wikimedia.org/wiki/File:Flag_of_Japan.svg), [France](https://commons.wikimedia.org/wiki/File:Flag_of_France.svg), [Germany](https://commons.wikimedia.org/wiki/File:Flag_of_Germany.svg), [Italy](https://commons.wikimedia.org/wiki/File:Flag_of_Italy.svg) ).
- Fabric: [Fabric Pattern 07](https://polyhaven.com/a/fabric_pattern_07) by Rob Tuytel, Poly Haven, CC0.
- How Jolt builds cloth: [SoftBodyCreator.cpp](https://github.com/jrouwe/JoltPhysics/blob/master/Samples/Utils/SoftBodyCreator.cpp).
