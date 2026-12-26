# Video Neighborhood

A small town of houses, apartments and an open-air cinema where eleven screens play videos, each with its sound, and light what is around them.

Press Play and walk with WASD. **I** turns the placing of feet on steps off and on.

## Stations

### The first house

Five screens on two floors: a projector and a living-room set downstairs with viewers in front of them, one in the kitchen, and two desks upstairs. Go in: sound gets louder as you come near.

### The second house

One very large television. The floor and the walls take on its colors, because the light next to it reads the picture that plays now.

### The third house

A cinema of its own, with projector and curved screen.

### The apartments

Two buildings with two furnished homes each, an outside staircase, and a set in the lounge downstairs.

### The open-air cinema

Benches before a large screen. Come back with the menu's quality on *Low* and *Ultra* to compare reflections on the paving.

### The billboard

A commercial above the street, bright enough to light the pavement in daylight.

## How it works

- Screens are meshes whose material glows with the video. A rectangle light beside each has the screen as its **Emission source**, so its light has the picture's colors. *Material emission* off gives it one color.
- Ten people walk three routes, stop at screens and step around each other: `VideoTownRoutes.cs` has the points, and each person's Inspector the route and speed.
- Leaves fall in six gardens from one effect, `Assets/Particles/Falling leaves.mktpart`.
- Shiny floors reflect the screens with **Stochastic screen-space reflections** ( Renderer panel ).

## Credits

- [Low Poly House Interior](https://sketchfab.com/3d-models/low-poly-house-interior-62b1714ef66f4e0d9f42dcd12efb3f52) by Paolo Mercogliano, [CC BY 4.0](http://creativecommons.org/licenses/by/4.0/)
- [Modern apartment interior](https://sketchfab.com/3d-models/modern-apartment-interior-400c9069181a4342a7142433dfa3466e) by Katydid, CC BY 4.0
- [Generic white digital Projector](https://sketchfab.com/3d-models/generic-white-digital-projector-0a314ba660ee405db0df4e0c422fcd12) by assetfactory, [Sketchfab Standard](https://sketchfab.com/licenses)
- [Basic PC Monitors](https://sketchfab.com/3d-models/basic-pc-monitors-58a2dba70e4f4752962ee98a9d6827be) by Sousinho, CC BY 4.0
- [Retro TV](https://sketchfab.com/3d-models/retro-tv-6805b862171343cba7ba261ff10579f9) by ItsRobin, CC BY 4.0
- [TV](https://sketchfab.com/3d-models/tv-1b7eff20a86b4cc692bc4222ac1ac252) by CN Entertainment, CC BY 4.0
- [Xbot multiple animations](https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf) by nitwit.friends, CC BY 4.0
- [Scanned Plants and Grass](https://sketchfab.com/3d-models/scanned-plants-and-grass-free-download-d0fbc8fecfbb40bf9029bc97b6e9e122) by Kless, CC BY 4.0
- [Realistic Vine plants](https://sketchfab.com/3d-models/realistic-vine-plants-3d-model-free-d7a591201b904a66a114ebb9347bc6b8) by iGauravRajput, CC BY 4.0
- [Lemon Leaf](https://sketchfab.com/3d-models/lemon-leaf-0ecdce2705c649638c7d4d791899e1bd) by YouniqueĪdeaStudio, CC BY 4.0
- Sky: Farm Field, pure sky, Poly Haven, CC0. Font: JetBrains Mono, SIL Open Font License.
- Bricks and grass: `Assets/Textures/Brick_Credits.txt` and `Grass_Credits.txt`. The recordings were supplied by the project's owner.
- Reflections after [Frostbite, Stochastic Screen-Space Reflections](https://advances.realtimerendering.com/s2015/Stochastic%20Screen-Space%20Reflections.pptx) and [AMD FidelityFX SSSR](https://github.com/GPUOpen-Effects/FidelityFX-SSSR).
