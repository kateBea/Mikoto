# Noise

`SpatiotemporalBlueNoise.bin` holds 64 slices of 128 x 128 blue noise, one byte a texel, x fastest, then
y, then the slice; no header. Every value appears 4096 times. A slice is blue noise across the
screen, and one texel followed over the slices is blue noise too, so a filter that averages frames
sees well-spread samples. All three axes tile.

Made for Mikoto with the void-and-cluster method, where two texels repel each other only within one
slice or at one pixel, with a Gaussian of sigma 1.9:

- Ulichney, "Void-and-cluster method for dither array generation", 1993
- Wolfe, Morrical, Akenine-Moller and Ramamoorthi, "Spatiotemporal Blue Noise Masks", EGSR 2022

Read by the cloud march ( `Clouds_Common.slang` ).
