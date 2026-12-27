# Luz rebotada

Cuatro salas iluminadas por la luz de sus propias paredes.

Pulsa Play y camina con WASD. *Bounced light* elige de dónde viene, y *Skylight* abre el techo de la primera sala.

## Estaciones

### La pared roja

El sol solo llega a un trozo del suelo. De ahí va a las paredes, toma su rojo y su verde y lleva el color al bloque blanco y a la bola. Cierra el tragaluz y la sala se queda a oscuras.

### A la vuelta de la esquina

Aquí no entra la luz del sol ni la del cielo. Lo que ves entró por la puerta y dobló la esquina: dos rebotes o más. Con *Sky*, el motor no sabe que la sala está cerrada, así que se ve demasiado clara.

### Una lámpara tras una pantalla

La lámpara está detrás de una pantalla negra, así que este lado de la sala solo recibe luz de la pared y del techo de detrás. Una lámpara se convierte en otra grande y suave.

### Paredes que brillan

Aquí no hay ninguna lámpara, solo tres paneles cuyo material emite luz. Con *Ray traced* iluminan la sala; con *Sky* brillan y nada más.

## Las tres fuentes

- **Sky**: todas las superficies reciben la luz del cielo, menos lo que supone la oclusión ambiental. No cuesta nada y es correcto al aire libre.
- **Baked**: unas sondas dentro de una caja recuerdan la luz que llegaba cuando se calcularon. Funciona en cualquier tarjeta gráfica. Selecciona *Probe volume* y pulsa **Precalcular** una vez; hasta entonces muestra el cielo. La luz precalculada se queda como estaba aunque muevas el sol o el tragaluz.
- **Ray traced**: los rayos averiguan en cada fotograma qué luz llega. Sigue al sol, al tragaluz y a las paredes que brillan. *Its quality* fija lo fina que es.
