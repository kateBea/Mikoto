# Reference Cornell Box

The classic test of diffuse light transport: colour bleeding from the red and green walls, soft shadows from the small ceiling light, and light reaching the ceiling only after bounces.

One scene unit is one metre; the box is 2 m wide. The walls are pure diffuse (no specular), with the albedos and the light radiance ( 17, 12, 4 ) of the RGB Cornell box in Bitterli's rendering resources.

Use it as a golden image (Rendering > Reference Renders): render 4096 spp or more with the path tracer and save it. Converged, the ceiling is lit only indirectly and the blocks pick up red and green on their sides.

References: [Cornell box data](https://www.graphics.cornell.edu/online/box/data.html), [Bitterli rendering resources](https://benedikt-bitterli.me/resources/).
