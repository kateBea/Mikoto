# Nubes en el cielo

Buen tiempo: una capa de cúmulos entre 1,2 y 3 km de altura, hasta el horizonte.

Pulsa Play y mira hacia arriba. Las nubes van con el viento y sus sombras cruzan el suelo.

## Estaciones

### Hacia el sol

Las gotas de agua mandan casi toda la luz hacia delante, así que los bordes delante del sol resplandecen.

### De espaldas al sol

Las mismas nubes iluminadas de frente: cimas blancas, bases grises.

### Por encima de la capa

Desde 4 km de altura. Las bases planas y las cimas redondas salen de una curva de altura para cada tipo de nube.

## Cómo funciona

No hay nada precalculado. Cada paso de un rayo de visión pregunta a un mapa del tiempo cuánta nube hay y de qué tipo, una curva de altura da la forma y el ruido come los bordes. **Renderizador > Nubes volumétricas** puede apagar cada parte de la iluminación para comparar.

## Fuentes

- A. Schneider, [Nubis Cubed](https://advances.realtimerendering.com/s2023/Nubis%20Cubed%20(Advances%202023).pdf), SIGGRAPH 2023
- A. Schneider, [The Real-Time Volumetric Cloudscapes of Horizon Zero Dawn](https://www.guerrilla-games.com/read/the-real-time-volumetric-cloudscapes-of-horizon-zero-dawn), 2015
- J. Jendersie, E. d'Eon, [An Approximate Mie Scattering Function for Fog and Cloud Rendering](https://research.nvidia.com/labs/rtr/approximate-mie), 2023
