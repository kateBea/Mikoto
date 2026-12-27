# Recorrido por OpenPBR

Todos los parámetros de OpenPBR Surface, el único modelo de material de Mikoto, con una fila para cada uno. Una fila recorre su parámetro de izquierda a derecha; lo demás queda en los valores por defecto de la especificación, así que cada fila muestra lo que hace ese único control.

Pulsa Play y vuela a lo largo de los cuatro paneles.

## Estaciones

### Base y especular

Base_metalness (cobre), specular_roughness, base_diffuse_roughness (EON), specular_ior sobre una base negra, specular_weight, specular_color en un metal (el tinte de borde F82 de OpenPBR).

### Anisotropía y capa transparente

Specular_roughness_anisotropy, coat_weight, coat_roughness sobre metal, coat_color, coat_darkening, coat_ior.

### Pelusa, transmisión y lo demás

Fuzz_weight, fuzz_roughness, transmission_weight, transmission_depth, subsurface_weight, thin_film_thickness.

### Emisión y dispersión

Emission_luminance en nits (10.000 nits equivalen a 1), y dispersion_scale, que solo se ve con el trazado de rutas espectral.

## Para qué sirve

Úsalo para comparar los renderizadores: el ráster aproxima la BSDF del trazador de rutas con las mismas tablas de energía, así que las filas deberían verse igual en ambos. Rendering > Reference Renders puede guardar una imagen de referencia y medir la diferencia con FLIP.

Cada material es un material OpenPBR sencillo: abre uno en el editor de materiales para ver el parámetro que recorre.

## Fuentes

[Especificación de OpenPBR Surface](https://academysoftwarefoundation.github.io/OpenPBR/), [Adobe openpbr-bsdf](https://github.com/adobe/openpbr-bsdf).
