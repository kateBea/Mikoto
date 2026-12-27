# Guía de MaterialX

Un recorrido por MaterialX en Mikoto: importar documentos `.mtlx`, cómo los modelos de superficie y los nodos de MaterialX se convierten en materiales de Mikoto, espacios de color, texturas, variantes y exportar de vuelta a MaterialX.

## Qué es MaterialX

[MaterialX](https://materialx.org) es un estándar abierto para describir materiales como grafos de nodos, mantenido por la Academy Software Foundation y usado por Blender, Houdini, Maya, Unreal y las herramientas USD. Un documento `.mtlx` contiene grafos de nodos ( texturas, matemáticas, ruido ), shaders de superficie ( Standard Surface, [OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/), glTF PBR, UsdPreviewSurface ) y los materiales que los usan.

Mikoto traduce el documento a su propio grafo de materiales en vez de ejecutar los shaders de MaterialX. El resultado es un material normal de Mikoto, así que funciona en ráster, en el trazador de rutas y en el renderizador de compatibilidad, y puedes abrir y editar su grafo como el de cualquier otro.

## Primeros pasos

### MaterialX en Mikoto

El proyecto se abre en `Scene/Start.mktscn`, con un letrero para cada uno de estos pasos.

### Importar

En el explorador de contenido, abre `Assets/MaterialX`.
- Haz doble clic en una tarjeta `.mtlx` para importar ese documento.
- O haz clic derecho en un espacio vacío y elige **Validar documentos MaterialX** para importar todos los documentos de la carpeta a la vez.

Las importaciones van en segundo plano y la barra de estado muestra su progreso. Cada material de MaterialX se convierte en `<document>_<material>.mktmtl` junto a su `.mtlx`, y la tarjeta `.mtlx` muestra la miniatura del primero. Si los archivos nuevos aún no aparecen, clic derecho › Actualizar.

### Recorre las estaciones

Haz doble clic en `Scene/Validation.mktscn` ( necesita los materiales del paso 1 ). La guía explica cada estación mientras caminas. Activa Renderizador › Trazado de rutas para ver los mismos materiales con trazado de rutas. Haz doble clic en cualquier `.mktmtl` importado para abrir su grafo. El registro de importación ( Consola ) enumera todo lo que se aproximó.

### Exportar y volver a importar

Haz clic derecho en un `.mktmtl` importado y elige **Exportar a MaterialX**: lo escribe de vuelta como `.mtlx`. Cambia un color en ese archivo con cualquier editor de texto y el explorador de contenido lo importa de nuevo.

Pulsa Play y camina con WASD.

## Cómo funciona la importación

- **Shaders de superficie** ( Standard Surface, OpenPBR, glTF PBR, UsdPreviewSurface, Disney Principled ): pasan al nodo Principled de Mikoto. La capa, el brillo textil ( el fuzz de OpenPBR ), la transmisión, la subsuperficie, la película fina, el especular y los demás lóbulos de OpenPBR pasan a ser propiedades del material; mira *Lóbulos y capas* más abajo.
- **Un modelo de sombreado por material.** Si un documento pide varios, la transmisión gana a la subsuperficie, que gana a la capa, y el registro nombra cada una descartada. Las entradas sin lóbulo en Mikoto ( como la anisotropía o la normal propias de la capa ) se registran cuando un documento las usa.
- **Nodos de patrones**: pasan a la biblioteca de nodos de Mikoto ( matemáticas, vectores, mezclas, condiciones, texturas, geometría ). Los nodos de ruido usan la versión de Mikoto del ruido del propio MaterialX, así que los patrones coinciden con los de otros renderizadores.
- **Definiciones de nodos** escritas en el documento: se convierten en funciones de material ( `<document>_<node>.mfunc` ). Los nodos de la biblioteca hechos con un grafo ( `place2d`, `checkerboard`, `ramp4`, los nodos de imagen de glTF, ... ) se convierten en funciones compartidas en `MaterialX_Library/`, junto al documento, un archivo por definición con tipo ( `ND_ramp4_color3.mfunc` ), así que los grafos importados siguen siendo legibles. Una definición con pines que las funciones no pueden llevar ( cadenas ) se expande en el material. `hsvtorgb`, `rgbtohsv`, `ramplr` y `ramptb`, que la biblioteca solo implementa en lenguajes de shader, pasan a nodos propios de Mikoto ( HSV to RGB, RGB to HSV, Lerp ); `hextiledimage` se lee como una imagen repetida normal.
- **Espacios de geometría:** `position` y `normal` respetan su entrada `space`. El espacio de objeto ( el predeterminado de MaterialX ) lee las entradas Object Position y Object Normal de Mikoto, así que el ruido 3D se queda en un objeto que se mueve; el espacio `model` se lee como espacio de objeto, y las tangentes en espacio de objeto, como espacio del mundo.
- **Ajustes uniformes** ( octavas del fractal, el estilo de Worley, el índice de `extract` ): se resuelven a través de nodos constantes y entradas del grafo; solo un valor que el grafo calcula vuelve al predeterminado, y queda en el registro.
- **Espacios de color**: se convierten al Rec.709 lineal de Mikoto: sRGB, gamma 2.2/1.8/2.4 Rec.709, ACEScg, AP1, Adobe RGB y Display P3. Las imágenes de color en sRGB usan la decodificación del muestreador; las demás curvas y primarios se añaden al grafo.
- **Parámetros y variantes:** las entradas de los grafos y las que cambia una variante se convierten en parámetros del material. Cada variante es una instancia de material, `<document>_<material>_<variant set>_<variant>.mktmtl`.
- **Unidades:** la emisión de OpenPBR en nits ( 1000 nits = intensidad 1 ) y el grosor de la película fina en micrómetros ( se convierte a nanómetros ).

## Lóbulos y capas

El modelo de materiales de Mikoto sigue [OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/). Estos lóbulos se ven en ráster y en el trazador de rutas; el inspector de materiales los muestra en **Lóbulos**.

- **Rugosidad difusa** ( `base_diffuse_roughness`, el `diffuse_roughness` de Standard Surface ): el modelo Oren–Nayar que conserva la energía, [EON](https://jcgt.org/published/0014/01/06/) ( Portsmouth, Kutz y Hill, 2025 ). Cero es Lambert; uno da el aspecto plano y calizo de la arcilla y el yeso sin perder energía.
- **Anisotropía especular** ( `specular_roughness_anisotropy`, `specular_anisotropy` y `specular_rotation` de Standard Surface, `anisotropy_strength` y `anisotropy_rotation` de glTF ): el brillo se estira por la tangente del primer conjunto de UV, girado por la rotación. La intensidad de glTF se iguala con la proporción de las dos rugosidades a la rugosidad del material.
- **Color, IOR y oscurecimiento de la capa**: la capa tiñe lo que hay debajo, refleja según su propio índice ( 1.6 por defecto en OpenPBR ) y oscurece la base con la luz que atrapa ( `coat_darkening`, uno en OpenPBR; cero para la capa transparente de glTF ).
- **Volumen de transmisión** ( `transmission_depth`, `transmission_color`, `transmission_scatter` y su anisotropía ): el color es lo que conserva la luz tras esa profundidad en el interior, y el interior dispersa. Con profundidad cero, el color es un tinte en la superficie. El trazador de rutas traza el volumen; el ráster tiñe según su absorción.
- **Dispersión** ( el número de Abbe y la escala de OpenPBR, `transmission_dispersion` de Standard Surface, `dispersion` de glTF ): el trazador de rutas espectral separa la luz por longitud de onda ( la ecuación de Cauchy a partir del número de Abbe ); el ráster y el trazado de rutas RGB la ignoran.
- **Radio de subsuperficie** ( `subsurface_radius` y su escala ): el recorrido libre medio en unidades de la escena por canal, con `subsurface_color` como albedo del volumen ( la inversión de van de Hulst ).
- **Pared fina**: el vidrio se convierte en una cáscara fina. La subsuperficie de pared fina no tiene transmisión difusa en Mikoto: dispersa como un volumen sólido, y el registro lo dice.
- **Capas controladas por un grafo:** los pesos de la capa, la transmisión, el brillo textil ( fuzz ) y la película fina pueden venir de un grafo de nodos. Entran por los pines Coat Weight, Transmission, Sheen Weight y Thin Film Weight del nodo Principled y varían por píxel; colores, rugosidad, IOR y grosor siguen siendo propiedades del material. Una variante también puede cambiar estos pesos.
- **Disney Principled**: coincide exactamente donde los modelos están de acuerdo ( la cantidad especular, el estiramiento de la anisotropía, la capa a un cuarto de fuerza ); su brillo textil y su subsuperficie difusa son aproximaciones y quedan en el registro.

## Nodos de imagen

Cada muestra de imagen conserva `uaddressmode` y `vaddressmode` del documento ( periodic, clamp, mirror, constant ) y `filtertype`. Clamp y mirror se quedan medio téxel dentro de los bordes, constant lee negro fuera de la imagen ( no el valor `default` del nodo, que queda en el registro ), closest lee un solo téxel y el filtrado cúbico se lee como lineal. El nodo Sample Texture muestra los mismos ajustes.

## Exportar

Clic derecho en un `.mktmtl` › **Exportar a MaterialX (OpenPBR)** escribe `<material>.mtlx` a su lado como una superficie OpenPBR con el grafo que la alimenta; **Exportar a MaterialX (Standard Surface)** escribe Autodesk Standard Surface. OpenPBR lleva todos los lóbulos de arriba; Standard Surface no tiene oscurecimiento de la capa y gira su anisotropía con un ángulo, así que lo que no puede llevar aparece en el registro. Las funciones de material que usa el grafo se escriben en el mismo documento como definiciones de nodos de MaterialX, así que las franjas de la estación 8 sobreviven a la ida y vuelta.

- **Volúmenes:** el color de atenuación, la distancia y la dispersión de un vidrio se exportan como `transmission_color`, `transmission_depth` y `transmission_scatter`; sin volumen, el color base que tiñe el vidrio de Mikoto pasa a ser el tinte de transmisión. La subsuperficie exporta su recorrido libre medio como radio y escala.
- **Máscara alfa:** MaterialX no tiene umbral, así que un material con máscara escribe su opacidad como `ifgreatereq( alpha, cutoff, 1, 0 )`. El importador reconoce ese patrón y lo lee de nuevo como máscara.
- **Pesos de capas** que controla un grafo: se exportan como entradas de grafo de los pesos.

**Validar documentos MaterialX** hace una ida y vuelta completa de una carpeta. Importa cada `.mtlx`, exporta cada resultado a `materialx-validation/`, comprueba los documentos exportados con la biblioteca de MaterialX y escribe `materialx-validation.txt` con todo lo que se aproximó. Para ver la ida y vuelta, ejecútalo otra vez dentro de `materialx-validation/` y abre `Scene/Round_Trip.mktscn`: cada pedestal tiene abajo la esfera importada y arriba la que hizo la ida y vuelta.

## Límites actuales

- Un modelo de sombreado por material: transmisión, subsuperficie y capa no se combinan.
- Solo los pesos de las capas aceptan un grafo; el color de una capa, el grosor de una película o la profundidad de un volumen que vengan de un grafo mantienen su valor por defecto ( queda en el registro ).
- Sin anisotropía ni normal de la capa, y la subsuperficie de pared fina es un volumen sólido. La anisotropía sigue la tangente del primer conjunto de UV, así que `geometry_tangent` de OpenPBR queda en el registro.
- Los shaders de pelo ( Chiang ) y sin iluminación no se importan; sus materiales mantienen los valores por defecto de Principled ( queda en el registro ).
- Solo se exportan materiales de superficie; los shaders de volumen ( `volumematerial` ) no tienen equivalente en Mikoto.

## Pruebas con documentos reales

`Assets/MaterialX_External` tiene conjuntos reales para **Validar documentos MaterialX**: los 122 materiales medidos de physicallybased.info como OpenPBR, los documentos de ejemplo del propio MaterialX y una carpeta `GPUOpen` para paquetes de la [biblioteca MaterialX de AMD](https://matlib.gpuopen.com). Haz clic derecho en un espacio vacío de una de sus carpetas y elige **Validar documentos MaterialX**; el informe `materialx-validation.txt` enumera todo lo aproximado. Su README dice de dónde viene cada conjunto.

## Estaciones

### Modelos de superficie

( `Surface_Models.mtlx` )

MaterialX describe superficies con varios modelos de sombreado. Mikoto importa Standard Surface, OpenPBR, glTF PBR, UsdPreviewSurface y Disney Principled a su nodo Principled, así que un mismo aspecto se ve igual sea cual sea el modelo del archivo: compara a lo largo de cada columna.

**Standard Surface**

- **Standard Surface red plastic**: rojo, brillante.
- **Standard Surface gold**: metal dorado.
- **Standard Surface glass**: vidrio transparente ( dieléctrico ).
- **Standard Surface car paint**: azul oscuro bajo una capa transparente nítida.

**OpenPBR**

- **OpenPBR red plastic**: igual que la esfera Standard Surface de su columna.
- **OpenPBR gold**: igual que la esfera Standard Surface de su columna.
- **OpenPBR glass**: igual que la esfera Standard Surface de su columna.
- **OpenPBR car paint**: igual que la esfera Standard Surface de su columna.

**glTF PBR**

- **glTF PBR red plastic**: igual que la esfera Standard Surface de su columna.
- **glTF PBR gold**: igual que la esfera Standard Surface de su columna.
- **glTF PBR glass**: igual que la esfera Standard Surface de su columna.
- **glTF PBR car paint**: igual que la esfera Standard Surface de su columna.

**UsdPreviewSurface**

- **UsdPreviewSurface red plastic**: igual que la esfera Standard Surface de su columna.
- **UsdPreviewSurface gold**: igual que la esfera Standard Surface de su columna.
- **UsdPreviewSurface glass ( opacity )**: UsdPreviewSurface no tiene transmisión, así que es una esfera con mezcla alfa.
- **UsdPreviewSurface car paint**: igual que la esfera Standard Surface de su columna.

**Disney Principled**

- **Disney Principled red plastic**: igual que la esfera Standard Surface de su columna.
- **Disney Principled gold**: igual que la esfera Standard Surface de su columna.
- **Disney Principled glass**: igual que la esfera Standard Surface de su columna.
- **Disney Principled car paint**: una capa más débil que en su columna: la capa transparente de Disney tiene un cuarto de la fuerza.

### Lóbulos de OpenPBR

( `OpenPBR_Lobes.mtlx` )

OpenPBR construye una superficie con capas ( lóbulos ). La segunda fila añade los demás lóbulos de OpenPBR: difuso rugoso, anisotropía, color, IOR y oscurecimiento de la capa, volúmenes, dispersión y radio de subsuperficie. Compara cada uno con la esfera que nombra su etiqueta.

**Lóbulos básicos**

- **Plain base ( reference )**: dieléctrico gris y rugoso.
- **Metal**: oro pulido.
- **Transmission**: vidrio teñido de verde.
- **Subsurface**: un tono de piel suave, como de cera.
- **Coat**: rojo bajo una capa brillante.
- **Fuzz ( sheen )**: terciopelo: un borde suave sobre rojo oscuro.
- **Thin film 0.5 um**: colores de pompa de jabón sobre una base oscura.
- **Emission 1000 nits**: brilla en naranja con intensidad 1.

**Otros lóbulos**

- **Diffuse roughness 1 vs Plain**: más plano y calizo que Plain: el difuso rugoso ( EON ) ilumina más el borde que mira al sol y menos el límite de la sombra.
- **Anisotropy 0.9 vs Metal**: un brillo estirado en la dirección de las UV, donde el de Metal es redondo.
- **Blue coat color vs Coat**: blanco visto a través de una capa azul: la capa tiñe lo que hay debajo.
- **Coat IOR 2.5 vs Coat**: un reflejo de la capa más brillante que en Coat y un rojo más oscuro debajo ( oscurecimiento de la capa ).
- **Transmission depth + scatter vs Glass**: trazador de rutas: verde y lechoso en su grosor, más claro en los bordes finos. El ráster lo tiñe.
- **Dispersion vs Glass**: trazador de rutas espectral: franjas de arcoíris en los bordes. Ráster y trazado de rutas RGB: vidrio normal.
- **Subsurface radius red vs Subsurface**: trazador de rutas: la luz roja se extiende más que en Subsurface; la verde y la azul se quedan cerca de la superficie.
- **Thin walled vs Subsurface**: sólido como Subsurface: Mikoto no tiene transmisión difusa para una cáscara fina ( queda en el registro ).
- **Coat IOR 2.5, darkening 0**: la misma capa que Coat IOR 2.5 con la base tan clara como en Coat: oscurecimiento desactivado.

### Un modelo de sombreado por material

( `Shading_Models.mtlx` )

Un material de Mikoto tiene un solo modelo de sombreado. Cuando un archivo pide varios, la transmisión gana a la subsuperficie, que gana a la capa. El brillo textil se combina con cualquiera.

- **Coat only ( reference )**: rojo bajo una capa brillante.
- **Subsurface + coat**: gana la subsuperficie: la capa no se dibuja y el registro la nombra.
- **Transmission + subsurface + coat**: gana la transmisión: vidrio normal; el registro nombra la subsuperficie y la capa descartadas.
- **Transmission + sheen**: vidrio con un borde textil rosa: funciona con cualquier modelo.

### Lóbulos controlados por un grafo

( `Graph_Lobes.mtlx` )

Un grafo puede decidir cuánta capa, transmisión, brillo textil y película fina tiene una superficie: los pines de peso de Principled. Su color, rugosidad, IOR y grosor siguen siendo propiedades del material, así que un grosor que venga de un grafo queda en el registro y se mantiene constante.

- **Coat = 1 ( reference )**: capa brillante.
- **Coat from noise**: la capa aparece y desaparece en manchas suaves.
- **Transmission from noise**: vidrio en manchas, blanco opaco entre ellas.
- **Sheen from noise**: el borde textil rosa solo aparece en manchas.
- **Thin film thickness from noise**: un solo color de pompa de jabón: el grosor sigue siendo constante ( queda en el registro ); solo el peso acepta un grafo.
- **Thin film weight from noise**: colores de pompa de jabón en manchas sobre una base oscura.
- **Base color from noise**: manchas rojas y amarillas: los grafos funcionan en color base, rugosidad, metalicidad, emisión y normal.

### Espacios de color

( `Color_Spaces.mtlx` )

Los colores se convierten de su espacio al Rec.709 lineal de Mikoto al importar. Authored: un mismo naranja en cada espacio. Reference: el mismo naranja en lin_rec709. No conversion: los números escritos, leídos como lineales. Los espacios desconocidos se dejan como están y quedan en el registro.

**Authored**

- **srgb_texture**: el mismo naranja que la fila central: convertido al importar.
- **g22_rec709**: el mismo naranja que la fila central: convertido al importar.
- **rec709_display**: el mismo naranja que la fila central: convertido al importar.
- **acescg**: el mismo naranja que la fila central: convertido al importar.
- **g22_ap1**: el mismo naranja que la fila central: convertido al importar.
- **adobergb**: el mismo naranja que la fila central: convertido al importar.
- **lin_displayp3**: el mismo naranja que la fila central: convertido al importar.
- **srgb_displayp3**: el mismo naranja que la fila central: convertido al importar.
- **srgb_texture from its node graph**: el mismo naranja: la constante hereda el espacio de color de su grafo.
- **studio_log ( unknown )**: un espacio desconocido se deja como está ( queda en el registro ): coincide con la esfera No conversion.

**Reference**

- **lin_rec709 reference**: el naranja de referencia, escrito en lin_rec709.
- **lin_rec709 reference**: el naranja de referencia, escrito en lin_rec709.
- **lin_rec709 reference**: el naranja de referencia, escrito en lin_rec709.
- **lin_rec709 reference**: el naranja de referencia, escrito en lin_rec709.
- **lin_rec709 reference**: el naranja de referencia, escrito en lin_rec709.
- **lin_rec709 reference**: el naranja de referencia, escrito en lin_rec709.
- **lin_rec709 reference**: el naranja de referencia, escrito en lin_rec709.
- **lin_rec709 reference**: el naranja de referencia, escrito en lin_rec709.
- **lin_rec709 reference**: el naranja de referencia, escrito en lin_rec709.

**No conversion**

- **no conversion**: los mismos números sin convertir: lo que verías si se ignorara el espacio de color.
- **no conversion**: los mismos números sin convertir: lo que verías si se ignorara el espacio de color.
- **no conversion**: los mismos números sin convertir: lo que verías si se ignorara el espacio de color.
- **no conversion**: los mismos números sin convertir: lo que verías si se ignorara el espacio de color.
- **no conversion**: los mismos números sin convertir: lo que verías si se ignorara el espacio de color.
- **no conversion**: los mismos números sin convertir: lo que verías si se ignorara el espacio de color.
- **no conversion**: los mismos números sin convertir: lo que verías si se ignorara el espacio de color.
- **no conversion**: los mismos números sin convertir: lo que verías si se ignorara el espacio de color.
- **no conversion**: los mismos números sin convertir.
- **no conversion**: los mismos números sin convertir.

### Imágenes

( `Images.mtlx` )

Los nodos de imagen se convierten en muestras de textura. Las imágenes de color se convierten desde su espacio; las de datos se leen como lineales. Cada muestra conserva sus modos de dirección ( periodic, clamp, mirror, constant ) y el filtro closest.

**Imágenes de color**

- **srgb_texture ( reference )**: la carta tal como se pintó: pasos de gris y parches saturados.
- **raw**: más claro y deslavado: raw lee el archivo como datos lineales.
- **g22_rec709**: casi igual que srgb_texture: una curva de 2.2 en el grafo.
- **adobergb**: parches más saturados: los primarios más amplios de Adobe RGB.

**Otras imágenes**

- **3x tiling, clamp address**: la carta una vez en una esquina, con sus téxeles del borde estirados sobre el resto.
- **3x tiling, mirror address**: se repite 3x3, una copia sí y otra no invertida, así que se unen sin costuras.
- **3x tiling, constant address**: la carta una vez en una esquina, negro en lo demás.
- **40x tiling, closest filter**: parches nítidos y pixelados: cada muestra lee un solo téxel.
- **Roughness image**: oro con franjas alternas nítidas y borrosas.
- **Normal map**: una cuadrícula de bultos redondos, iluminados desde el lado del sol.
- **camera_log ( unknown )**: leído como datos lineales, igual que raw: los espacios desconocidos quedan en el registro.

### Nodos de ruido

( `Noise.mtlx` )

Los nodos de ruido de MaterialX se importan a la versión de Mikoto del ruido del propio MaterialX, así que los patrones coinciden con los de otros renderizadores. Un número de octavas que venga de una constante o de una entrada del grafo se resuelve; solo uno calculado se lee como 3.

- **noise2d ( UV x 8 )**: manchas suaves que siguen las UV.
- **noise3d**: manchas 3D suaves, continuas por toda la esfera.
- **fractal3d 5 octaves**: detallado, como nubes.
- **cellnoise3d**: bloques de color plano con bordes duros, un valor al azar por celda.
- **worleynoise3d distance**: distancia al punto de celda más cercano: centros oscuros, bordes claros.
- **worleynoise3d solid**: celdas planas irregulares.
- **fractal3d, octaves from a graph input**: tan detallado como la esfera de 5 octavas o más: el número, 7, viene de la entrada 'detail' del grafo y se resuelve.

### Definiciones de nodos

( `Functions.mtlx` )

Un nodo que define el archivo ( stripes ) se convierte en una función de material, Functions_stripes.mfunc. Los nodos de la biblioteca con grafo ( checkerboard, ramp4 ) se convierten en funciones compartidas en MaterialX_Library/. hsvtorgb, rgbtohsv, ramplr y ramptb pasan a nodos propios de Mikoto.

- **stripes ( own definition )**: bandas rojas y blancas. Abre el material: su grafo llama a Functions_stripes.mfunc.
- **stripes again, other inputs**: bandas azules y amarillas más finas con la misma función y otras entradas.
- **checkerboard ( library )**: un tablero de cuadros en las UV. Su grafo llama a MaterialX_Library/ND_checkerboard_color3.mfunc, que comparten todos los documentos de la carpeta.
- **ramp4 ( library )**: un degradado de cuatro esquinas sobre las UV, de MaterialX_Library/ND_ramp4_color3.mfunc.
- **hsvtorgb ( native node )**: azul claro ( tono 0.6, saturación 0.8, valor 0.9 ): el nodo HSV to RGB de Mikoto.
- **ramplr ( native nodes )**: de naranja a azul a lo largo de U: un lerp de la coordenada U limitada.
- **surface_unlit ( unsupported )**: gris blanquecino: surface_unlit no se admite, así que el material mantiene sus valores por defecto ( queda en el registro ).

### Variantes y parámetros

( `Variants.mtlx` )

Las entradas de los grafos y las que cambia una variante se convierten en parámetros del material. Cada variante de 'Finish' es una instancia de material de Paint. Selecciona una esfera y mira sus parámetros en el inspector.

- **Paint ( parent )**: rojo moteado. Sus parámetros ( tint, grain, specular_roughness ) aparecen en el inspector.
- **Finish: Cobalt**: azul moteado: una instancia de Paint que cambia tint.
- **Finish: Rough**: rojo moteado, mate y más fino: cambia la rugosidad y el grano.
- **Finish: Lacquered**: verde moteado bajo una capa brillante: la capa es un peso, así que una variante puede activarla.

### Unidades y alfa

( `Units_and_Alpha.mtlx` )

OpenPBR mide la emisión en nits y la película fina en micrómetros; Mikoto convierte las dos, así que cada pareja coincide. Los modos alfa de glTF y la opacidad se convierten en materiales con máscara o con mezcla.

**Unidades**

- **Standard Surface emission 1**: brilla en naranja.
- **OpenPBR 1000 nits**: tan brillante como su vecina de la izquierda: 1000 nits es intensidad 1.
- **Standard Surface thin film 500 nm**: colores de pompa de jabón.
- **OpenPBR thin film 0.5 um**: los mismos colores que su vecina de la izquierda: 0.5 um son 500 nm.

**Alfa**

- **glTF alpha mask**: agujeros redondos de borde duro: máscara alfa con umbral 0.5. Al exportarla es ifgreatereq( alpha, 0.5, 1, 0 ) y se importa de nuevo como máscara.
- **glTF alpha blend 0.4**: azul translúcido.
- **Standard Surface opacity 0.5**: naranja semitransparente ( con mezcla ).
- **USD specular workflow**: plástico verde con un brillo blanco: el flujo especular se lee como metalicidad y rugosidad ( queda en el registro ).

### Volver a importar

( `Reimport_Test.mtlx` )

Abre Reimport_Test.mtlx en un editor de texto, cambia base_color y guarda. El explorador de contenido lo detecta y lo importa de nuevo; la muestra toma el color nuevo.

- **Reimport_Test**: cambia su color en Reimport_Test.mtlx y guarda: la esfera lo sigue.

Las texturas de `Assets/MaterialX/textures` ( carta de color, franjas de rugosidad, bultos de normales, recorte alfa ) se generaron para este proyecto.
