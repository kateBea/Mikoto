# Demolición

Cosas que se rompen: un muro de ladrillo, un escaparate, cajas, un techo sobre columnas y un puente. Se cortaron en piezas de antemano, y los golpes y el peso deciden cuáles se sueltan.

Pulsa Play y camina con WASD. **T** lanza una bala de cañón, **G** provoca una explosión donde miras y **B** lo deja todo entero otra vez.

## Estaciones

### Muro de ladrillo

Cada ladrillo es una pieza, y el mortero los une. Una bala de cañón se lleva el mortero alrededor del agujero; los ladrillos de arriba aguantan mientras sus vecinos los sostengan.

### Ventana

El vidrio está cortado en anillos y radios. Hace falta poco para romperlo, y un golpe llega lejos, así que casi todo el cristal cae de una vez. Lo que aún toca el marco se queda en él.

### Cajas

Seis cajas huecas de tablas que nada sujeta: *Sujeto por: Nada* las hace cuerpos sueltos desde el principio. Ruedan y se rompen donde reciben un golpe fuerte, siguiendo la veta.

### Pabellón

Seis columnas y un techo, y aquí también cuenta el peso. Puede faltar cualquier columna. Quita las dos del medio y el vano se hace el doble de largo: el techo se rompe por su propio peso.

### Puente

Aguanta su propio peso, y el tuyo. **N** te trae aquí y deja caer cinco toneladas encima. *Bridge strength* dice cuánto aguanta su hormigón: a 1 ni siquiera se sostiene a sí mismo.

### Bola de demolición

Cinco toneladas en una cuerda. **V** te trae aquí y la suelta. Lo que se rompe le quita parte del impulso: el segundo muro recibe lo que dejó el primero.

## Pruébalo en el editor

- Selecciona el muro de ladrillo y pulsa **Cortar en piezas** en el Inspector: el panel *Fracture* muestra cómo se cortó. *Separar* deja ver el interior.
- Toma una caja tuya, abre el panel *Fracture* y pulsa *Hacerlo rompible*. Elige de qué está hecha y luego *Cortar*.
- *Se rompe por el peso* cuesta tiempo en cada paso en que cambia la carga. Los ladrillos y las cajas prescinden de ello.
- También funciona con Box3D: *Ajustes de simulación*, *Motor*. Ahí, *Grabar* guarda una partida, y después puedes recorrerla paso a paso, con cada contacto.

## Scripts

`Demolition.cs` necesita una línea para una explosión: `Destruction.ApplyDamage(point, radius, energy, push)`. Un script en un actor rompible recibe `OnBreak` con el lugar, la energía y cuántas piezas se soltaron.
