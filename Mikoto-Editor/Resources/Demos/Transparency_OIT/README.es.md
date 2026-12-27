# Transparencia ( independiente del orden )

Transparencia independiente del orden para toda la escena, con AVBOIT. El proyecto empieza en Order independent; cambia el panel del renderizador > Transparency > Method a Sorted para comparar.

## Estaciones

### Cristales que se cruzan

Tres cristales de color se atraviesan. Ordenar dibuja objetos enteros de atrás adelante, así que donde se cruzan siempre hay uno mal, y el orden salta al caminar alrededor.

Con la cuadrícula, cada píxel se mezcla según la profundidad dentro de la celda, así que las líneas de cruce se quedan en su sitio desde todos los lados. Camina alrededor.

### Vidrio dentro de vidrio

Una caja transparente contiene una esfera ámbar, que contiene un cubo violeta. Cada superficie se ve a través de las que la rodean: ordenar objetos por su centro no puede ordenar superficies que comparten uno.

El color queda separado por canal ( Transparency > Colored ): apágalo para ver la alternativa de un solo canal.

### Humo a través del vidrio

Humo simulado en la GPU sube a través de un estante de vidrio y entre cristales tintados. Las partículas se escriben en la misma cuadrícula que las mallas, así que el estante tapa el humo solo donde está delante, nunca como un objeto entero.

Las chispas aditivas se dibujan después de resolver, atenuadas por la transmitancia que tienen delante.

### Cerca y lejos

Mira a lo largo de la fila: ocho cristales de 2 a 56 m. Las capas se reparten de forma logarítmica, así que los cristales cercanos tienen capas finas y los lejanos comparten otras más anchas; solo se integran las capas ocupadas.

Transparency > Maximum distance termina la cuadrícula; más allá, las superficies mezcladas caen en la capa más lejana. Con menos capas ( Slices ), los cristales vecinos se funden antes.

### Vidriera

Doce cristales de color en un marco, ante un tablero blanco. La luz que cruza dos cristales multiplica sus colores; el tablero de detrás recibe el producto de todos los que tiene delante.

Debug view > Transmittance muestra la cuadrícula integrada: blanco es claro, y los colores son lo que sobrevive al cruzar la pila.

### Pelo, humo y vidrio

El pelo usa la misma cuadrícula: su cobertura es su opacidad. Un cristal ahumado está delante de la cabeza y una columna de humo sube por detrás, y cada capa se queda en su sitio.

Antes de esta cuadrícula, el pelo tenía su propia mezcla ponderada, que no podía ordenarse frente al vidrio ni las partículas.

## Controles

Pulsa Play y haz clic en Game. WASD camina respecto a la cámara, Shift corre, Espacio salta, el botón derecho gira la vista, la rueda acerca y R reinicia. El cielo es el HDR de día de Animation Playground; el Xbot y las texturas de partículas vienen de Animation_Playground y Particle_Museum.
