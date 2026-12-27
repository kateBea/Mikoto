# Barrio de vídeos

Un pueblo pequeño de casas, apartamentos y un cine al aire libre donde once pantallas reproducen vídeos, cada una con su sonido, e iluminan lo que tienen alrededor.

Pulsa Play y camina con WASD. **I** apaga y enciende la colocación de los pies en los escalones.

## Estaciones

### La primera casa

Cinco pantallas en dos plantas: un proyector y un televisor de salón abajo con espectadores delante, uno en la cocina y dos escritorios arriba. Entra: el sonido sube al acercarte.

### La segunda casa

Un televisor enorme. El suelo y las paredes toman sus colores, porque la luz de al lado lee la imagen que se está reproduciendo.

### La tercera casa

Un cine propio, con proyector y pantalla curva.

### Los apartamentos

Dos edificios con dos viviendas amuebladas cada uno, una escalera exterior y un televisor en el salón de abajo.

### El cine al aire libre

Bancos ante una gran pantalla. Vuelve con la calidad del menú en *Low* y en *Ultra* para comparar los reflejos en el pavimento.

### La valla publicitaria

Un anuncio sobre la calle, lo bastante brillante para iluminar la acera a plena luz del día.

## Cómo funciona

- Las pantallas son mallas cuyo material brilla con el vídeo. Una luz rectangular junto a cada una la tiene como **Fuente de emisión**, así que su luz lleva los colores de la imagen. Con *Emisión del material* apagada tiene un solo color.
- Diez personas recorren tres rutas, se paran ante las pantallas y se esquivan: `VideoTownRoutes.cs` tiene los puntos, y el Inspector de cada persona, la ruta y la velocidad.
- En seis jardines caen hojas de un solo efecto, `Assets/Particles/Falling leaves.mktpart`.
- Los suelos brillantes reflejan las pantallas con **Reflejos estocásticos en espacio de pantalla** ( panel del renderizador ).

## Créditos

- [Low Poly House Interior](https://sketchfab.com/3d-models/low-poly-house-interior-62b1714ef66f4e0d9f42dcd12efb3f52) de Paolo Mercogliano, [CC BY 4.0](http://creativecommons.org/licenses/by/4.0/)
- [Modern apartment interior](https://sketchfab.com/3d-models/modern-apartment-interior-400c9069181a4342a7142433dfa3466e) de Katydid, CC BY 4.0
- [Generic white digital Projector](https://sketchfab.com/3d-models/generic-white-digital-projector-0a314ba660ee405db0df4e0c422fcd12) de assetfactory, [Sketchfab Standard](https://sketchfab.com/licenses)
- [Basic PC Monitors](https://sketchfab.com/3d-models/basic-pc-monitors-58a2dba70e4f4752962ee98a9d6827be) de Sousinho, CC BY 4.0
- [Retro TV](https://sketchfab.com/3d-models/retro-tv-6805b862171343cba7ba261ff10579f9) de ItsRobin, CC BY 4.0
- [TV](https://sketchfab.com/3d-models/tv-1b7eff20a86b4cc692bc4222ac1ac252) de CN Entertainment, CC BY 4.0
- [Xbot multiple animations](https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf) de nitwit.friends, CC BY 4.0
- [Scanned Plants and Grass](https://sketchfab.com/3d-models/scanned-plants-and-grass-free-download-d0fbc8fecfbb40bf9029bc97b6e9e122) de Kless, CC BY 4.0
- [Realistic Vine plants](https://sketchfab.com/3d-models/realistic-vine-plants-3d-model-free-d7a591201b904a66a114ebb9347bc6b8) de iGauravRajput, CC BY 4.0
- [Lemon Leaf](https://sketchfab.com/3d-models/lemon-leaf-0ecdce2705c649638c7d4d791899e1bd) de YouniqueĪdeaStudio, CC BY 4.0
- Cielo: Farm Field, pure sky, Poly Haven, CC0. Fuente: JetBrains Mono, SIL Open Font License.
- Ladrillos y hierba: `Assets/Textures/Brick_Credits.txt` y `Grass_Credits.txt`. Las grabaciones las aportó el dueño del proyecto.
- Reflejos según [Frostbite, Stochastic Screen-Space Reflections](https://advances.realtimerendering.com/s2015/Stochastic%20Screen-Space%20Reflections.pptx) y [AMD FidelityFX SSSR](https://github.com/GPUOpen-Effects/FidelityFX-SSSR).
