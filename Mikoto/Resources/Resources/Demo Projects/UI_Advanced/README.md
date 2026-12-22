# UI Advanced

A whole game interface in C# with RmlUi documents: a title screen with tabs, settings, effects and credits, a HUD with health, counters and notifications, an inventory, a shop on a panel in the world, a dialogue with typed lines and choices, and a pause menu built in code. Open it from the World selector, press Play, then click the Game view.

## Playing

Start from the title screen. Walk with WASD and hold the right mouse button to orbit. Pick up the eight crystals, sell them at the shop ( click its panel ), buy the crown, and talk to the guide with E. I opens the inventory, Esc pauses. Stay off the red pads.

## The screens

Each screen is an actor with a **UI Document** component and the C# behaviour that drives it. They share `GameState.cs`: the mode ( one screen takes the input at a time ), health, crystals, coins, items and notifications.

1. **Title** ( `UI/Title.rml`, `TitleScreen.cs` ): the tabs switch in markup alone ( `data-event-click="tab = 'settings'"` and `data-if` ). The settings bind both ways ( `data-value` on the sliders and the drop-down, `data-checked` on the checkbox ), so the script only reads them on Apply and passes them to `GameSettings`. The credits are a data list in a scrolling box. The card is frosted glass ( `backdrop-filter: blur` ) with a `box-shadow`, and the **Effects** tab shows one tile per layer effect: shadows, `filter`, `mask-image`, `backdrop-filter`, and clipping to rounded and rotated shapes.
2. **HUD** ( `UI/Hud.rml`, `Hud.cs` ): health drives the bar's width and a low-health class that pulses ( `data-style-width`, `data-class-low` ); the notifications are a data list whose new rows slide in; a red edge shows while on a hazard. Its body has `pointer-events: none`.
3. **Inventory** ( `UI/Inventory.rml`, `InventoryWindow.cs` ): a grid from a data list; clicking a slot calls `select(i)`, which the script takes with `TakeEvent( "select" )` and reads from `EventArgument`.
4. **Shop** ( `UI/Shop.rml`, `ShopPanel.cs` ): a world panel on the kiosk. Its rows are a data list with `buy(i)` buttons that grey out while coins fall short ( `data-class-poor="item.price > coins"` ).
5. **Dialogue** ( `UI/Dialogue.rml`, `DialogueBox.cs` ): the line types out with `SetText`, and the choices are buttons written into the page with `SetRml`.
6. **Pause** ( `PauseMenu.cs` ): no file; the game blurs behind it. `UiBuilder` writes the RML in code and `LoadRml` shows it. Save as RML writes it to `Assets/UI/PauseMenu.rml`; with the actor selected in Play, the Inspector's Save as file does the same and opens the file instead.

## Styles

`UI/Common.rcss` styles the controls ( RmlUi has no default styles ), `UI/Game.rcss` holds the shared animations, and each screen has its own sheet. Gradients ( `linear-gradient`, `radial-gradient` ), transitions and keyframe animations are CSS. Save any `.rml` or `.rcss` file during Play: the Game view reloads it, keeping the data the scripts set. Tick **Inspect elements** on a UI Document to see RmlUi's element tree.

UI Basic shows the same pieces one at a time, in C#, Lua and C++.
