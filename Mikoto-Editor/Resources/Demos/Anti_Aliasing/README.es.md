# Suavizado de bordes

Cinco cosas cuyos bordes son difíciles de dibujar y siete maneras de suavizarlos.

Pulsa Play, camina con WASD y cambia *Anti-aliasing* en *Try it*. Primero quédate quieto y luego pasa de largo: un método puede verse bien en un caso y mal en el otro.

## Estaciones

### Alambres finos

Cada alambre tiene 4 mm de grosor, menos de un píxel desde aquí. Sin ayuda se rompe en puntos que se arrastran al caminar. MSAA capta algunos, porque mira varios puntos de un píxel. Temporal mira otro punto en cada fotograma y los mezcla, así que un alambre queda entero.

### Bordes inclinados

Barras en todos los ángulos. Las casi horizontales y casi verticales son las peores: un escalón mide muchos píxeles. Para esto se hizo MSAA.

### Hojas

Una hoja es una imagen con agujeros sobre una tarjeta. MSAA solo suaviza el borde de la tarjeta, no los agujeros, salvo que el material los cuente como cobertura. Temporal trata ambos igual.

### Destellos

El sol sobre cuentas pulidas: un punto muy brillante, más pequeño que un píxel. Parpadea cuando aparece y desaparece entre dos fotogramas. No hay ningún borde de por medio, así que MSAA no puede ayudar.

### Cosas que se mueven

Temporal tiene que saber dónde estaba cada punto un fotograma antes. Si se equivoca, una rueda deja estela. *Ultra* es el que más cuesta y el que menos difumina. *Motion* muestra lo que sabe.

## Cuál elegir

| | Suaviza | Cuesta |
|---|---|---|
| MSAA | los bordes de las mallas, también en una imagen fija | memoria y tiempo con cada triángulo; dibuja en Forward |
| Temporal | todo | un tiempo fijo; un poco de nitidez |
| DLAA | todo, con la red de NVIDIA; Temporal en otras tarjetas | más tiempo que Temporal, menos nitidez perdida |
| SMAA | los bordes que ve en la imagen terminada | muy poco; los alambres y los destellos siguen parpadeando |

*Ajustes del proyecto > Renderizador* tiene la opción para tu juego, y `GameSettings.AntiAliasing` se la da a los jugadores.

## Créditos

Plantas: `../Shared/Vegetation/Island/ATTRIBUTION.txt`.
