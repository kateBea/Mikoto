# Profundidad de campo

Cinco planos que prueban cada uno una parte de la profundidad de campo, dibujados de dos maneras: el ráster difumina la imagen terminada y el trazado de rutas manda sus rayos por una lente. La segunda es la imagen correcta; *Renderer*, en *Try it*, cambia entre ambas.

Pulsa Play. Las teclas 1 a 5 cambian de plano, **F** lleva el foco del sujeto cercano al lejano y al revés, y **G** apaga y enciende el desenfoque. Nada se mueve solo, así que el trazador de rutas puede asentarse.

## Estaciones

### Riel de enfoque

Siete conejos de 1,6 a 12,5 m. El desenfoque crece deprisa por delante del plano de enfoque y se estabiliza por detrás.

### Bokeh

Lámparas pequeñas y muy brillantes ante una pared oscura, detrás y delante del conejo. Cada lámpara lejana debería ser un disco de brillo uniforme con la forma del diafragma. Las cinco cercanas deberían mostrar la misma forma del revés ( se ve bien con 5 palas ).

### A través de una valla

Una valla de alambre desenfocada a 1 m y un mosaico nítido a 4 m. El mosaico debería seguir nítido justo al lado de los alambres. **F** enfoca la valla.

### Un poco desenfocado

Líneas finas de 2,4 a 6,8 m a f/4. Deberían suavizarse poco a poco y por igual a ambos lados del plano de enfoque.

### Pelo y vidrio

Mechones finos y una bola de vidrio enfocados, 4,6 m por delante de un mosaico. Deberían verse nítidos contra la pared desenfocada. Los dos cristales tintados de la derecha están a la misma distancia: el ráster difumina el de arriba junto con la pared de detrás y mantiene nítido el de abajo porque su material tiene activado *Dibujar tras la profundidad de campo*. El trazador de rutas mantiene nítidos los dos. El humo también se dibuja después de la profundidad de campo; el trazador de rutas lo omite.

## Comparar en el editor

Abre *Rendering > Reference Renders*, elige una resolución y las muestras, renderiza y guarda una referencia. *Comparar rasterizado* dibuja entonces la misma vista con el ráster, incluida la profundidad de campo, y muestra dónde difieren.

El ráster limita su desenfoque al 4% del ancho de la imagen, así que los discos más anchos salen más pequeños que en la imagen trazada.

## Script

`Assets/Scripts/CSharp/FocusPuller.cs` usa `DepthOfField`, `FocusDistance`, `Aperture`, `FocalLength`, `BladeCount` y `BladeCurvature` de la cámara. Las posiciones son los actores llamados `Shot N / camera`, y `Shot N / near` y `Shot N / far` marcan qué enfocar.
