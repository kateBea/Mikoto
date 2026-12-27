# Pelo y pelaje

Pelo mechón a mechón, dibujado como cintas orientadas a la cámara e iluminado con el modelo de campo lejano de Karis; se da sombra a sí mismo con la cuadrícula de densidad de cada peinado, con las cascadas del sol encima. *Renderer*, en *Try it*, cambia al trazado de rutas, donde cada mechón se traza como dos tiras cruzadas y se ilumina con el modelo de pelo de Chiang. El pelo en movimiento reinicia la imagen trazada, así que apaga la simulación de un peinado, o pausa, para verla limpia.

## Estaciones

### Guías y simulación

Sobre esta cabeza sopla un área de viento con ráfagas ( WindAreaComponent ).

Cada guía da un paso de Verlet con gravedad y arrastre hacia el viento, a = g + k ( w - v ). Luego, por cada iteración de restricciones:

- forma global: lleva los puntos cercanos a la raíz hacia la pose
- forma local: mantiene la curvatura de cada segmento respecto a su padre
- longitud: seguir al líder ( Mueller et al. 2012 )
- colisión: la esfera de la cabeza

Los dos primeros puntos quedan fijos al cuero cabelludo.

Los demás mechones suman el desplazamiento de su guía a su propia pose. Inspector: Pelo y pelaje > Simulación ( rigidez, amortiguación, viento ).

### Melanina y color

Las fibras absorben luz según su melanina ( d'Eon et al. 2011 ):

- sigma_a = eumelanina ( 0.419, 0.697, 1.37 ) + feomelanina ( 0.187, 0.4, 1.05 ) por unidad de radio

Poca eumelanina da rubio y mucha, negro; la feomelanina lo vuelve rojo.

O elige un color: sigma_a se calcula a partir de él y de la rugosidad azimutal ( Chiang et al. 2016, ec. 9 ).

El modelo de ráster usa el color de una sola pasada C = exp( -4 sigma_a ): TT ~ C^( 0.5 ... ), TRT ~ C^( 0.8 / cos theta_d ), y R queda blanco.

### Rizos, mechones, rugosidad

Peinados procedurales ( Pelo y pelaje > Forma ):

- el radio y las vueltas del rizo enrollan una hélice alrededor de cada mechón
- la agrupación junta las puntas hacia la guía de su grupo
- la caída sigue la gravedad y el encrespado dobla cada segmento

La rugosidad longitudinal beta_m ensancha los brillos a lo largo de la fibra ( 0.12 nítido, 0.5 suave ); la rugosidad azimutal beta_n reparte la luz a su alrededor. La inclinación de la cutícula alpha ( 2 grados ) desplaza R hacia la raíz y TRT hacia la punta: dos brillos separados.

Peinados importados: haz doble clic en un .abc en el explorador de contenido ( curvas de Alembic -> .mkgroom ) y arrástralo a un peinado.

### Pelaje sobre mallas

El pelaje crece de la malla de la entidad ( fuente: Fur on mesh ): las raíces se reparten por el área de los triángulos, crecen según la normal interpolada y hay una guía por mechón.

En una malla con esqueleto ( tú ), cada raíz de guía se une a las cuatro articulaciones con más peso del vértice más cercano; en cada fotograma su marco es la mezcla lineal de las matrices de esas articulaciones.

Sombra propia: cada peinado reparte el área proyectada de sus mechones en una cuadrícula de 32^3; la luz se atenúa al recorrerla, así que el interior del pelaje queda oscuro.

### Nivel de detalle

Mira a lo largo de la fila de la derecha: el mismo peinado de 6 a 51 m.

Cuando un mechón se ve más fino que 1/4 de píxel ( strand pixels ), solo se dibuja una fracción f de los mechones, elegidos con un paso primo para que se repartan por todo el peinado, cada uno 1 / f más ancho: la cobertura proyectada se mantiene ( Huang et al. 2025, LOD de pelo de UE5 ). Los mechones más finos que un píxel se dibujan de un píxel de ancho con su cobertura como opacidad, mezclados sin ordenar ( OIT ponderada, McGuire y Bavoil 2013 ).

Inspector: Pelo y pelaje > Nivel de detalle.

## Controles

Pulsa Play y haz clic en Game. WASD camina respecto a la cámara, Shift corre, Espacio salta, el botón derecho gira la vista, la rueda acerca y R reinicia. El control del personaje, la cámara orbital y la colocación de los pies son del comportamiento ThirdPersonPlayer que comparten las demos.

Cada peinado es un componente Pelo y pelaje; selecciona uno para cambiar en vivo su forma, aspecto, simulación y nivel de detalle. La atribución del modelo del personaje está en Assets/Models/Character/license.txt.
