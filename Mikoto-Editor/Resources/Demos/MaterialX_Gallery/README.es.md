# Galería de MaterialX

La biblioteca de ruido de MaterialX en el grafo de materiales de Mikoto, una función de material e instancias de material. Todos los materiales de Assets/Materials son grafos: haz doble clic en uno para abrir el editor y su código generado.

## Estaciones

### Ruido Perlin

Izquierda: Perlin 3D con una rampa de color marcada, como vetas de mármol. Derecha: el mismo nodo en modo 2D ( lee Position.xy, como el ruido texcoord de MaterialX ): se estira a lo largo de z.

Perlin está alrededor de cero, así que ambos pasan por Remap01, una función de material ( Remap01.mfunc ) llamada desde el grafo.

### Ruido fractal

Seis octavas de Perlin, cada una al doble de frecuencia ( lacunarity 2 ) y la mitad de amplitud ( diminish 0.5 ), coloreadas como roca.

Las octavas son un ajuste del nodo; lacunarity y diminish son pines que puedes alimentar desde otros nodos.

### Ruido de celdas

Un valor aleatorio por celda unidad, sin interpolación: una rampa de color escalonada lo convierte en un mosaico de cuatro baldosas.

El ruido de celdas ya está en [ 0, 1 ), así que se salta el reajuste.

### Ruido Worley

Izquierda: la distancia al punto característico más cercano ( F1 ) controla tanto el color base como una rampa de emisión: grietas que brillan. Derecha: celdas sólidas, con el valor aleatorio de cada celda en vez de la distancia ( un ajuste del nodo ).

La salida Distances también lleva F2 y F3.

### Parámetros e instancias

Noise_Master expone Tint A, Tint B, Scale y Roughness como parámetros. Las cuatro esferas son instancias: cada archivo guarda solo su padre y los valores que cambia, como las variantes de MaterialX ( que se importan como instancias ).

Edita Noise_Master y todas las instancias lo siguen; edita los valores de una instancia en el inspector sin tocar el grafo.

Remap01.mfunc es la función de material que usan los grafos de Perlin y fractal ( ruido alrededor de cero a [ 0, 1 ] ).

## Controles

Pulsa Play y haz clic en Game. WASD camina respecto a la cámara, Shift corre, Espacio salta, el botón derecho gira la vista, la rueda acerca y R reinicia.
