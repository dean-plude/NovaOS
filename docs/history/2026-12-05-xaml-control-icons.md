## Arrows and check marks in XAML controls

XAML's own control templates draw their small symbols from the icon font
too (`SymbolThemeFontFamily`, "Segoe Fluent Icons, Segoe MDL2 Assets"):
the scroll bar's arrows, the flip view's and calendar's previous and next
buttons, the time picker's Accept button and the app bar's "more" button.
Nova Icons now has those as well, beside the check mark, chevrons and
"more" icon it already had for check boxes, combo boxes and menus.

- `tests/tools/test_icon_font.py` checks every icon maps to a drawn glyph.
