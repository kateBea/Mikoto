# El tiempo

Una calle, un campo y un lago, y todo el tiempo que hay: lluvia que llena charcos, nieve que cubre tejados, niebla, y truenos que llegan después de su relámpago.

Pulsa Play y camina con WASD de la calle al lago. Elige *Weather* en *Try it*, o deja que cambie solo.

## Estaciones

### La calle

Elige *Downpour* y espera. Primero se oscurece el suelo, luego crecen charcos en sus huecos, con los anillos de las gotas. Con *Clear* vuelve a secarse, los charcos al final. Las farolas se encienden cuando oscurece.

### Bajo el techo

Aquí no cae lluvia y el suelo sigue seco: el motor mira la escena desde arriba y sabe qué está cubierto. Las gotas corren por el borde del techo.

### El campo

Con *Snow*, mira la hierba y los árboles: la nieve se posa en lo que mira hacia arriba y deja libre la parte de abajo. El viento dobla la hierba, y se lleva consigo la lluvia y la nieve.

### El lago

La lluvia dibuja anillos en el agua. En una *Thunderstorm*, cuenta desde el destello hasta el trueno: tres segundos son un kilómetro, como fuera.

## Cómo funciona

- Un componente **Weather** para todo el mundo guarda el estado: lluvia en milímetros por hora, temperatura, hasta dónde se ve, y relámpagos. Por debajo de 0 °C nieva. Un segundo con una caja da su propio tiempo a un valle o a una habitación.
- `WeatherCycle.cs` llama a `Weather.TransitionTo` con uno de los diez ajustes y un tiempo.
- El suelo sigue solo. *Ground speed*, en el componente, decide lo rápido que va: aquí una hora pasa en 15 segundos.
- Los scripts pueden preguntar por el tiempo en cualquier lugar: `Weather.IsSheltered`, `GetWetnessAt`, `GetSecondsToThunder`.

## Créditos

Árboles y hierba: `../Shared/Vegetation/Island/ATTRIBUTION.txt` y `../Shared/Vegetation/Meadow`.
