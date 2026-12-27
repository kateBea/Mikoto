# Instancias

Hasta 512.000 cubos, cada uno un actor propio con su propio lugar y uno de 64 materiales. Todos comparten una malla, así que se dibujan juntos.

Pulsa Play y vuela. *Cubes per side* va de 10 a 80, es decir, de 1000 a 512.000 cubos. La cuadrícula más grande tarda un rato en abrirse.

## Estaciones

### La cuadrícula entera

Activa *GPU times* y mueve el deslizador. La tarjeta gráfica decide por sí misma qué cubos se ven y cuáles quedan tapados por otros, así que el tiempo crece mucho más despacio que la cantidad.

### Entre los cubos

Aquí dentro, los cubos más cercanos tapan casi todo. Lo tapado no cuesta casi nada: la profundidad del último fotograma dice qué cubos no se pueden ver.

## Cómo funciona

`CubeGrid.cs` muestra y oculta grupos de cubos. Nada más actúa sobre ellos: son actores corrientes que no se mueven, así que a la tarjeta gráfica solo va lo que cambió.
