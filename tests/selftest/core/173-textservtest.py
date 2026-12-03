# textservtest: the windowless Rich Edit (userland/textserv/textserv.c) that XAML's TextBox,
# PasswordBox and RichEditBox host: WinUIEdit.dll's CreateTextServices and exported IIDs, and
# the text services driven as a host does (typing, keys, selection, clipboard, undo, limits,
# read-only, lines and word wrap, the mouse, notifications, drawing, a password box), the Text Object
# Model (ITextDocument2, ranges, the selection) and TxDrawD2D; rich text's character formats
# (EM_SETCHARFORMAT/EM_GETCHARFORMAT SCF_SELECTION, Ctrl+B/I/U, TOM fonts, ITextCharacterFormat);
# the context menu asked of the host's IRichEditOleCallback (right button, menu key);
# paragraph alignment (EM_SETPARAFORMAT, Ctrl+E/R/L, TOM ITextPara, ITextParagraphFormat, SPF_SETDEFAULT);
# paragraph indents (start, offset, right: EM_SETPARAFORMAT, TOM ITextPara, ITextParagraphFormat.SetIndents);
# font sizes and faces per character with lines of different heights (EM_SETCHARFORMAT CFM_SIZE/CFM_FACE,
# TOM ITextFont Set/GetSize and Name, ITextCharacterFormat.Size and Name);
# paragraph spacing (space before and after, line spacing rules: EM_SETPARAFORMAT PARAFORMAT2, TOM ITextPara,
# ITextParagraphFormat, the host's PARAFORMAT2);
# highlighted text (EM_SETCHARFORMAT CHARFORMAT2 CFM_BACKCOLOR, TOM ITextFont Set/GetBackColor,
# ITextCharacterFormat.BackgroundColor, TxDraw and TxDrawD2D);
# tab stops (EM_SETPARAFORMAT PFM_TABSTOPS, TOM ITextPara AddTab/GetTab/DeleteTab/ClearAllTabs,
# ITextDocument.SetDefaultTabStop, ITextParagraphFormat's tabs, SPF_SETDEFAULT; right, decimal and
# centred stops placing the text after them; leaders and bar stops drawn);
# bulleted and numbered lists (EM_SETPARAFORMAT PFM_NUMBERING and PARAFORMAT2's start, style and tab, numbers
# drawn in turn, TOM ITextPara Set/GetListType, ListStart and ListTab, ITextParagraphFormat's ListType,
# ListStyle, ListStart and ListTab, SPF_SETDEFAULT);
# superscript and subscript (EM_SETCHARFORMAT CFM_SUPERSCRIPT/CFM_SUBSCRIPT, two thirds the size, drawn above
# and below the baseline, TOM ITextFont Get/SetSuperscript and Get/SetSubscript, ITextCharacterFormat's);
# all caps and small caps (EM_SETCHARFORMAT CFM_ALLCAPS/CFM_SMALLCAPS, lowercase shown as capitals, small
# capitals four fifths the size, the text keeping its case, Ctrl+Shift+A, TOM ITextFont Get/SetAllCaps and
# Get/SetSmallCaps, ITextCharacterFormat's AllCaps and SmallCaps);
# raised or lowered text and character spacing (EM_SETCHARFORMAT CFM_OFFSET/CFM_SPACING, drawn above and below
# the baseline, room after a character, TOM ITextFont Get/SetPosition and Get/SetSpacing, ITextCharacterFormat's
# Position and Spacing);
# hidden text (EM_SETCHARFORMAT CFM_HIDDEN, no width and not drawn, the arrows stepping over it, Delete beside it,
# EM_GETTEXTEX GT_NOHIDDENTEXT, TOM ITextFont Get/SetHidden, ITextCharacterFormat's Hidden);
# RTF read in (EM_STREAMIN SF_RTF/SF_TEXT/SF_UNICODE/SFF_SELECTION, WM_SETTEXT, EM_SETTEXTEX, WinRT SetText's
# FormatRtf; fonts, code pages, colours, character and paragraph formats, tab stops, \pn lists);
# RTF written out (EM_STREAMOUT SF_RTF/SF_TEXT/SF_UNICODE/SFF_SELECTION, WinRT GetText's FormatRtf; read back the same);
# 32-bit too, where the text services' methods are thiscall
DOC = ('`textservtest` (the windowless Rich Edit XAML\'s text boxes host: `WinUIEdit.dll`\'s '
       '`CreateTextServices` and IIDs, typing, editing keys, selection, clipboard, undo and redo, '
       'limits, read-only, lines and word wrap, the mouse, `EN_CHANGE`/`EN_SELCHANGE`/`EN_MAXTEXT`, '
       '`TxDraw` checked by pixels, a password box; the Text Object Model as XAML\'s `TextBoxBase` '
       'uses it: `ITextDocument2`, ranges that follow edits, the selection, units, points, find, '
       'clipboard, undo with `tomSuspend`; `TxDrawD2D` on a Direct2D render target, opaque and '
       'transparent; the cut, copy and paste keys and the TOM selection\'s offered to the host first '
       '(`EN_CUTREQUESTED`, `EN_COPYREQUESTED`, `EN_PASTEREQUESTED`); the Windows Runtime document a XAML '
       '`RichEditBox` hands out (`Microsoft.UI.Text`\'s `ITextDocument`: text, ranges, the selection, undo); '
       'rich text\'s character formats (bold, italic, underline, strikethrough and colour per character by '
       '`EM_SETCHARFORMAT`, read back by `EM_GETCHARFORMAT`, drawn and checked by pixels, typing taking the '
       'format before it or the caret\'s, Ctrl+B/I/U and `EM_SETFORMATACCELERATORS`, undo; the TOM range\'s live '
       '`ITextFont`, its duplicate and `SetFont`; `ITextCharacterFormat` on a Windows Runtime range); '
       'the context menu asked of the host\'s `IRichEditOleCallback` (`GetContextMenu` for the right button '
       'and the menu key, not with `RTO_DISABLECONTEXTMENU`); paragraph alignment (`EM_SETPARAFORMAT` and '
       '`EM_GETPARAFORMAT`, drawn and checked by pixels with the caret following, Enter keeping it on both '
       'sides, Ctrl+E/R/L and undo, the TOM range\'s live `ITextPara` with `GetDuplicate` and `SetPara`, '
       '`ITextParagraphFormat.Alignment`, and plain text\'s default from `SPF_SETDEFAULT` and the host\'s '
       '`TxGetParaFormat`); paragraph indents (`EM_SETPARAFORMAT`/`EM_GETPARAFORMAT` start, offset '
       'and right indents, placed and drawn by pixels, Enter keeping them, undo, hanging and right indents '
       'with word wrap, the TOM range\'s `ITextPara` indents and `ITextParagraphFormat.SetIndents`); '
       'font sizes and faces per character (`EM_SETCHARFORMAT`/`EM_GETCHARFORMAT` `CFM_SIZE` and `CFM_FACE`, '
       'a line as tall as its biggest text with the next line, the natural size, the caret and mouse hits '
       'following, typing taking the size, undo, the TOM range\'s `ITextFont` `SetSize`, `GetSize`, `SetName` '
       'and `GetName`, `ITextCharacterFormat.Size` and `Name`, plain text sized as one); '
       'paragraph spacing (`EM_SETPARAFORMAT`/`EM_GETPARAFORMAT` with a `PARAFORMAT2`\'s space before and after '
       'and line spacing, the lines placed, drawn and the natural size following, undo, the TOM range\'s `ITextPara` '
       '`SetSpaceBefore`, `SetSpaceAfter` and `SetLineSpacing`, `ITextParagraphFormat.SetLineSpacing` and '
       '`SpaceAfter`, plain text\'s from the host\'s `PARAFORMAT2`); '
       'highlighted text (`EM_SETCHARFORMAT`/`EM_GETCHARFORMAT` with a `CHARFORMAT2`\'s `CFM_BACKCOLOR`, drawn '
       'behind its text by `TxDraw` and `TxDrawD2D`, undo, the TOM range\'s `ITextFont` `SetBackColor` and '
       '`GetBackColor`, `ITextCharacterFormat.BackgroundColor`, plain text\'s from `SCF_DEFAULT`); '
       'tab stops (`EM_SETPARAFORMAT`/`EM_GETPARAFORMAT` with `PFM_TABSTOPS`, tabs placed at a paragraph\'s '
       'stops and every half inch past them, drawn there, from the left edge in an indented paragraph, '
       'right, decimal and centred stops placing the text after them, dotted and line leaders and a bar stop '
       'drawn by pixels, '
       'Enter keeping them, undo, the TOM range\'s `ITextPara` `AddTab`, `GetTab`, `DeleteTab`, '
       '`ClearAllTabs` and `GetTabCount`, `ITextDocument.SetDefaultTabStop`, `ITextParagraphFormat`\'s '
       '`AddTab`, `TabCount`, `GetTab` and `ClearAllTabs`, plain text\'s from `SPF_SETDEFAULT`); '
       'bulleted and numbered lists (`EM_SETPARAFORMAT`/`EM_GETPARAFORMAT` with `PFM_NUMBERING` and a '
       '`PARAFORMAT2`\'s start, style and tab, each paragraph\'s text after its marker\'s room, the numbers '
       'drawn in turn and checked by pixels, `PFNS_NEWNUMBER` and `PFNS_NONUMBER`, Enter keeping the list, undo, '
       'the TOM range\'s `ITextPara` `SetListType`, `GetListType`, `SetListStart` and `SetListTab`, '
       '`ITextParagraphFormat`\'s `ListType`, `ListStyle`, `ListStart` and `ListTab`, plain text\'s from '
       '`SPF_SETDEFAULT`); '
       'superscript and subscript (`EM_SETCHARFORMAT`/`EM_GETCHARFORMAT` with `CFM_SUPERSCRIPT` and '
       '`CFM_SUBSCRIPT`, one turning the other off, undefined over text that differs, narrower at two thirds '
       'the size, drawn above and below the baseline by pixels, undo, typing taking it, the TOM range\'s '
       '`ITextFont` `SetSuperscript`, `GetSuperscript`, `SetSubscript` and `GetSubscript` with `tomToggle`, '
       '`ITextCharacterFormat`\'s `Superscript` and `Subscript`); '
       'all caps and small caps (`EM_SETCHARFORMAT`/`EM_GETCHARFORMAT` with `CFM_ALLCAPS` and `CFM_SMALLCAPS`, '
       'a lowercase letter measured and drawn as its capital by pixels with the text keeping its case, small '
       'capitals four fifths the size on the baseline, all caps winning over small caps, undo, Ctrl+Shift+A, '
       'the TOM range\'s `ITextFont` `SetAllCaps`, `GetAllCaps`, `SetSmallCaps` and `GetSmallCaps`, '
       '`ITextCharacterFormat`\'s `AllCaps` and `SmallCaps`); '
       'raised or lowered text and character spacing (`EM_SETCHARFORMAT`/`EM_GETCHARFORMAT` with `CFM_OFFSET` '
       'and a `CHARFORMAT2`\'s `CFM_SPACING`, undefined over text that differs, offset text drawn 4 pixels up '
       'and down by pixels, undo, the next character placed and drawn past the room added after one, a '
       'negative spacing, a `CHARFORMAT`\'s left alone, the TOM range\'s `ITextFont` `SetPosition`, '
       '`GetPosition`, `SetSpacing` and `GetSpacing`, `ITextCharacterFormat`\'s `Position` and `Spacing`); '
       'hidden text (`EM_SETCHARFORMAT`/`EM_GETCHARFORMAT` with `CFM_HIDDEN`, undefined over text that differs, '
       'the text after it placed straight after what comes before and nothing drawn past it by pixels, '
       '`WM_GETTEXT` keeping it and `EM_GETTEXTEX` `GT_NOHIDDENTEXT` leaving it out, the arrows stepping over '
       'it, Delete and typing beside it, undo, the TOM range\'s `ITextFont` `SetHidden` and `GetHidden` with '
       '`tomToggle`, `ITextCharacterFormat`\'s `Hidden`, plain text showing it); '
       'RTF read in (`EM_STREAMIN` with `SF_RTF` in pieces: text, a code page\'s and a `\\u` character, '
       'escaped braces, a skipped picture, faces, sizes, bold, italic, underline, colours, highlight, '
       'superscript, strikethrough and hidden text, a centred and indented paragraph with its spacing, tab '
       'stops, a numbered list, the final paragraph\'s format; `SFF_SELECTION` with undo, `SF_TEXT`, '
       '`SF_UNICODE`, a callback\'s error in `dwError`; `WM_SETTEXT` and `EM_SETTEXTEX` given RTF; a Windows '
       'Runtime document\'s `SetText` with `FormatRtf`; plain text taking only the text); '
       'RTF written out (`EM_STREAMOUT` with `SF_RTF` in pieces: font and colour tables, character and paragraph '
       'formats, tab stops and a list, read back to the same text and formats and written again the same; '
       '`SFF_SELECTION`, `SF_TEXT` with CR LF, `SF_UNICODE`, a callback\'s error; a Windows Runtime document\'s '
       '`GetText` with `FormatRtf`; a plain text box\'s text); '
       '`msftedit.dll` and `riched20.dll` too)')
TESTS = [
    Test('textservtest', 'textservtest', [r'textservtest: \d+ passed, 0 failed'], timeout=120),
    Test('textservtest x86', r'C:\Programs\x86\textservtest.exe', [r'textservtest: \d+ passed, 0 failed'], timeout=120),
]
