# Geometría virtual

Cuatrocientos dragones de 871.000 triángulos cada uno, y una arboleda con cada hoja modelada: quinientos millones de triángulos, y la imagen tiene unos pocos millones.

Pulsa Play y vuela. *Virtual geometry* la apaga y la enciende, y *Dragons* elige cuántos hay.

## Estaciones

### Un dragón

Vuela hasta una escama de su cuello. El modelo tiene 871.306 triángulos, y cerca del ojo están todos. No ayuda ningún mapa de normales.

### El ejército

Cada dragón está cortado en grupos de unos cien triángulos, y en otros más gruesos para verlo de lejos. La tarjeta gráfica elige los grupos cuyo error es menor que un píxel, así que un dragón del fondo gasta unos cientos de triángulos.

### Entre las filas

Lo que está detrás de otra cosa se omite grupo a grupo, no dragón a dragón.

### Lo que se dibuja

Pon *Shown* en *Clusters*, *Cluster levels* o *Triangles* y vuela hacia atrás. El dibujo en la pantalla mantiene su tamaño: esa es toda la idea.

### La arboleda

Sesenta y cuatro árboles de 2,4 millones de triángulos cada uno, con cada hoja modelada. Un árbol es un tronco y 720 ramas, pero solo se guardan cuatro ramas: el archivo ocupa menos de un megabyte. Cada árbol es un objeto para la madera y otro para las hojas.

### Copas lejanas

Sube y aléjate con *Clusters* a la vista. Los triángulos simplificados perderían hoja tras hoja hasta dejar las copas peladas. Desde unos 50 metros, los vóxeles toman el relevo: cada uno guarda un triángulo por todas las hojas que contiene y cubre más o menos un píxel.

## Usarla con tus propios modelos

Activa **Geometría virtual** en los ajustes de importación de un modelo ( `dragon.gltf.mktimport` es el de este ). La importación tarda más y el modelo ocupa sitio en el disco; los grupos más finos solo se leen de allí cuando algo se acerca.

Está hecha para cosas detalladas que mantienen su forma: estatuas, rocas, edificios. El cristal y los personajes usan niveles de detalle. *Level of detail* fija el error en píxeles para ambos.

### Plantas

Modela una rama una vez y colócala muchas veces: en Blender, duplícala con Alt+D para que todas las copias compartan una malla. Exporta el árbol como glTF y activa **Bloques de construcción**, debajo de *Geometría virtual*, al importarlo. Las hojas pueden estar modeladas o recortadas de una textura. Para plantas al viento, activa *También plantas que se mecen* en los ajustes del renderizador.

Necesita Vulkan o D3D12. En los demás casos, el mismo modelo se dibuja con sus niveles de detalle.

## Créditos

Dragón: Stanford Computer Graphics Laboratory, [The Stanford 3D Scanning Repository](https://graphics.stanford.edu/data/3Dscanrep/), a través del [archivo de Morgan McGuire](https://casual-effects.com/data/). El árbol es del propio Mikoto.
