## The Windows Runtime's XML DOM

Programs that show Windows notifications can build their content as
XML with the Windows Runtime's `Windows.Data.Xml.Dom.XmlDocument`.  On
NovaOS activating it failed with "Class not registered", so such
programs could not get as far as showing one.

- **`msxml6.dll` answers it** (`DllGetActivationFactory`), registered in
  the registry's `ActivatableClassId` keys, 64- and 32-bit.  Each node
  is a small Windows Runtime object over one of the DLL's own MSXML
  nodes, so parsing, XPath and serializing are the ones MSXML programs
  already use.
- **The interfaces:** `IXmlDocument`, `IXmlDocumentIO`'s `LoadXml`,
  `IXmlElement`, `IXmlAttribute`, `IXmlText` and `IXmlCharacterData`,
  processing instructions and document types, `IXmlNodeSerializer`
  (`GetXml`, `InnerText`) and `IXmlNodeSelector` (`SelectNodes` with
  namespaces).  `XmlNodeList` and `XmlNamedNodeMap` are also
  `IVectorView<IXmlNode>` and `IIterable<IXmlNode>`, so C++/WinRT's
  range-for and C#'s `foreach` work over them.  `NodeValue` and the
  namespace properties are boxed strings, as on Windows.
- **`XmlLoadSettings`** is there and applied (white space between
  elements is kept unless it says otherwise, DTDs are refused).
  `LoadXmlFromBuffer`, `SaveToFileAsync` and the `LoadFrom...Async`
  statics are not here yet.

`wrtxmltest` (core self-tests, 64- and 32-bit) loads a toast's XML,
reads, builds and serializes it, and checks the collections, XPath, the
settings and a parse error.
