# News

## 0.1.0 (not released)

The first release: a file manager to look around with. It opens folders and shows what is in them, and changes
none of your files yet.

- Four views of a folder: columns, a list, icons and a gallery, with Ctrl+1 to Ctrl+4. Ctrl with the wheel, or
  with + and -, makes icons and rows larger or smaller.
- Press Space to see a file without opening it: pictures, texts, sound and films. The arrows go on to the next file.
- A preview pane beside the files (F7) shows the picture and what there is to know about what you selected.
- Thumbnails, shared with other programs. Each is made in a sandbox, so a broken file cannot harm Banyan.
- A sidebar with your folders, favorites and devices. Hide what you don't need, drag rows to where you want them.
  Favorites are the bookmarks other file managers and the file chooser show too.
- The path in the toolbar takes you back to any folder on the way; Ctrl+L turns it into text to copy or type.
- Back and forward find a folder as you left it.
- The toolbar is built from the settings: choose its buttons with `gsettings` (docs/interface.md).
- A disk that doesn't answer never freezes the window.
- Nothing keeps running once you close the last window and the preview.

What it doesn't do yet: copy, move, rename and delete files, create folders, search, turn the pages of PDF files,
and take extensions or scripts of your own. Keep the file manager you have for that: Banyan doesn't make itself the
default one.
