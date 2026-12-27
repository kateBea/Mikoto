# Flujo de escenas

La estructura de juego de Unreal en Mikoto: una Game Instance que sobrevive a todos los niveles, un GameMode y un GameState por nivel, una subescena que entra y sale, fundidos entre escenas y una escena de carga.

Primero se abre la escena de título. Pulsa Intro: la pantalla se funde a la escena de carga mientras el Nivel 1 se lee en segundo plano, y luego al Nivel 1. Recoge las monedas y pisa la salida verde para llegar al Nivel 2; su salida vuelve al título, que muestra los totales de la partida.

En el Nivel 1, la placa naranja trae la sala extra ( `Scene/Bonus_Room.mktscn` ) junto al nivel y la vuelve a quitar.

## Estaciones

### Nivel 1

Cinco monedas y una salida verde. El total de arriba viene de un GameInstanceSubsystem, así que sigue contando en el siguiente nivel, mientras que el GameMode y el GameState de este nivel terminan con él. La placa naranja trae la sala extra.

### Nivel 2

Las mismas reglas, creadas de nuevo. Su salida vuelve al título.

## Qué se ejecuta y dónde

- `FlowGame` es la Game Instance ( Ajustes del proyecto > Game classes ). Empieza con Play y termina con él.
- `ScoreSubsystem` es un GameInstanceSubsystem: se crea solo y conserva las monedas y los niveles en cada `SceneManager.LoadScene`.
- `LevelMode` ( el GameMode por defecto ) y `LevelState` ( el GameState por defecto ) se crean de nuevo con cada nivel. `Goal` pide al GameMode que termine el nivel; `Coin` cuenta en el GameState.
- `StreamSwitch` llama a `SceneManager.LoadSceneAdditive` y `UnloadScene`; `TitleMenu` llama a `SceneManager.LoadSceneWithLoadingScreen`; `LoadingScreen` muestra `SceneManager.LoadingProgress`.
- Durante Play, la jerarquía muestra la capa de juego bajo `Game`: `Game Instance`, `Level rules` y `Screen fade`.

WASD camina, Shift corre, Espacio salta; mantén el botón derecho del ratón para girar la vista.
