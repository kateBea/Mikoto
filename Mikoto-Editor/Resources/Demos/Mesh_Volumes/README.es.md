# Volúmenes con forma de malla

Humo y bruma con la forma de una malla: tres conejos, una tetera con bruma en las paredes y un nudo.

Pulsa Play y vuela. La galería usa trazado de rutas y se limpia mientras la cámara está quieta.

## Estaciones

### Suave

La luz que entra sigue por igual en todas las direcciones. Parece vapor. Densidad 0,65.

### Humo

Este se traga más luz de la que deja pasar, por eso es oscuro. Una segunda cuadrícula rompe su densidad.

### Ámbar

Quita el azul y deja pasar el rojo, así que las partes gruesas se vuelven naranjas.

### Tetera hueca

La bruma solo está dentro de las paredes de la tetera, porque el modelo tiene paredes. Necesita doce veces más densidad para notarse.

### Nudo azul

Un nudo hecho con una fórmula, de 128 celdas de ancho. Los conejos y la tetera tienen 160.

## Pruébalo en el editor

Selecciona un volumen y abre su material: absorción, dispersión, densidad y hacia dónde va la luz ( *Anisotropía* ). En *Cloud authoring*, la capa *Closed mesh* nombra el modelo; **Bake cloudscape** lo vuelve a llenar.

## Créditos

- Conejo: [Stanford Computer Graphics Laboratory](https://graphics.stanford.edu/data/3Dscanrep/). Libre para investigar y para compartirlo con esta nota; el uso comercial necesita su permiso.
- La tetera de Utah. El nudo y la galería están hechos para esta demo.
- Fuente: Rajdhani, SIL Open Font License ( `Assets/Fonts/OFL.txt` ).
- Según Alex Tardif, [GPU Tracing Participating Media](https://alextardif.com/ParticipatingMedia.html), y [PBRT](https://pbr-book.org/4ed/Volume_Scattering/Media).
