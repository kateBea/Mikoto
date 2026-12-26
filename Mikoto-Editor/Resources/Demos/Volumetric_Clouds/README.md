# Volumetric Clouds

Clouds to fly through: a field of cumulus, a storm with lightning, shapes baked by a small fluid simulation, and one that an object pushes aside.

Press Play and fly; Shift makes you faster.

## Stations

### Cumulus field

Each cloud grows from a seed: a cone of lobes, eaten into by noise. Fly in: the detail keeps getting finer.

### Storm bank

A wide, dark cloud. Lightning flashes inside it and lights it from within.

### Baked updraft

Hot air rising, simulated once and kept as a grid. It moves with the wind, but nothing is simulated while you play.

### Baked bank

Low, wide stratocumulus, made the same way.

### Shadows

A ridge and a flat plate throw their shadows onto the clouds. The amber point and the blue spotlight have shadows inside the cloud, too.

### Interaction

A ball inside a cloud pushes it away and leaves a wake. Move *Cloud interaction* in the Scene.

## Try it in the editor

- A cloud's actor has its place, size and wind; its **Volume material** has density, scattering and erosion.
- *Cloud shape bake* in the material runs the fluid simulation in the background. Save the material to keep the result.
- **Renderer > Volumetric clouds** has resolution, steps and debug views for density, distance and steps.

Eight clouds of their own can be active at once.

## Sources

[Nubis Cubed](https://www.guerrilla-games.com/read/nubis-cubed) by A. Schneider, Guerrilla: the ideas of baked distances and layered noise are from there. The data and the code here are Mikoto's own.
