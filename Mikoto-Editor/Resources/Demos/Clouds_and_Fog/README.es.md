# Nubes y niebla

Nubes, bruma y calima en una vista con trazado de rutas: la luz se dispersa dentro de ellas como lo hace en el aire y en las gotas de agua.

Pulsa Play y vuela. La imagen se limpia mientras la cámara está quieta. **Renderer**, en *Try it*, muestra cuánto se le acerca el ráster.

## Estaciones

### Vista general

Sol, un cielo de cúmulos y calima sobre el suelo. Los tres pilares oscuros proyectan sombras a través del aire.

### Bruma baja

Una caja de niebla, densa junto al suelo y más fina hacia arriba. Los pilares recortan en ella franjas oscuras.

### Niebla de una cuadrícula

Una bola de niebla sacada de una cuadrícula 3D de densidades: `Assets/Volumes/SoftSphere.mktvol`.

### Nube de tormenta

Una nube propia, más densa que el cielo de detrás. Mueve su actor y la nube va con él.

## Pruébalo en el editor

- Selecciona una nube o una niebla y haz clic en su material: ahí están la densidad, la dispersión y la absorción. Varios volúmenes pueden compartir un material.
- Suelta otro material de volumen en el campo para cambiarlo.
- El viento está a cero para que la imagen pueda asentarse. Dale algo de viento a una nube para verla moverse.

## Fuentes

- [PBRT: medios](https://pbr-book.org/4ed/Volume_Scattering/Media), [integradores de volumen](https://pbr-book.org/4ed/Light_Transport_II_Volume_Rendering/Volume_Scattering_Integrators), [funciones de fase](https://pbr-book.org/4ed/Volume_Scattering/Phase_Functions)
- Alex Tardif, [GPU Tracing Participating Media](https://alextardif.com/ParticipatingMedia.html)
