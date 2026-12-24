# Perceptual Lightness

Saturated colours look brighter than their luminance says. Auto exposure can meter that perceived lightness instead of luminance, and this project shows the difference.

Open `Scene/Perceptual_Lightness.mktscn` and press Play.

## Keys

- **1** to **3** cut to a view.
- **L** switches auto exposure between luminance and perceived lightness. Exposure settles in about a second.

## Views

1. **Equal luminance**. Eight glowing panels and the wall behind them all have the same luminance. The number under a panel is how many times brighter Mikoto's model says it looks than a grey of that luminance.
2. **Neon room**. A neutral room lit only by blue, magenta and violet tubes. With **L** the picture gets darker, because the colours count for more.
3. **The same room, white light**. Everything is the same but the light's colour. **L** should change nothing here.

## Render outputs

In the view's render output list:

- **Luminance** shows view 1 as one flat grey: every panel disappears into the wall.
- **Lightness** shows the panels standing out, blue most.
- **Lightness difference** is black where the two agree, then orange, then white where colours look much brighter. View 3 is black.

In the final image the panels don't have exactly the same luminance, because tone mapping changes each colour a little.

## The setting

Select *Camera / LightnessMeter* and open *Auto exposure* in the Inspector: **Perceived lightness** goes from 0 ( luminance, the default ) to 1. Outside Play the Scene view uses the same setting. In Play, **L** turns on the post-process volume *Perceived lightness metering*, which has the same settings with the slider at 1.
