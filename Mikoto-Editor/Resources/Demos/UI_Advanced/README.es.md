# Interfaz avanzada

Una interfaz de juego completa en C# con documentos de RmlUi: pantalla de título con pestañas, ajustes, efectos y créditos, un HUD con salud, contadores y avisos, un inventario, una tienda en un panel del mundo, un diálogo con texto que se escribe y opciones, y un menú de pausa hecho en código. Ábrela desde el selector de mundos, pulsa Play y haz clic en la vista de juego.

## Cómo se juega

Empieza en la pantalla de título. Camina con WASD y mantén el botón derecho del ratón para girar la vista. Recoge los ocho cristales, véndelos en la tienda ( haz clic en su panel ), compra la corona y habla con el guía con E. I abre el inventario y Esc pausa. No pises las placas rojas.

## Las pantallas

Cada pantalla es un actor con un componente **Documento de IU** y el comportamiento en C# que lo maneja. Comparten `GameState.cs`: el modo ( solo una pantalla recibe la entrada a la vez ), salud, cristales, monedas, objetos y avisos.

1. **Título** ( `UI/Title.rml`, `TitleScreen.cs` ): las pestañas cambian solo con marcado ( `data-event-click="tab = 'settings'"` y `data-if` ). Los ajustes se enlazan en los dos sentidos ( `data-value` en los deslizadores y la lista desplegable, `data-checked` en la casilla ), así que el script solo los lee al pulsar Apply y los pasa a `GameSettings`. Los créditos son una lista de datos en una caja con desplazamiento. La tarjeta es de vidrio esmerilado ( `backdrop-filter: blur` ) con `box-shadow`, y la pestaña **Efectos** muestra una baldosa por cada efecto de capa: sombras, `filter`, `mask-image`, `backdrop-filter` y recorte a formas redondeadas y giradas.
2. **HUD** ( `UI/Hud.rml`, `Hud.cs` ): la salud controla la anchura de la barra y una clase de salud baja que palpita ( `data-style-width`, `data-class-low` ); los avisos son una lista de datos cuyas filas nuevas entran deslizándose; un borde rojo aparece mientras estás en peligro. Su cuerpo tiene `pointer-events: none`.
3. **Inventario** ( `UI/Inventory.rml`, `InventoryWindow.cs` ): una cuadrícula hecha con una lista de datos; al hacer clic en un hueco se llama a `select(i)`, que el script recoge con `TakeEvent( "select" )` y lee de `EventArgument`.
4. **Tienda** ( `UI/Shop.rml`, `ShopPanel.cs` ): un panel del mundo en el quiosco. Sus filas son una lista de datos con botones `buy(i)` que se ponen grises cuando faltan monedas ( `data-class-poor="item.price > coins"` ).
5. **Diálogo** ( `UI/Dialogue.rml`, `DialogueBox.cs` ): la frase se va escribiendo con `SetText`, y las opciones son botones que se escriben en la página con `SetRml`.
6. **Pausa** ( `PauseMenu.cs` ): sin archivo; el juego se desenfoca detrás. `UiBuilder` escribe el RML en código y `LoadRml` lo muestra. Save as RML lo guarda en `Assets/UI/PauseMenu.rml`; con el actor seleccionado en Play, Guardar como archivo del Inspector hace lo mismo y además abre el archivo.

## Estilos

`UI/Common.rcss` da estilo a los controles ( RmlUi no trae estilos por defecto ), `UI/Game.rcss` contiene las animaciones compartidas, y cada pantalla tiene su propia hoja. Los degradados ( `linear-gradient`, `radial-gradient` ), las transiciones y las animaciones por fotogramas clave son CSS. Guarda cualquier archivo `.rml` o `.rcss` durante Play: la vista de juego lo recarga y conserva los datos que pusieron los scripts. Marca **Inspeccionar elementos** en un Documento de IU para ver el árbol de elementos de RmlUi.

UI Basic muestra las mismas piezas de una en una, en C#, Lua y C++.
