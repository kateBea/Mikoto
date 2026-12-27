# Isla del bosque

Una isla de 10 kilómetros cuadrados: una cresta de 325 metros de altura, 6750 árboles, un lago, 22 km de carreteras y el mar alrededor. *Tanegashima Highlands* es la misma idea con cuatro veces su tamaño.

Pulsa Play y vuela. Una unidad es un metro.

## Estaciones

### El borde del prado

Hierba hasta los árboles. Crece en la GPU, 48 briznas por metro cuadrado, y deja paso a flores, arbustos y rocas.

### El lago

Agua tranquila que deforma el suelo que tiene debajo, con espuma en la orilla y dibujos de luz en el fondo.

### La carretera de la costa

Las carreteras son mallas que siguen el terreno, y la hierba no crece en sus arcenes.

### Las montañas

La forma sale de un mapa de alturas con crestas y valles desgastados. La roca, el suelo del bosque y la hierba se mezclan según la altura y la pendiente.

### Sobre el bosque

Cada abeto tiene el tronco y las agujas en un solo modelo. El motor dibuja versiones más simples cuanto más pequeños se ven, y al final imágenes de ellos. *Try it* muestra cuáles.

## Pruébalo en el editor

- Selecciona el paisaje: *Generar*, *Esculpir* y *Pintar*, en el panel Paisaje, trabajan sobre él, y sus capas están en el Inspector.
- El mapa de alturas es `Assets/Textures/Forest_Island_Eroded_Height.png`. Un valor de gris es una altura: -40 m el negro y 510 m el blanco.
- Selecciona un árbol, *Niveles de detalle*, *Tarjeta a lo lejos*: las imágenes que lo sustituyen a lo lejos. Se toman la primera vez que se abre la escena.
- Las nubes, el viento, la bruma y las dos aguas son actores propios.

## Créditos

- Abetos: [Realistic fir trees pack](https://sketchfab.com/3d-models/realistic-fir-trees-pack-lods-gameready-f58e8b6d733e4b0586e5b7db847b89e7) de LOLIPOP, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
- Otras plantas y rocas: `../Shared/Vegetation/Island/ATTRIBUTION.txt`.
- Suelo: [Forest Ground 01](https://polyhaven.com/a/forrest_ground_01) de Rob Tuytel, Poly Haven, CC0. Roca: Rock063, [ambientCG](https://ambientcg.com/view?id=Rock063), CC0.
- Mapa de alturas: `Assets/Textures/Forest_Island_Height.attribution.txt`.
- Inspirado en el [bosque](https://youtu.be/uR5EvBWxN14) de Toni Macaroni.
