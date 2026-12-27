# Referencia: horno blanco

La prueba de energía habitual. Doce esferas blancas (todos los colores a 1) flotan en una caja cerrada cuyas paredes emiten radiancia 1 y no reflejan nada. Según la física, cada esfera devuelve exactamente la luz que recibe, así que en un renderizador correcto desaparece en el fondo uniforme.

- Más oscura que el fondo: el material pierde energía (las microfacetas de dispersión simple pierden la luz que rebota entre facetas; se nota más en las superficies rugosas).
- Más clara: el material crea energía.

Una esfera por combinación de lóbulos de OpenPBR. Fila de arriba, desde la izquierda: difuso, difuso rugoso (EON), dieléctrico satinado, metal rugoso, metal liso, difuso con capa. Fila de abajo: metal con capa, pelusa, vidrio, vidrio rugoso, vidrio de pared fina, película fina. Trazado de rutas con 64 rebotes; mira la imagen acumulada con una exposición que deje las paredes en gris medio.

La compensación de energía de OpenPBR mantiene cada esfera a unos pocos puntos porcentuales del fondo; las que tienen capa y película fina pueden notarse un poco en ángulos rasantes, como en la implementación de referencia.

El proyecto trae su referencia: References/Reference_White_Furnace.exr (1280 x 720) es la respuesta analítica, radiancia 1 en cada píxel. En Rendering > Reference Renders, a 1280 x 720, Start render mide el trazador de rutas contra ella y Compare raster mide el ráster; el mapa de error de FLIP muestra qué esfera gana o pierde energía.

## Fuentes

[OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/), [Adobe openpbr-bsdf](https://github.com/adobe/openpbr-bsdf).
