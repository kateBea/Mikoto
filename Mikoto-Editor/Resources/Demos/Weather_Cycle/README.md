# Weather

A street, a field and a lake, and all the weather there is: rain that fills puddles, snow that covers roofs, fog, and thunder that comes after its lightning.

Press Play and walk with WASD from the street to the lake. Choose the *Weather* under *Try it*, or let it change by itself.

## Stations

### The street

Choose *Downpour* and wait. First the ground gets dark, then puddles grow in its hollows, with rings from the drops. In *Clear* weather it dries again, puddles last. The lamps come on when it gets dark.

### Under the roof

No rain falls here, and the ground stays dry: the engine looks at the scene from above and knows what is covered. Drops run off the edge of the shelter's roof.

### The field

In *Snow*, look at the grass and the trees: snow lies on what faces up and leaves the undersides free. Wind bends the grass, and takes rain and snow along with it.

### The lake

Rain draws rings on the water. In a *Thunderstorm*, count from the flash to the thunder: three seconds are a kilometer, as outside.

## How it works

- One **Weather** component for the whole world has the state: rain in millimeters per hour, temperature, how far you can see, and lightning. Below 0 °C it snows. A second one with a box gives a valley or a room its own weather.
- `WeatherCycle.cs` calls `Weather.TransitionTo` with one of the ten presets and a time.
- The ground follows by itself. *Ground speed* on the component sets how fast: here an hour passes in 15 seconds.
- Scripts can ask for the weather anywhere: `Weather.IsSheltered`, `GetWetnessAt`, `GetSecondsToThunder`.

## Credits

Trees and grass: `../Shared/Vegetation/Island/ATTRIBUTION.txt` and `../Shared/Vegetation/Meadow`.
