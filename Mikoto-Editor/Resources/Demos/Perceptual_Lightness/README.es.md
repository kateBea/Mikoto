# Luminosidad percibida

Los colores saturados parecen más brillantes de lo que dice su luminancia. La exposición automática puede medir esa luminosidad percibida en vez de la luminancia, y este proyecto muestra la diferencia.

Pulsa Play. Las teclas 1 a 3 cambian de vista, y *Exposure meters*, en *Try it*, elige por qué se guía la exposición automática; se asienta en cosa de un segundo.

## Estaciones

### Igual luminancia

Ocho paneles luminosos y la pared de detrás tienen todos la misma luminancia. El número bajo cada panel dice cuántas veces más brillante parece, según el modelo de Mikoto, que un gris de esa luminancia.

### Sala de neón

Una sala neutra iluminada solo por tubos azules, magenta y violeta. Con *Luminosidad percibida* la imagen se oscurece, porque los colores cuentan más.

### La misma sala, luz blanca

Todo es igual menos el color de la luz. Aquí el interruptor no debería cambiar nada.

## Salidas de render

En la lista de salidas de render de la vista:

- **Luminancia** muestra la vista 1 como un gris plano: todos los paneles desaparecen en la pared.
- **Lightness** muestra los paneles resaltados, el azul más que ninguno.
- **Diferencia de luminosidad** es negra donde ambas coinciden, luego naranja, y blanca donde los colores parecen mucho más brillantes. La vista 3 es negra.

En la imagen final los paneles no tienen exactamente la misma luminancia, porque el mapeo tonal cambia un poco cada color.

## El ajuste

Selecciona *Camera / LightnessMeter* y abre *Auto exposure* en el Inspector: **Luminosidad percibida** va de 0 ( luminancia, el valor por defecto ) a 1. Fuera de Play, la vista de escena usa el mismo ajuste. En Play, el interruptor activa el volumen de posprocesado *Perceived lightness metering*, que tiene los mismos ajustes con el deslizador en 1.
