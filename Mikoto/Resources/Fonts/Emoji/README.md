# Noto Color Emoji

Bundled fallback for colour emoji in text. Source: [googlefonts/noto-emoji v2.051](https://github.com/googlefonts/noto-emoji/tree/8998f5dd683424a73e2314a8c1f1e359c19e8742/fonts).

`NotoColorEmoji.ttf` is licensed under the SIL Open Font License; see `LICENSE.txt`. Keep both files when redistributing engine resources.

Mikoto shapes supported emoji clusters with HarfBuzz and rasterizes CBDT/CBLC or COLR v0 colour glyphs with FreeType. COLR v1 paint graphs and SVG glyphs are not implemented. Emoji coverage and joined sequences depend on the fallback font. Ordinary letters are drawn from the font's outlines; general complex-script shaping is separate work.

## Debug layer

Set `text_rendering = true` in `[debug]` in `app-config.toml`. F10 hides/shows the window. Edit `Resources/Editor/Previews/Text/Unicode and emoji.txt` as UTF-8 and click **Reload sample**. The independent debug scene is not saved into your project. Controls compare fonts, repeated passages, scroll position, opacity and outlines.

Outlines, shadows and glow follow the distance to a letter's curves. Colour emoji take none of them, nor the text's colour, but follow its opacity.
