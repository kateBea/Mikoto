# Reductores de ruido

Una sala con trazado de rutas y tres maneras de limpiar su imagen. Una sola ruta por píxel es ruido; el reductor hace de él una imagen.

Pulsa Play y camina con WASD. Elige un *Denoiser* en *Try it*, y *Noise* en *Shown* para ver lo que recibe. Esta demo necesita una tarjeta gráfica con trazado de rayos.

## Estaciones

### Sombras suaves

La sombra bajo la mesa es oscura junto a las patas y se desvanece. Un reductor solo conoce ahí un puñado de puntos, así que tiene que adivinar lo ancho que es el borde. Busca manchas que se mueven despacio.

### Reflejos

Las franjas en la bola de espejo deberían verse nítidas, y las de la bola de latón y el suelo, suaves. Muchos reductores difuminan las tres por igual.

### Vidrio y alambres

Detrás del vidrio, el reductor tiene que conocer los alambres que se ven a través de él y no el vidrio de delante. Los alambres solos prueban cuánto detalle sobrevive.

### Cosas que se mueven

Bolas en movimiento, sus sombras y sus reflejos. Lo que sabían los últimos fotogramas aquí ya no vale, así que un reductor deja estela o muestra ruido. Compara *Paths per pixel* 1 y 8.

## Cuál elegir

- **DLSS** ( Ray Reconstruction ) es el mejor en movimiento y además agranda la imagen al mismo tiempo. Solo para tarjetas NVIDIA RTX.
- **NRD** funciona en cualquier tarjeta con trazado de rayos y es el que menos cuesta. Necesita la luz separada en partes, cosa que hace el motor.
- **OIDN** da la imagen fija más limpia. Tarda más, así que es para imágenes quietas y para precalcular.

*Ajustes del proyecto > Renderizador > Reductor de ruido* tiene la opción para tu proyecto. *Automático* usa DLSS donde funciona y NRD en lo demás.
