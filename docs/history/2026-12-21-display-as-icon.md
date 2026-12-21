## Display As Icon

oledlg's Insert Object and Paste Special dialogs showed Display As Icon
greyed out, because handing back an icon means handing back a metafile,
and gdi32 had none until [today](2026-12-21-metafiles.md). The check box
works now. In Insert Object it is offered for a new object and for one
made from a file. In Paste Special it is offered for the entries a
program marks `OLEUIPASTE_ENABLEICON`. With it checked, OK hands back
`IOF_CHECKDISPLAYASICON` or `PSF_CHECKDISPLAYASICON`, plus `hMetaPict`:
a `CF_METAFILEPICT` picture of the object's icon with its name under it,
which the program shows in the document where the object goes.

The pictures come from three new ole32 functions: `OleGetIconOfClass`,
`OleGetIconOfFile` and `OleMetafilePictFromIconAndLabel`. A class's icon
is its registry `DefaultIcon`. A file's icon is the one the shell shows
for it. Both fall back to the application icon. The label is the class's
short name, the file's name, or the clipboard source's type.
`OleMetafilePictFromIconAndLabel` draws the icon centred above the label,
in the icon title font, into a Windows metafile with an
`MM_ANISOTROPIC` window the size of the drawing, and gives its extent
in HIMETRIC, as programs expect. Change Icon, which lets the user pick
another icon, still answers Cancel.
