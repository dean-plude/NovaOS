## Owner-drawn menu bar items get Windows' extra width

An owner-drawn item on the menu bar is now as wide as its owner measures
it, plus two average characters of the menu font, which is what Windows
adds. Lazarus's LCL counts on that space: PeaZip's menu names were cut
short ("Brows", "Organi") once NovaOS used the LCL's own measurement without
the extra. guitest checks that an owner-drawn bar item is wider than its
measured width by a few characters.
