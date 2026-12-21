# Reference Veach MIS

Eric Veach's test of multiple importance sampling (thesis, 1997, figure 9.2). Four metal plates, from nearly a mirror (top) to glossy (bottom), reflect four emissive spheres of the same power whose radii grow from 3 cm to 90 cm, so the small ones are much brighter.

- Sampling only the lights is noisy on the smooth plates reflecting the large lights.
- Sampling only the BSDF is noisy on the rough plates reflecting the small lights.
- Multiple importance sampling renders every highlight cleanly: any noisy cell points at a broken weight.

Plate roughnesses are GGX alpha 0.005, 0.02, 0.05 and 0.1 as in Mitsuba's version; light radiances follow 1 / r², 800 at the smallest. A dim area light lights the backdrop.

References: [Veach thesis, chapter 9](https://graphics.stanford.edu/papers/veach_thesis/), [PBRT 13.4](https://pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/Path_Tracing).
