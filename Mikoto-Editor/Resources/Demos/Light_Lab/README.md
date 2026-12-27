# Light Lab

Lamps with the numbers that are printed on their boxes: lumens, kelvins, beam angles and the shape of their light.

Press Play and walk with WASD. *Warmth* sets the color of all white lamps, in kelvins.

## Stations

### Lumens

How much light a lamp gives off in all: a candle has 12, an old 60 watt bulb 800, a car's high beam 2,000. Twice the lumens isn't twice as bright to the eye, which is why the last two look closer than the first two.

### Size

The same 900 lumens from a bulb of 4 cm, 20 cm and 50 cm. The larger the lamp, the softer the shadow on the wall, and the wider the highlight on the white knob.

### Beams

Three spotlights of 1,500 lumens each. A narrow beam puts the same light on a smaller spot, so it is much brighter there. The right one starts to fade at half its angle.

### Profiles

Real lamps have reflectors, so they throw more light one way than another. Makers measure it and give away the result as an IES file. Here are three close to a wall.

### Shapes

A panel, a tube and a ball that shine from their whole surface. Look at the black balls: each highlight has the shape of its lamp.

### Out into the sun

In here a white wall gets 100 lux; outside it gets 100,000. Walk out through the gap on the left: for a moment you see only white, then the camera's exposure settles, as eyes do. Going back in takes longer.

## Measure it

In the editor:

- **Light meter** ( the viewport's view settings ): the brightness under the mouse in nits, and the light that falls on it in lux.
- **Exposure in false colors** ( render output ): one color for each stop. Middle grey is green, what is about to burn out is orange or red.
- **Hold back highlights** and **Lift shadows** ( the camera's exposure ): stand in the hall and look out through the gap. With *Hold back highlights* at 0.5 the hall and the yard both show.

## Units

| | Unit | For |
|---|---|---|
| Luminous power | lumen | bulbs, spotlights: all the light they give |
| Luminance | nit | screens, panels, glowing materials: how bright a surface looks |
| Illuminance | lux | the sun: how much arrives on the ground |

Select a lamp in the editor: the Inspector has its power, size, range and profile. Drop an `.ies` file from a maker's website on *IES profile*.
