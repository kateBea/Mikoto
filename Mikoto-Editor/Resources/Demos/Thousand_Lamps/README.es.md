# Mil lámparas

Un mercado nocturno bajo mil farolillos. Cada uno es una luz propia, y cada uno da sombra.

Pulsa Play y camina con WASD. *Lanterns* elige cuántos están encendidos, y **G** los hace oscilar.

## Estaciones

### La plaza

Mil farolillos iluminan el suelo a la vez. Para cada píxel, el motor averigua primero qué lámparas llegan hasta él: unas docenas. Luego toma las pocas que más importan y solo a esas les pregunta si hay algo en medio.

### Un puesto

Cada fruta tiene varias sombras tenues, una de cada farolillo cercano. Baja *Lanterns* a 50 y serán pocas y duras.

### La pared

Barrotes delante de una pared. Cada farolillo dibuja sus propias rayas, y con **G** se mueven todas.

### A lo largo de las cuerdas

Los colores se mezclan en el pavimento entre dos farolillos. Los lejanos también son luces: ninguno está pintado.

## Cómo funciona

El alcance de una lámpara ( *Range* ) decide cuántos píxeles cuesta, no su brillo. Aquí son 7 metros.

- Sin trazado de rayos, las lámparas que más importan reciben un mapa de sombras cada una, y las demás brillan sin sombras. *Shadow quality* decide cuántas.
- *Their shadows: One sampled ray* necesita una tarjeta gráfica con trazado de rayos. Cada píxel prueba unas pocas lámparas, las más brillantes con más probabilidad, aprovecha lo que encontraron sus vecinos y los últimos fotogramas, y manda un solo rayo. Un eliminador de ruido iguala el ruido, que *Noise* muestra.
- *A ray for each* es la manera sencilla: un rayo a cada lámpara que llega al píxel. Compara *GPU times*.
