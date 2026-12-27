# Nubes volumétricas

Nubes para volar a través de ellas: un campo de cúmulos, una tormenta con relámpagos, formas precalculadas con una pequeña simulación de fluidos y una que un objeto aparta.

Pulsa Play y vuela; Shift te hace ir más rápido.

## Estaciones

### Campo de cúmulos

Cada nube crece de una semilla: un cono de lóbulos que el ruido va comiendo. Entra volando: el detalle se hace cada vez más fino.

### Banco de tormenta

Una nube ancha y oscura. Los relámpagos la iluminan desde dentro.

### Corriente ascendente precalculada

Aire caliente que sube, simulado una vez y guardado como una cuadrícula. Se mueve con el viento, pero nada se simula mientras juegas.

### Banco precalculado

Estratocúmulos bajos y anchos, hechos del mismo modo.

### Sombras

Una cresta y una placa plana proyectan sus sombras sobre las nubes. El punto ámbar y el foco azul también dan sombras dentro de la nube.

### Interacción

Una bola dentro de una nube la aparta y deja una estela. Mueve *Cloud interaction* en la escena.

## Pruébalo en el editor

- El actor de una nube tiene su lugar, tamaño y viento; su **Material de volumen** tiene densidad, dispersión y erosión.
- *Cloud shape bake*, en el material, ejecuta la simulación de fluidos en segundo plano. Guarda el material para conservar el resultado.
- **Renderizador > Nubes volumétricas** tiene resolución, pasos y vistas de depuración para densidad, distancia y pasos.

Puede haber ocho nubes propias activas a la vez.

## Fuentes

[Nubis Cubed](https://www.guerrilla-games.com/read/nubis-cubed) de A. Schneider, Guerrilla: de ahí vienen las ideas de las distancias precalculadas y del ruido por capas. Los datos y el código de aquí son propios de Mikoto.
