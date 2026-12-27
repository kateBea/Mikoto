# Tierras altas de Tanegashima

Una isla de 40 kilómetros cuadrados: montañas, 27.000 árboles, un lago, carreteras y el mar alrededor. También es con lo que se mide el renderizador de Mikoto.

Pulsa Play y vuela. Una unidad es un metro.

## Estaciones

### El borde del prado

Aquí empiezan las mediciones. Todo lo que hay hasta el horizonte es geometría real o una imagen hecha a partir de ella.

### El lago

Agua tranquila con espuma en la orilla. Deforma el suelo que se ve a través de ella.

### La carretera de la costa

Las carreteras son mallas puestas sobre el terreno, con un arcén que esconde la unión.

### Las montañas

El punto más alto de la isla. Su forma sale de un mapa de alturas de 1025 por 2049 puntos, con crestas y valles desgastados.

### Sobre el bosque

Desde aquí, la mayoría de los árboles mide unos pocos píxeles. Esos son tarjetas: cada una muestra las tres más cercanas de las 256 imágenes de su árbol. *Try it* tiene los demás interruptores que hacen esto barato.

## Pruébalo

- **Virtual geometry** dibuja los troncos y las rocas con grupos de triángulos que se ajustan a su tamaño en pantalla.
- **Level of detail** es el error en píxeles: con 4 ves lo que ahorra, con 1 no deberías verlo.
- **Triangles**, en la vista de la imagen, muestra lo que se dibuja de verdad.

Las imágenes de los árboles se toman la primera vez que se abre la escena en el editor. Tarda un momento por cada tipo de árbol, y el editor se puede seguir usando. Para comparar, selecciona un árbol y apaga *Tarjeta a lo lejos* en *Niveles de detalle*.

## Créditos

- Abetos: [Realistic fir trees pack](https://sketchfab.com/3d-models/realistic-fir-trees-pack-lods-gameready-f58e8b6d733e4b0586e5b7db847b89e7) de LOLIPOP, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
- Otras plantas y rocas: `../Shared/Vegetation/Island/ATTRIBUTION.txt`.
- Suelo: [Forest Ground 01](https://polyhaven.com/a/forrest_ground_01) de Rob Tuytel, Poly Haven, CC0.
- Mapa de alturas: `Assets/Textures/Tanegashima_Mountain_Height.attribution.txt`. Las montañas son inventadas; la isla real es más llana.
- Inspirado en el [bosque](https://youtu.be/uR5EvBWxN14) de Toni Macaroni.
