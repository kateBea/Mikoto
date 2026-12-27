# Laboratorio de luz

Lámparas con los números que vienen impresos en sus cajas: lúmenes, kelvins, ángulos del haz y la forma de su luz.

Pulsa Play y camina con WASD. *Warmth* fija el color de todas las lámparas blancas, en kelvins.

## Estaciones

### Lúmenes

Cuánta luz da una lámpara en total: una vela tiene 12, una bombilla antigua de 60 vatios 800 y las luces largas de un coche 2.000. El doble de lúmenes no se ve el doble de brillante, por eso las dos últimas parecen más cercanas entre sí que las dos primeras.

### Tamaño

Los mismos 900 lúmenes de una bombilla de 4 cm, 20 cm y 50 cm. Cuanto más grande es la lámpara, más suave es la sombra en la pared y más ancho el brillo en la bola blanca.

### Haces

Tres focos de 1.500 lúmenes cada uno. Un haz estrecho pone la misma luz en una mancha más pequeña, así que ahí brilla mucho más. El de la derecha empieza a apagarse a la mitad de su ángulo.

### Perfiles

Las lámparas de verdad tienen reflectores, así que lanzan más luz hacia un lado que hacia otro. Los fabricantes la miden y publican el resultado en un archivo IES. Aquí hay tres junto a una pared.

### Formas

Un panel, un tubo y una bola que brillan con toda su superficie. Mira las bolas negras: cada brillo tiene la forma de su lámpara.

### Salir al sol

Aquí dentro una pared blanca recibe 100 lux; fuera recibe 100.000. Sal por el hueco de la izquierda: por un momento solo ves blanco y luego la exposición de la cámara se asienta, como hacen los ojos. Volver a entrar tarda más.

## Mídelo

En el editor:

- **Fotómetro** ( los ajustes de vista del viewport ): el brillo bajo el ratón en nits y la luz que cae ahí en lux.
- **Exposición en falso color** ( salida de render ): un color por cada paso. El gris medio es verde; lo que está a punto de quemarse, naranja o rojo.
- **Contener luces altas** y **Levantar sombras** ( la exposición de la cámara ): quédate en la sala y mira hacia fuera por el hueco. Con *Contener luces altas* a 0.5 se ven la sala y el patio a la vez.

## Unidades

| | Unidad | Para |
|---|---|---|
| Flujo luminoso | lumen | bombillas, focos: toda la luz que dan |
| Luminancia | nit | pantallas, paneles, materiales que brillan: lo brillante que se ve una superficie |
| Iluminancia | lux | el sol: cuánta luz llega al suelo |

Selecciona una lámpara en el editor: el Inspector tiene su potencia, tamaño, alcance y perfil. Suelta un archivo `.ies` de la web de un fabricante en *Perfil IES*.
