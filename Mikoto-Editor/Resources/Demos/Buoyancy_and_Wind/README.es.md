# Flotabilidad y viento

Los cuerpos flotan sobre la superficie simulada del agua, y el océano FFT toma su espectro del viento del mundo.

## Estaciones

### Olas de Gerstner

Tres olas de Gerstner. Sus puntos se mueven en círculos, así que el punto de la superficie sobre un cuerpo se busca con unos pocos pasos de punto fijo desde la posición de reposo, exactamente como lo desplaza el shader.

Las cajas y las bolas se inclinan con la pendiente ( la normal muestreada ). Selecciona el agua: Inspector > Water simulation.

### Senos y una corriente

Agua hecha con una suma de senos: cada ola solo levanta la superficie, así que la altura se lee directamente. El volumen también tiene una velocidad de corriente ( Water volume > Flow ): los troncos y las boyas van hacia +x y se amontonan en el borde del fondo.

El arrastre y el arrastre angular vienen del componente de flotabilidad; Jolt calcula el volumen sumergido.

### Océano FFT, viento del mundo

Un océano FFT ( espectro JONSWAP ) con Use world wind activado: la velocidad y la dirección vienen del viento dominante en el agua ( la entidad Prevailing wind ), cuantizadas para que un viento constante mantenga un solo espectro. Cambia la velocidad del viento y el mar lo sigue.

Los cuerpos también flotan sobre estas olas: sus alturas se leen de vuelta desde la tarjeta gráfica.

## Controles

Pulsa Play y haz clic en Game. WASD camina respecto a la cámara, Shift corre, Espacio salta, el botón derecho gira la vista, la rueda acerca y R reinicia. El material del agua viene de Water_Laboratory.
