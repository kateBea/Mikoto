# Sombras

Un sol, cuarenta lámparas y todo lo que es difícil en sus sombras: cosas finas, bordes anchos, una calle de un kilómetro y una montaña.

Pulsa Play y camina con WASD. *Sun's shadows* elige cómo se hacen, y el sol se mueve con sus dos deslizadores.

## Estaciones

### Cerca y lejos

El sol no es un punto: visto desde aquí mide medio grado. Por eso la sombra del pie del mástil es nítida y la del letrero de arriba tiene un borde de varios centímetros. *Ray traced* lo hace bien por sí solo. Los mapas de sombras también, a partir de *Shadow quality: High*: primero miran a qué distancia está lo que proyecta la sombra.

### Cosas finas

Alambres de 8 mm y hojas con agujeros. Un mapa de sombras también es una imagen: cuando un alambre es más fino que su píxel, la sombra se rompe. *Virtual shadow map* hace los píxeles tan pequeños como los de tu pantalla.

### Un largo camino

Columnas a lo largo de 800 metros. *Cascades* son cuatro mapas, uno detrás de otro, cada uno más basto que el anterior, y en algún sitio se acaban. *Virtual* tiene un mapa para cada distancia y solo rellena las partes que ves: *Shadow pages* las muestra.

### La calle al anochecer

Treinta lámparas, todas con sombras. Baja *Sun's height* del todo para verlas. Comparten una textura, que se ve en *Lamp shadows*: cuanto más de tu imagen ilumina una lámpara, mayor es su parte. *Shadow quality* dice lo grande que es la textura.

### Lámparas

Una lámpara en una jaula que gira lanza los barrotes a su alrededor: un mapa de sombras con seis caras. El foco solo necesita una. Las dos tienen un tamaño, así que a partir de *Shadow quality: High* sus sombras se suavizan cuanto más lejos caen.

### Contacto

Monedas en una mesa, de 4 mm de alto. Una sombra que empieza un poco tarde las hace flotar. Ese hueco está para que las superficies no se den sombra a sí mismas, y se encoge con el tamaño de los píxeles del mapa. *Contact shadows* encuentra el resto en la propia imagen.

### Diez lámparas en una sala

Aquí cada lámpara da sombra en todas las direcciones: sesenta mapas pequeños. Solo se mueve una cosa, así que *Kept shadows* es azul casi en todas partes: esos mapas siguen valiendo de un fotograma anterior. Alrededor del brazo que gira se dibujan de nuevo.

### Una montaña

Está a 260 metros, y los mapas terminan mucho antes. Aun así da sombra a todo el valle cuando el sol está detrás: baja *Sun's height* a 10° y mira cómo la sombra cubre el suelo. Cuenta todo lo que hay entre un mapa y el sol, por lejos que esté.

## Cuál elegir

- **Cascadas** funciona en todas partes, incluidos OpenGL y D3D11. *Distancia de sombras* y *Calidad de sombras*, en los ajustes del proyecto, dicen hasta dónde y con qué finura. *Shadow texels* muestra si basta: verde es tan fino como tu pantalla y rojo, demasiado basto.
- **Virtual shadow map** va bien en escenas grandes con mucho detalle. Lo que no se mueve se conserva de un fotograma a otro.
- **Trazado de rayos** tiene la suavidad correcta y ningún mapa. Necesita una tarjeta gráfica con trazado de rayos, y el grano que deja un solo rayo se alisa con la misma anchura que el borde de la sombra.
