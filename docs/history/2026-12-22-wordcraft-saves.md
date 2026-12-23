## WordCraft saves a document

WordCraft's test now saves the line it types. Ctrl+S opens Windows' own
Save dialog, which WordCraft asks for through `IFileSaveDialog`, and the
document is written as a .docx. 7-Zip reads the file back, and its text
must hold the typed line. WordCraft is Silver now.
