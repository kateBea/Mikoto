# Laboratorio de personajes

Un pequeño reparto que usa un mismo grafo de animación: caminar, apuntar, recargar corriendo, esquivar, trepar y derribar caballeros.

Ábrelo desde el selector de mundos, pulsa Play y haz clic en la vista de juego.

| Tecla | |
| --- | --- |
| WASD, Shift | Caminar, correr |
| Botón izquierdo | Disparar; la heroína apunta un momento después |
| E | Levantar o bajar la ballesta; apuntando, camina de lado |
| R | Recargar, también corriendo |
| Q | Esquivar hacia donde apuntan las teclas, o hacia atrás |
| Espacio | Saltar |
| Botón derecho, rueda | Mirar alrededor, acercar |

## Qué hay y dónde

- **`Assets/Animation/Adventurer.mktanimgraph`**: el grafo de la heroína, los caballeros y el robot. Una máquina de estados mueve el cuerpo; su estado Move es un espacio de mezcla entre la velocidad lateral y la frontal. Una segunda mueve los brazos y se pone sobre la primera mediante la máscara UpperBody. Su primer estado no tiene pose, así que se ve el cuerpo hasta que los brazos tienen algo que hacer. Selecciona a la heroína en Play y abre el grafo para verlo.
- **`Assets/Animation/Onlooker.mktanimgraph`**: el grafo útil más pequeño, dos estados y un disparador.
- **`Assets/Models/Rogue.glb.mktclips`**: los eventos de los clips (`Step`, `Shot`, `Loaded`) y el movimiento de la raíz. Haz doble clic en un clip en el grafo de animación para editarlos. `LabHero.OnAnimationEvent` oye los eventos; la esquiva mueve a la heroína con el movimiento de su raíz.
- **`Assets/Models/Rogue.glb.mktrig`**: el rig de la heroína, hecho a partir del esqueleto y con el ajuste de pies activado. Los demás personajes usan el rig que recibe solo todo esqueleto de persona.
- **La maga y el bárbaro**: objetivos puestos en el Inspector (Animator, Goals). El `RightHand` de la maga sigue el mango de la manivela, y el `LookAt` del bárbaro sigue la cabeza de la heroína.
- **El robot**: otro esqueleto con el mismo grafo. Los clips de la pícara se trasladan a él.
- **Los caballeros**: su Ragdoll es Powered, así que los golpes los sacan de la animación y vuelven a ella. Tras tres golpes pasan a Limp, caen, y se levantan con el clip que empieza más parecido a como están tumbados.

La pícara es el único modelo con clips. Los caballeros, la maga y el bárbaro no tienen y usan los suyos, porque un grafo trae los clips de su propio modelo.

## Estaciones

### Un solo grafo

Todos menos los espectadores usan Adventurer.mktanimgraph. Haz doble clic en él en el explorador de contenido: un espacio de mezcla camina y corre, unos estados saltan y esquivan, y una capa recarga por encima. Selecciona a la heroína en Play y el grafo muestra lo que está activo.

### Clips que hablan

Cada paso, el disparo y la recarga se oyen porque lo dicen sus clips: eventos en los ajustes del clip. La esquiva lleva a la heroína con el movimiento de su raíz. Recarga con R mientras corres.

### Una mirada y una mano

El objetivo LookAt del bárbaro está unido a tu cabeza, y el RightHand de la maga a la manivela: objetivos de sus rigs, puestos en el Inspector. Ningún script gira una articulación.

### Los pies en el suelo

Camina y párate donde quieras sobre los bloques, las escaleras y la rampa. El rig pone cada pie donde está el suelo y baja la cadera para ello.

### Otro esqueleto

El robot usa el mismo grafo con los mismos clips, hechos para otro cuerpo. El motor los traslada de articulación en articulación; su script solo copia tus números.

### Golpe, caída, arriba

Los ragdolls de los caballeros tienen fuerza: la física sigue a la animación. Un virote empuja la parte que toca; el tercero derriba al caballero, que se levanta donde ha caído.

## Créditos

- Personajes y animaciones: [KayKit Adventurers](https://kaylousberg.itch.io/kaykit-adventurers) de Kay Lousberg, CC0. Las partes y el equipo de cada personaje están unidos en una malla, a una escala de 1,8 m, y los clips de esquiva recibieron movimiento de raíz.
- Robot: Xbot de Animation Playground, de [nitwit.friends](https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf), CC BY 4.0.
- Sonidos: hechos para esta demo.
