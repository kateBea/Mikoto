# Arena

Un pequeño juego de disparos para hasta cuatro jugadores, o para uno contra blancos móviles. Una máquina decide lo que ocurre; aun así, cada jugador camina y dispara sin esperarla.

Pulsa Play para jugar solo. Para jugar en grupo dentro del editor, elige el número de jugadores con el botón junto a Play y haz clic en una vista para jugarla.

WASD camina, Shift corre, Espacio salta. El botón derecho del ratón mira alrededor y apunta, el izquierdo dispara y **E** abre la puerta que tienes delante.

## Estaciones

### Lugares de salida

Cada jugador empieza en otra esquina. El servidor crea el personaje cuando la máquina del jugador ha cargado la escena y se lo entrega: desde entonces lo mueven sus teclas.

### La casa

Dos puertas que todos pueden usar. El jugador pide al servidor que abra una, y el servidor mira si está a su lado. Solo viaja *abierta* o *cerrada*; cada máquina desliza la puerta por su cuenta.

### Cajas

Cuerpos sueltos que el servidor simula y todos ven. Dispárales o empújalos. Solo se envían a los jugadores cercanos, y no se envía nada mientras están quietos.

### Blancos

Blancos móviles para un jugador, o para una partida entre amigos. Un disparo va al servidor con el momento que vio el jugador. El servidor devuelve todo lo demás a donde estaba entonces, así que lo que parecía un acierto lo es.

### Salud

La cruz verde devuelve la mitad de la salud a quien llegue primero. Quién es, solo lo decide el servidor, así que no puede ocurrir dos veces.

## Prueba una mala conexión

El botón junto a Play también empeora la línea entre los jugadores. Pon *Retardo* a 150 ms y *Paquetes perdidos* al 5 %, y camina: tu propio personaje sigue respondiendo al momento y los demás se mueven con suavidad. **Herramientas > Red** muestra lo que va y viene, y qué actores cuestan más.

## En dos ordenadores

Abre el juego compilado en los dos. En uno pulsa *Host a game* y en el otro *Find a game on this network*. Para un ordenador en otro lugar, escribe la *Dirección* en el actor *Game* y pulsa *Connect*; el router del anfitrión tiene que dejar pasar el puerto UDP 7777.

Un servidor sin ventana, sin tarjeta gráfica y sin jugador propio:

```
MikotoRuntime --project Arena.mktproj --server --port 7777
MikotoRuntime --project Arena.mktproj --connect 192.168.0.7
```

## Scripts

- `ArenaGame.cs` aloja, busca y se une, y da a cada jugador un personaje.
- `ArenaPlayer.cs` se adelanta al servidor al caminar ( `PredictedBehaviour` ), le pide disparar ( `[ServerCall]` ) y muestra lo que dice ( `[ClientCall]`, `[Replicated]` ).
- `ArenaDoor.cs`, `ArenaPickup.cs` y `ArenaTarget.cs` son los ejemplos más pequeños de cada cosa.

Varios jugadores en un mismo editor comparten los campos estáticos de los scripts, porque corren en un solo programa. Lo que pertenece a una partida está aquí en campos de un comportamiento.

El personaje es de Kay Lousberg (KayKit Adventurers, CC0) y pertenece a *Laboratorio de personajes*. Los sonidos se hicieron para estas demos.
