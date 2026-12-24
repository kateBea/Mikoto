# UI Basic

Game interfaces written as HTML and CSS ( RmlUi documents ): a main menu and a HUD over the screen, and three kiosks in the world, each driven by the same small class in C#, Lua and C++. Open it from the World selector, press Play, then click the Game view.

## What to try

1. **The main menu** ( `UI/MainMenu.rml`, `MainMenu.cs` ): Play hides it, the slider sets the master volume, Quit closes a built game. Esc brings it back. The arrow keys and Enter, or a gamepad's d-pad and south button, move between the buttons.
2. **The HUD** ( `UI/Hud.rml`, `Hud.lua` ): time, frame rate and a pulsing bar, set through the document's data model. Its body has `pointer-events: none`, so clicks pass through to the game.
3. **The kiosks** ( `UI/Kiosk.rml`, `Kiosk` in each language ): world panels. Walk up and click: +1 counts ( `WasClicked` ), Reset is a data event ( `TakeEvent` ), Greet reads the text field ( `GetValue` ), and the bar follows a bound value ( `SetNumber` ).

Walk with WASD; hold the right mouse button to orbit.

## How it fits together

- An actor shows a document with a **UI Document** component ( Add Component > UI ): its `.rml` file, Screen or World panel, order and visibility.
- Styles are `.rcss` files the document links. RmlUi has no default styles, so `UI/Common.rcss` makes blocks of `div`, `p` and headings and styles the buttons, fields, sliders and bars.
- A document declares its data in its head:

  ```html
  <data-model name="hud">
      <var name="fps" value="0"/>
  </data-model>
  ```

  and shows it with `{{fps}}`. Scripts set it with `SetNumber( "fps", 60 )`.
- Elements are found by `id`: `SetText`, `SetClass`, `SetStyle`, `GetValue`, `WasClicked`.
- Save an `.rml` or `.rcss` file while the game runs: the Game view shows the change. Select the actor and tick **Inspect elements** to see RmlUi's element tree.

UI Advanced builds a whole game interface in C#.
