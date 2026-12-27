# Referencia: MIS de Veach

La prueba de Eric Veach para el muestreo por importancia múltiple (tesis, 1997, figura 9.2). Cuatro placas de metal, desde casi un espejo (arriba) hasta satinada (abajo), reflejan cuatro esferas emisoras de la misma potencia cuyos radios van de 3 cm a 90 cm, así que las pequeñas son mucho más brillantes.

- Muestrear solo las luces da ruido en las placas lisas que reflejan las luces grandes.
- Muestrear solo la BSDF da ruido en las placas rugosas que reflejan las luces pequeñas.
- El muestreo por importancia múltiple dibuja limpios todos los brillos: una casilla con ruido apunta a un peso mal calculado.

Las rugosidades de las placas son alfa GGX 0,005, 0,02, 0,05 y 0,1, como en la versión de Mitsuba; las radiancias de las luces siguen 1 / r², con 800 en la más pequeña. Una luz de área tenue ilumina el fondo.

## Fuentes

[Tesis de Veach, capítulo 9](https://graphics.stanford.edu/papers/veach_thesis/), [PBRT 13.4](https://pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/Path_Tracing).
