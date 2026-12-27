# Materiales ópticos

Vidrio, agua, diamante, piel, leche, metal y niebla en una mesa, cada uno con valores medidos.

Pulsa Play y vuela. La mesa mide más o menos un metro de ancho, y la imagen se limpia mientras la cámara está quieta.

## Estaciones

### Refracción

Aire, agua, hielo, cuarzo, vidrio, zafiro y diamante, ordenados por cuánto doblan la luz, ante una pared a cuadros. Además, cada uno separa un poco los colores. **Spectral path tracing**, en los ajustes del renderizador, lo muestra.

### Piel, mármol y leche

La luz entra, se dispersa y sale por otro sitio. Las láminas de delante tienen 2 mm de grosor y están iluminadas por detrás, así que ves lo que pasa a través.

### Vidrio rugoso, absorbente y fino

Una superficie rugosa difumina lo que hay detrás. La bola del centro quita color por el camino. La lámina de la derecha es tan fina que no dobla nada.

### Metales

Oro, cobre, plata y aluminio a partir de sus constantes ópticas medidas. El ráster los muestra con una fórmula más simple. El cubo azul del final no recibe ninguna luz.

### Niebla con una luz dentro

Una caja de niebla con una lámpara pequeña dentro. Su vidrio tiene la misma densidad que el aire, así que solo ves la niebla.

### Sombras de contacto

Un bloque en una esquina. La imagen *Oclusión ambiental* de la vista muestra cómo la esquina se oscurece hacia su borde.

## Pruébalo en el editor

- Selecciona una bola y abre su material: todos son OpenPBR Surface.
- La lámpara, el sol y la luz puntual tienen un tamaño. Hazlos más pequeños para tener sombras más duras.
- *Recorrido por OpenPBR* muestra cada parámetro por separado.

## Fuentes

PBRT: [vidrio](https://pbr-book.org/4ed/Reflection_Models/Dielectric_BSDF), [piel y leche](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.h), [cómo se extiende la luz](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.cpp) y [los valores medidos](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/media.cpp). Fuente: Open Sans, SIL Open Font License.
