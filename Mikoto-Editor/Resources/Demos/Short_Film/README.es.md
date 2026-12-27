# Cortometraje

Dos personajes, tres cámaras y un minuto de historia, hechos en el Sequencer. Cuando termina, la última cámara se desliza hasta la del propio juego y tú sigues caminando.

Pulsa Play y mira. Cuando acabe la película, camina con WASD. **P** la repite y **K** salta al final.

## Estaciones

### Junto al fuego

La sala de la segunda mitad de la película. El invitado te mira mientras corre la película, porque una pista le lleva la cabeza hacia ahí. Ahora vuelve a ser un personaje corriente del juego.

### La mesa

Aquí estaba la segunda cámara, cerca de la vela. Su foco pasó de la llama al fuego en menos de dos segundos: dos claves en la distancia de enfoque de la cámara.

### La puerta

Cuando se abre ocurren tres cosas a la vez: una pista gira la puerta, otra lleva la mano del anfitrión al picaporte y un evento le dice al fuego que hay corriente de aire.

## Míralo en el editor

- Abre `Assets/Sequences/Short_Film.mktsequence` desde el explorador de contenido. Arrastra el tiempo en la regla: la escena lo sigue, y nada en ella cambia de verdad.
- Selecciona una pista para ver sus ajustes a la derecha. *Curves* muestra cómo se mueve el foco de la segunda cámara.
- Activa **auto key**, mueve la puerta o una cámara con el gizmo, y la pista tendrá una clave nueva.
- El actor *Film* tiene el **Reproductor de secuencias**. En su lista de papeles otro actor puede tomar el del anfitrión.

## Cómo entrega el control al juego

La última sección de la pista de cámara se desvanece en tres segundos y medio. En ese tiempo la vista pasa de la cámara de la película a la *Orbit camera*, que ha seguido al anfitrión todo el rato. La pista del anfitrión está en **Conservar al final**, así que se queda donde lo dejó la película.

## Scripts

`Film.cs` reproduce, salta y vuelve a empezar. `FireLight.cs` recibe `OnSequenceEvent`, porque hay una pista de eventos sobre su actor. `FilmHero.cs` espera a que termine la película.

Los personajes son de Kay Lousberg (KayKit Adventurers, CC0) y pertenecen a *Laboratorio de personajes*. Los sonidos se hicieron para esta demo.
