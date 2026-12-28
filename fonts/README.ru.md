[English](README.md) | **Русский**

# Шрифты локализации (этап UX 6)

- `PressStart2P-Regular.ttf` — Press Start 2P (Cody «CodeMan38» Boisclair), SIL Open
  Font License 1.1 (`OFL-PressStart2P.txt`). Растеризован в её родном размере 8 px
  скриптом `tools/assets/ps2p_glyphs.py` в `tools/assets/ps2p_glyphs.json`: 8x8-начертание
  латыни и кириллицы языковых банков (build_locale.py).
- GNU Unifont (`unifont.otf`, GPLv2+ с исключением для встраивания шрифтов / SIL OFL 1.1)
  НЕ включается в бандл: `tools/assets/unifont_glyphs.py` читает его из пакета nixpkgs
  (`nix-build '<nixpkgs>' -A unifont`, `share/fonts/opentype/unifont.otf`), а нужные ему
  растеризованные 16-px битмапы лежат в `tools/assets/unifont16_glyphs.json` —
  CJK-языковые банки строятся из этого кэша одного.