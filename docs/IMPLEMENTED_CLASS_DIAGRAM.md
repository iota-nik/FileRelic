# FileRelic implementation class diagram

[Open the diagram as PNG](IMPLEMENTED_CLASS_DIAGRAM.png) · [Print the PDF](IMPLEMENTED_CLASS_DIAGRAM.pdf) · [Edit the PlantUML source](IMPLEMENTED_CLASS_DIAGRAM.puml)

The drawing follows an image read through the core into the result displayed by the GUI. It selects the classes and fields involved in that path. Method signatures are abbreviated. Namespace functions handle CLI dispatch, partition scanning, filesystem detection, and manifest serialization outside these classes.

- **Triangle** means inheritance. `FileImageSource` implements the `ReadOnlySource` interface. `ExtVolume` can ask that interface for bytes at an offset.
- **Solid diamond** means the object owns the value at the other end. An `InspectionReport` holds zero or more `PartitionInfo` records, each with filesystem information. A directory entry connects a name and inode number to the decoded `InodeInfo`.
- **Plain arrow** shows a reference. `ScanContext` borrows the image source to read bytes and the current report to store findings. The dotted arrow shows how `ExtVolume::list` fills a caller-supplied listing.

For a walkthrough, select an ext partition and follow `PartitionInfo → FileSystemInfo → DirectoryListing → DirectoryEntryInfo`. One directory entry provides the filename. Its inode describes the file type, size when known, and block mapping.

Compare the model in [image_inspector.h](../src/image_inspector.h), source interface in [image_source.h](../src/image_source.h), parser in [ext_reader.h](../src/ext_reader.h), [scan context](../src/scan_context.h), and [GUI](../gui/main_window.h). To regenerate the exports from the repository root, run `plantuml -tpng docs/IMPLEMENTED_CLASS_DIAGRAM.puml` and `plantuml -tpdf docs/IMPLEMENTED_CLASS_DIAGRAM.puml`.
