# News

## 0.2.1 - 2026-12-31

A film plays even when your headphones do not.

- Space opens a film or a sound at once, also while the sound output does not respond, as with Bluetooth headphones that
  are connected but silent. Before, the window showed only an icon or a picture that stood still, and then hung.
- When there is nobody to take the sound for two seconds, the bar says "No sound" and the film goes on. Once the output
  is back you hear the sound again, from where the film is.

If the sound server restarts while a film is paused, films stay silent until you close the preview window for ten seconds.

## 0.2.0 - 2026-12-30

Press Space on a PDF file and read it.

- Space opens a PDF file with its pages one below the other. The wheel and the arrows scroll it, Page Up and Page Down
  go from page to page, F shows a whole page on the whole screen.
- PDF files have thumbnails: their first page, sharp in the preview pane and the gallery too.
- Pictures, thumbnails and pages are sharp on a screen with a scale of 1.5 or 2.
- Each document is read by a program of its own in a sandbox, with a limit for the memory it takes, so a broken file
  cannot harm Banyan or your files.
- Other programs can bring more kinds of documents: preview plugins (docs/interface.md).
- The toolbar stands in groups, with free space beside the window's buttons to take the window by. The buttons of the
  sidebar and the preview pane are now at the two ends of the status line. If you chose the toolbar's items yourself,
  they stay as they are.
- In a narrow preview window you can read the name of the file.
- A new icon: a lagoon with a tree of sand.

What it doesn't do yet: copy, move, rename and delete files, create folders, and search. In a document you cannot
zoom, search or select text yet, and one with a password shows only its icon.

## 0.1.0 - 2026-12-29

The first release: a file manager to look around with. It opens folders and shows what is in them, and changes
none of your files yet.

- Four views of a folder: icons, a list, columns and a gallery, with Ctrl+1 to Ctrl+4. Ctrl with the wheel, or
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
