# Banyan: the outward interface

What Banyan promises to the rest of the system: the command, the names it takes on the session bus,
its settings and the files it reads and writes. Tests are written against this page; a change to
anything here changes this page in the same commit. Exact signatures live in the files under `data/`
(the D-Bus XML and the settings schema) as each comes with its code; this page gives their meaning and
the rules they keep.

It describes the first step, the viewer: browsing in columns, previews, rename and move to trash. Until
Banyan 1.0 any of it may change; a change that breaks a D-Bus interface of our own takes a new number
in its name instead.

**Not there yet**, and marked so below: `org.freedesktop.FileManager1`.

## Package and command

- The package is `dodo-banyan` (`Architecture: any`). It is optional: neither `Depends` nor `Recommends`
  of `dodotux` name it, and the desktop's default file manager stays as it is.
- `banyan [PATH|URI]…` opens a window on each argument; with none, on the home folder. A file given
  opens its folder with the file selected. `--version` prints `banyan <version>`, `--help` the usage.
- Exit status: `0` the request was made (a window opened, or the request handed to the running
  process); `2` a wrong call (an unknown option) or no display to open.
- One process holds every window (`GApplication`): a second `banyan` hands its request to the first
  and exits.
- **Nothing stays resident.** No autostart, no systemd unit, no `--daemon`: the process exits when its
  last window closes.
- Application ID `org.dodotux.Banyan`; desktop entry `org.dodotux.Banyan.desktop`, icon
  `org.dodotux.Banyan`. The entry names no MIME type, not even that of folders (`inode/directory`): where no
  default is set the first program that names one becomes it, and folders are to go on opening in the file manager
  the system already has.
- `org.dodotux.Preview.desktop` is for panels and docks, which find the name and the icon of the preview window by
  it; it is in no menu.

## Names on the session bus

| Name | Owner | What |
|---|---|---|
| `org.dodotux.Banyan` | `banyan` | the application's name; always exports `org.freedesktop.FileManager1` at `/org/freedesktop/FileManager1`, and is then D-Bus activated (*not there yet*) |
| `org.freedesktop.FileManager1` | `banyan` | the shared name, **only when built with `-Ddefault-file-manager=true`** (default `false`); only then is its activation file installed (*not there yet*) |
| `org.dodotux.Preview` | `/usr/libexec/banyan-preview` | the preview window opened by Space: `org.dodotux.Preview1` at `/org/dodotux/Preview`; D-Bus activated, exits about 10 s after its window closes |

### `org.freedesktop.FileManager1`

*Not there yet.*

The three methods of the freedesktop.org specification: `ShowFolders`, `ShowItems`,
`ShowItemProperties`. In the first step `ShowItemProperties` does what `ShowItems` does: there is no
properties window yet. The properties `OpenLocations` and `OpenWindowsWithLocations`, which some file
managers add for docks, are not part of it.

**Why the shared name is behind an option.** Another file manager may hold `org.freedesktop.FileManager1`
and install an activation file for it; two activation files for one name are settled by the order in
which a directory is read. A distribution where Banyan is the default file manager builds it with the
option; elsewhere "Show in folder" keeps opening the file manager the system already has.

### `org.dodotux.Preview1`

The client side follows the preview interface GNOME's file manager calls, so a caller written for one
fits the other with little change.

- `ShowFile(s uri, s window_handle, b close_if_already_visible, s activation_token)`: show the file, in the one window there
  is. `window_handle` is the caller's window, `wayland:<handle>` exported through xdg-foreign, so the
  preview opens over it; an empty string when there is none. `close_if_already_visible`: when this very file is shown, the window is
  closed instead.
- `Prepare(s uri)`: the file that is likely to be shown next, a picture; an empty string when there is none. A caller that never
  says so gets the same, a little later.
- `Close()`.
- Property `Visible` (`b`).
- Signal `SelectionEvent(u direction)`: an arrow key pressed in the preview window asks the caller to move
  its selection, up (2), down (3), left (4) or right (5); the caller answers with a new `ShowFile`.
- Signal `NavigateTo(s uri)`: the user goes into the folder that was shown; the window is closed.
- Both signals go to the caller alone that asked last, and when that leaves the bus the window is closed.

Callers: Banyan now; later the desktop and the file chooser.

### `org.dodotux.PreviewProvider1`: preview plugins

A plugin is a program without a window: it is given a file and returns its pages as pixels. The frame,
the arrows and the paging are always drawn by our own code, in one look.

- **It is declared** by a file `<datadir>/dodo/previewers/<name>.previewer`, looked up in `XDG_DATA_HOME`, then along `XDG_DATA_DIRS`, with a
  group `[Previewer Entry]`: `MimeType`, the types it takes; `Exec`, its command, with `%i` for the file; `TryExec`. Which of two is taken
  is as with thumbnailers (see "Thumbnails"). These are data, not settings.
- **The preview window starts it**, one process for each document, and it ends with that. It is no service of the session bus: what the bus
  starts would have all the rights of the user. It runs in the sandbox of the thumbnailers: no net, no bus, no file of the user but that
  one, to read, and nothing to write to but memory of its own. Without `bwrap` none is started. Where the user has a systemd, all that it takes
  together is 1 GiB and 256 threads at most: it runs in a scope of its own (`systemd-run`). Elsewhere each of its processes has the limit of a thumbnailer.
- **It is spoken to on a socket**, which it has as descriptor 3, in the words of D-Bus: it is the client of the handshake
  (`EXTERNAL`), there is no bus and there are no names, and it answers at `/org/dodotux/PreviewProvider`. When the socket is closed it is to end.
- `Open(s content_type) → (u pages, a{sv} info)`: the first question of all. `info` may hold `locked` (`b`): the document has a password, and no
  pages for us. Up to 100 000 pages.
- `Sizes(u first, u count) → a(dd)`: width and height of the pages from `first` on, counted from 0, in points, as many as are asked for or as there are.
- `Render(u page, u most_width, u most_height) → (h pixels, u width, u height, u stride)`: the page as large as it is in so many pixels,
  in a memfd sealed against writing and shrinking; four bytes a pixel, blue, green, red and alpha on a little-endian machine, the
  colours multiplied with alpha. 64 MiB at most. A row may have 64 bytes beside its pixels, the memfd 64 KiB beside the page.
- It is asked one thing after another, and answers each once: one that says anything else is stopped, as when it fails. While it draws a page that nobody waits for any more it may
  be stopped too, and is started again for the next. It may refuse any question with an error of D-Bus. The pages are pixels alone: no links, no text.
- **Nothing is taken on its word**: the caller checks the numbers, the seals and how much is there before it shows anything.
- **When it fails**: it crashes, does not answer within 10 s, answers nonsense or another number of pages than before. It is killed with all
  that it has begun. That page says that it cannot be shown, and is not asked for again; for the next one the plugin is started anew; after the third time, and when
  the document could not even be opened, there are the file's icon and properties. Each of these has a test with a plugin that misbehaves that way.
- Video, sound and text are not part of the first version of the protocol (a stream of frames and text
  selection need another form); the preview window, itself a separate process, shows them.
- Ours is `dodo-preview-pdf`, for PDF files. A package may leave it out (`-Dpdf=disabled`).

## Processes and what they read of a file

| Process | What it does with the content of files | When it crashes |
|---|---|---|
| `banyan` | **decodes nothing but thumbnails**, PNG files that are checked first (see "Thumbnails"). The preview pane shows what is ready: a thumbnail, the start of a text file, the file's properties | — |
| `banyan-thumbnailer`, or another thumbnailer (`glycin-thumbnailer`, …) | makes the thumbnail of one file, in a sandbox, and exits | that file keeps the icon of its type |
| `banyan-preview` | the frame, paging, the arrows; shows text, sound and video itself; pictures by `libglycin`, which has a program of its own read each of them, in a sandbox where `bwrap` works; documents through plugins | the preview window closes; Banyan goes on |
| a plugin (`dodo-preview-pdf`, …) | looks into one document, in the sandbox of the thumbnailers, and draws its pages into memory; no window, no GTK | that page says so, or there are the icon and the properties |

## Settings and state

Settings follow the settings contract of Dodotux (`docs/settings.md` in
[dodotux/dodotux](https://github.com/dodotux/dodotux)): GSettings only, and `gsettings` is the command
line for every key from the first day.

- Schema `org.dodotux.banyan`, path `/org/dodotux/banyan/`. Keys of the first step:

  | Key | Type | Meaning |
  |---|---|---|
  | `show-hidden` | `b`, `false` | show files whose name starts with a dot |
  | `sort-by` | enum `name`, `size`, `modified`, `type`; `name` | the order of a folder |
  | `sort-reversed` | `b`, `false` | reverse that order |
  | `folders-first` | `b`, `true` | folders before files |
  | `preview-pane` | `b`, `false` | the preview pane is shown beside the files, in windows with room for it |
  | `thumbnails` | enum `never`, `local`, `always`; `local` | which files are shown with a thumbnail: none, those on the disks of this computer, all |
  | `view` | enum `icons`, `list`, `columns`, `gallery`; `columns` | the view a new window begins with: the one chosen last in any window. Those that are open keep their own |
  | `toolbar-items` | `as`, `['back', 'forward', 'path', 'views', 'view-options']` | the toolbar's items, in order (below) |
  | `toolbar-style` | enum `icons`, `text`, `both`; `icons` | how a toolbar button is shown |
  | `sidebar` | `b`, `true` | the sidebar is shown |
  | `sidebar-sections` | `as`, `['places', 'favorites', 'devices']` | the sections of the sidebar, in order; one that is not named is not shown |
  | `sidebar-places` | `as`, `['home', 'desktop', 'documents', 'downloads', 'music', 'pictures', 'videos', 'trash']` | what stands under Places, in order: these names, `public`, `templates`, or the address of any folder (`file:///…`) |
  | `sidebar-devices` | `as`, `[]` | the order of the devices; those not named come after them, as the system has them |
  | `sidebar-folded` | `as`, `[]` | the sections of which only the heading is shown |
  | `sidebar-hidden` | `as`, `[]` | the devices and favorites that are not shown |

  Those with a default given are there now; the others come with their code.
- **How the settings call a device**: `system` is the disk the system is on; any other goes by the first of
  these it has, so that it is known again at another plug and under another name: `uuid:…`, `label:…`,
  `device:…` (`/dev/…`), `name:…`. A copy of a disk has the same number as the first one: whichever is there
  first goes by that, the other by the next of these that no disk has. A place on the net that is connected by `mount:` and its address. A favorite goes by its address.
- **The toolbar's items**: `back` and `forward`; `path`; `sidebar` and `show-hidden`, buttons that stay down while the
  sidebar or hidden files are shown; `favorite`, which does what Ctrl+D does; `rename` and `trash`, which do what F2 and Delete do; `views`, a button for each view; `view-options`; `preview`, a button that stays down while the preview pane is seen; `space` and `flexible-space`, which takes the room that is left. A name
  Banyan does not know is passed over, and so is a second one of the same item but for spaces. The buttons
  of the window are no items: they are always there. A window that is open follows both keys at once, and
  without `path` Ctrl+L still brings its text.
- **The order of a folder.** Names compare as people read them (`file2` before `file10`); sizes go from
  the smallest and times from the oldest; `type` is the MIME type the name suggests, the file is not
  opened for it. Files equal in what they are sorted by go by name, always ascending. A folder has no
  size and counts as the smallest. With `folders-first` folders stay first in a reversed order too. A
  link to a folder counts as a folder; a link whose target is missing, or has not answered yet, as a file. A
  folder waits for the answers for a moment (0.15 s) before it is shown; a link whose disk takes longer finds its
  place when the answer comes, however late, and neither what is selected nor a list that was not touched moves for
  it. A disk that does not answer holds neither the window nor the folder a link to it is in, nor any link
  that does not lead there; when it answers, or is connected anew, the links to it are followed, and whenever a disk
  comes, those that led nowhere are looked at again. However many links
  wait at one place of a disk, one thread waits for them; with 64 that wait at different places, the other links to
  the same disks are files until one of those is answered. A file that cannot be looked at (its disk went away) is
  listed all the same, with no size and no time. A link goes by the size and the time of what it leads to. When that
  is written, or something is put into a folder that is listed, nobody tells the folder they are listed in: in an order
  by size or time it looks again when the user comes back to the window, and at once for a folder that is open in the
  column after it and for a link to a file beside it.
- Each view has its own settings in a relocatable schema `org.dodotux.banyan.view` at
  `/org/dodotux/banyan/views/<view>/`, for `icons`, `list`, `columns` and `gallery`:

  | Key | Type | Meaning |
  |---|---|---|
  | `row-height` | `i`, 24–56; `24` | the height of a row in logical pixels; the icon grows with it in steps, 16, 20 from a height of 27, 24 from 31, 32 from 36, 48 from 54. The columns go no further than 32 |
  | `striped-rows` | `b`, `false` | every other row in another tone |
  | `icon-size` | `i`, 48–256; `64` | the size of an icon in logical pixels; in the strip of the gallery no more than 128 |
  | `file-names` | `b`, `true` | the files in the strip of the gallery have their names below them |
  | `grid-spacing` | `i`, 0–48; `4` | what is left between two icons, beside and below |
  | `column-headings` | `b`, `true` | a column begins with the name of its folder and the number of files listed. The list always has the names of its fields |

  The rows and what goes with them are of the columns and the list, the size and the spacing of the icons view, the size and the names of the gallery.

  From the command line: `gsettings set org.dodotux.banyan.view:/org/dodotux/banyan/views/columns/ row-height 28`.
- **State** is not settings: the size of a window, the widths of the sidebar, of the preview pane and of the fields of the
  list live in `$XDG_STATE_HOME/dodo/banyan/`, in a form promised to no one, and the widths of the columns will.
- Banyan has no configuration file of its own. Files of others it reads: the GTK bookmarks
  (`$XDG_CONFIG_HOME/gtk-3.0/bookmarks`, shared with other file managers and the file chooser; written too,
  see below), the XDG user directories, the thumbnail cache (`$XDG_CACHE_HOME/thumbnails`, written
  too, see "Thumbnails").

## The window

- **It draws its own frame**: the toolbar stands where a title bar would. Its empty parts move the window and
  a double click there maximizes it; the buttons of the window stand where the setting of GTK
  (`gtk-decoration-layout`) puts them, and between them and the toolbar's items 32 pixels are left free to take the window by. The title, which a panel or a dock shows, is the name of the open folder.
- **A window begins as large** as the one that was given a size last, whether that is open still or not, and
  maximized if that was; the first of all has 1140 by 720. Where on the screen it stands is up to the compositor.
- **A disk goes by its name** in the title, the path and the headings of the columns, as in the sidebar: the folder it
  is connected at is often called by a number. So it does while a folder of it is open and the disk is gone.
- **The sidebar** begins with the name of the whole, *My Island*, beside the sign of Banyan; below it are its parts,
  three sections. *Places* are the folders everybody has, as far as they are there, and
  any other the user puts among them; *Favorites* the GTK bookmarks, shared with other file managers and the
  file chooser; *Devices* the disks, those not connected too, and what is connected over the net. A click on a
  row goes there, and the way to it begins there; the row of the nearest place above the open folder is
  marked. A device that is not connected is dimmed: a click connects it and goes there, or the window says why not; without the
  password that is asked for, only that it was not connected.
  A click on a heading folds its section. The places have no heading but the name of the whole, which does all
  that a heading does; when they are moved below another section they have one of their own. The right button on a row, or Shift+F10, has what can be done with
  it; on a heading, what of its section is shown, with a mark at each, and beside the rows, which sections are.
  A device not seen before is shown.
- **The width of the sidebar** is 190 pixels until its edge is dragged: from 140 to 400, and further in its icons
  alone; a double click on the edge brings the 190 back. It is kept, for the windows that are open and for those to
  come. Three columns of 200 pixels go before it: in a narrow window a wide sidebar gives way down to 190, then it
  has its icons alone, and it is as wide as before once there is room.
- **What is kept in the sidebar**: a folder is added to Favorites or to Places by the right button on it, by
  dragging it there from a column, and with Ctrl+D to Favorites. One that is there already stays where it is,
  unless it is dragged elsewhere. Rows and headings are dragged to where they are to stand. To hide
  a favorite is Banyan's own affair; to remove it takes it out of the bookmarks, for every program that shows them.
  Dragging gives files to no other program.
- **A device that goes away** while a folder of it is open: its column says so, and shows the folder again when
  the device is back.
- **The path** in the toolbar begins where the columns do; a click on a folder of it goes there, and what
  does not fit is in a list behind "…". A click on its empty part, or Ctrl+L, turns it into text to copy or
  to type into: a full path, one that begins with `~`, an address (`file://…`), or a path from the open
  folder. One that is not there is refused and stays to be put right; Escape or a click beside gives it up.
- **A hidden file that is asked for**, on the command line or in the path, while hidden files are not shown:
  its folder opens, a line under the columns says that the file is hidden, and a button there shows hidden
  files, as Ctrl+H does. The file is selected then. Nothing is changed in the settings before that.
- **The view options**, a button of the toolbar: what folders are sorted by, what can be chosen of the view that is
  shown (the height of a row, stripes, headings of columns; the size and the spacing of icons; names in the strip), the sidebar, hidden files. They show and write the
  settings above and nothing else. Below them is *About Banyan*: a window with the version, the page of the project and the licence.
- **The views.** The *columns* show the way to a folder with the folder; the *list* the open folder alone, each file
  with the time of its last change, its size and what kind of file it is; the *icons* show it as a grid; the *gallery* shows
  one file large and the others in a strip below it. Another view shows the same folder, with the
  same file selected (the columns open it beside, when it is a folder): that is no step for "back". Until the user
  does something in it, any other view shows the same place too, and the one before is as it was. Each window has its own view.
- **In the list, among icons and in the gallery** a click selects, a double click goes into a folder or opens a file.
- **A click where no file is** selects nothing, in any view; with Ctrl or Shift it changes nothing. Below the files of a
  column it closes the columns after that one, a step for "back"; after the last column it closes none.
- **The icons** stand as many in a row as there is room for, each with up to two lines of its name; a longer one is
  cut in the middle. A row is as high as its names need. A file that has a thumbnail is shown with it, as high as an icon and up to 28 pixels wider; any
  other with the icon of its type.
- **The list** has thumbnails in rows of 36 pixels and more, where one can tell what is on them. A click on the name of a field
  sorts by it, another one turns the order round. The edge before a field is dragged to make it wider or narrower,
  from 56 to 400 pixels, at the cost of the name; a double click there undoes that. The widths are the same in all
  windows and are kept. A name gets 160 pixels before the other fields get any: in a
  narrow window the type goes first, then the time. A time of today or yesterday is given as such, one of this year
  with the hour, any other with the year; a link shows what it leads to; a folder has no size. The type is what the
  file turns out to be, the order goes by what its name suggests.
- **The gallery** shows what is selected as large as there is room for: of a file its picture, or the first lines of a text, or
  else the icon of its type; of a folder the first four pictures in it; of several files three of their pictures. When a folder is opened
  its first file is selected. The picture that is in memory is there at once, unless the file has less than 512 KiB and the user stays at it, and another one, made for just this place
  (see "Thumbnails"), after it: at once for a JPEG file; of another kind, in a place of more than 1024 pixels, first one of so many. An
  arrow that is held down asks only about the file it stops at. Once a picture is there that of the next file is made, on the way the user
  went last, and is there at once when the user goes on. A picture that is smaller than its place is shown as large as it is. A
  double click on it is one on the file, and the wheel over it leads to the next file or the one before.
- **The strip** has all files of the folder in one row, each with its thumbnail or icon and up to two lines of its name, unless
  the settings want none. The file that is selected with a key comes to its middle in 200 ms, or at once with GTK's animations off; after a
  click the strip stays where it is. The wheel moves it. A folder that has nothing to show says so in the place of both.
- **The preview pane** tells of what is selected in the active column, in the list or among the icons: of a file its
  picture, or the first lines when it is a text in UTF-8 (4 KiB of it are read), its name, type, size and the time of its last change; of a link what it leads to, and where; of a folder how
  many files are in it, those that are listed, up to 10 000, with the first four pictures of them, and never how large
  it is; of several files how many they are and their size together, with three of their pictures. With nothing selected
  it tells of the open folder. An arrow that is held down asks only about the file it stops at. What was shown
  before goes as the next thing comes, in 150 ms, or at once with GTK's animations off; a thumbnail that is in sight beside
  the pane is there at once. Beside the gallery it has no picture: that is there already.
  Below the words are two buttons, to rename what is selected and to move it to the trash.
- **Where it stands**: right of the files, 260 pixels wide until its edge is dragged: from 200 to 600; a double click on
  the edge brings the 260 back. The width is kept as that of the sidebar is, and the picture grows with it. While the edge of a
  panel is dragged the files stand still, and are laid out when it is let go. Made wider
  than 260 it leaves the files 400 pixels at least, and otherwise three columns of 200: in a narrow window a wide sidebar gives
  way down to 190, then it has its icons alone, under 1050 with the usual widths, and then the pane is 230 at least.
  A window under 874 has no room for it: there it lies over the files when it is asked for, in that window
  alone, while they can be used on. While it is not seen it asks and keeps nothing.
- **The menu of a file**, by the right button on it, or by Shift+F10 or Menu on the one with the focus: to open it, to show it in the
  preview window, to rename it, to move it to the trash; of a folder, to add it to Favorites or Places too. The right button selects
  nothing: a file that is not selected is framed as long as its menu is open, and the menu is about that one; on a file that is selected
  it is about all that are. In the trash there is only what changes nothing.
- **The status line** has all the width of the window, below the panels too. At its left end is the button of the sidebar, at its
  right end that of the preview pane: each stays down while its panel is seen, and stands still when that comes or goes. It
  tells of the active column how many files it shows and how many are selected, and the
  free space of the disk the open folder is on, asked for when another folder is opened and when the user
  comes back to the window.
- Any theme will do. The colours a theme does not name are made from those every GTK theme has.

## What is done to files

Two things: a file gets another name, and files go to the trash. One is done after the other, and never while the last has not been
answered by the disk; the window goes on meanwhile.

- **Another name** is typed in the place of the old one, in every view; what comes before the ending is selected at first. Enter
  gives the name to the file, and so does a click elsewhere or whatever else takes the keys away from the field; Escape leaves the old one.
  A name that cannot be one (an empty one, `.`, `..`, one with a `/` or longer than 255 bytes), or that another file of the folder has,
  is refused as it is typed, and the field stays, with the reason; a click elsewhere gives it up then. When the file is gone, or
  another program renames it, there is nothing left to type. A file with its new name is selected and in sight; one whose name begins
  with a dot is hidden, and the window says so, with a button to show such files.
- **No file ever takes the place of another one**, nor does one that was made in the last moment: the kernel sees to that in the same step
  (`RENAME_NOREPLACE`). Where a file system cannot, it is looked for first. On a disk that takes `a` and `A` for the same a file can
  have its name in other letters.
- **To the trash** go all files that are selected, without a question: a link and not what it leads to, a folder with all that is in it. The
  file after them is selected then, or else the one before. A key that is held down takes no second one. What the trash does not take
  (its disk has none, or the folder is closed to the user) is not deleted: it stays, and the window says why. The home folder does
  not go, nor one that the home folder or that of the trash is in. In the trash files have neither another name nor a way there.
- **Undo**: the window says what was done, with a button that undoes it, until the user goes on; Ctrl+Z does so after that too. Each window
  undoes what was done last in it, a name or a move to the trash, once. A file comes back from the trash by what its disk knows it by, and
  only to where it was: where another file is there by now, or its folder is gone, it stays in the trash and the window says so. What
  was done on the disks of other computers cannot be undone.

## The preview window

- **One file, over the window that asked**: a picture, a text, a film, a document, or else its icon with its name, type, size and the time of its last change; of a folder how
  many files are in it. The settings for thumbnails do not matter here: who opens this window wants to see the file.
- **It is as large as what it shows**, 85 % of the screen at most, and has another size with another file, its middle always at the same
  place, until the user gives it one by an edge: then it keeps that until it is closed. For the compositor the window has the largest size all the time; what is not
  seen of it lets clicks through. A picture has a point of the desktop for each of its own at most. In a narrow window the name has the room, and the button beside it says no more than *Open*.
- **A place the compositor gives it**, a half or a quarter of the screen or all of it, it fills with what is seen, and has its own size again after that. The bar moves
  the window; taken to a screen of another size it is as large as it can be there. A compositor that does not tell of the new screen
  leaves it no more room than the first one had.
- **Another file takes the place of the one before at once**, without a transition, when it is ready; when that takes longer than 0.3 s its icon is
  there first. Of files that pass by while an arrow is held down as many are shown as can be read, and always the last one. The picture that
  `Prepare` names is read ahead.
- **It stands over the window that asked**, and no nearer to the edges of the screen than 32 pixels, unless it is taken there. When another window
  asks, for the same file or another one, it is closed, and opened anew over that one, on its screen.
- **Pictures** are what `libglycin` can read; of a moving one the first is shown. In memory they are as large as their place on the screen.
  The one shown last is kept while the process stays, ten seconds after the window is closed: opened again, it is there at once, unless the file
  has changed. One of more than 200 million pixels, which would take 800 MB or more to read, has its icon; a drawing has none of its own.
- **A text** in UTF-8 is there to be read and copied, lines that are too long go on below; of one larger than 1 MiB that much, and of each line
  the first 16 KiB: the window says so. A file with the name of a sound or a film that is a text (`go.mod`, a list of songs) is shown as one.
- **Documents** are what a preview plugin takes (see there), PDF files first. The pages stand one below the other, as wide as a text, those that are wider
  than high up to 1280 pixels, and are scrolled; on the whole screen each is as large as it can be seen at once. One more than 2.5 times as high as wide is a roll: it is as wide as
  there is room for up to 1280 pixels there too, and Page Down goes on in it by a screen. The window comes with the first page. Which page it is
  stands below for a moment when they are scrolled. One that is not drawn yet is a white sheet. Those in sight are in memory, and one before and after them, 72 MiB
  at most. A document with a password has its icon, and says so.
- **Sound and films** begin at once, with sound, and end when another file is asked for or the window is closed; a sound is shown with its icon. They do not wait
  for who takes the sound: when the output takes none for two seconds, as headphones that do not answer, or there is no sound server, a film goes on without it and the bar says *No sound*; once
  it is taken again it is heard from where the film is. What
  can be played is what the GStreamer of the system can, from the file itself: a film that is somewhere else, or a list of addresses, is not played,
  and nothing is asked of the network. They are played in the process of the window itself, which no sandbox holds.
- **Keys**: Space and Escape close it, Escape goes back from the whole screen first; the arrows lead to other files. In a text those up and down scroll it, as Page Up, Page Down, Home, End and the wheel do, and only those to the side lead
  on. In a document it is the same, but that Page Up and Page Down go from page to page, and on the last one down to its end. Enter opens the file with the default application, and a folder in the window that asked, and closes the preview, as soon as the disk has told which of them it is; P stops a film or a sound and lets it go on; F and F11 give it the whole screen, as a double click on a
  picture does. There the bar is seen while the pointer moves.
- **It follows the window that asked**: another file selected there is shown here. In the columns and the list the arrows lead to the file before and the next
  one; among icons those that point up and down to the row above and below. It is closed with that window.
- A package may leave it out (`-Dpreview=disabled`): then Space does nothing.

## Thumbnails

They are those all programs of the user share, the thumbnail specification of freedesktop.org: PNG files under
`$XDG_CACHE_HOME/thumbnails`, in the sizes 128, 256, 512 and 1024.

- **One is shown when it is of the file as it is now**: the address in it is that of the file, and the time in it
  the one the file was changed at, in whole seconds or with a fraction, as tumbler writes it; and where it says how large the file was, that is how large it is. One of a larger size
  does for a smaller one.
- **How many are kept**: those in sight, and 8 MiB of those that were, for the way back, until the folder is left; no
  more than 32 MiB in all, beyond which files have the picture they had in another size, or the icon of their type, until there is room again. One that is larger than its place on the screen
  is kept as large as that, in steps of 64 pixels from 256 on. When icons change their size, the window comes to a screen of another scale, or the file gets another name, it has the thumbnail it had
  until the new one is there. A picture is drawn as large as its place, and one that is smaller itself as it is.
- **What is refused before it is decoded**: anything but a whole PNG with sides of 1024 pixels at most. The picture
  alone is given on, without colour profiles and texts.
- **A picture for one place on the screen** can be made as well, for a place larger than any thumbnail: by the same programs
  in the same sandbox, in just the size of that place, up to 2560 pixels, and refused beyond that. The gallery shows them. They are not kept, neither
  in the cache nor in memory once they are out of sight; when nobody waits for one any more its program is stopped. They count beside the 32 MiB of the thumbnails, up to 48 MiB for all together, and one that has
  no room there is made with 1024 pixels at most.
- **They are made by the programs the system has for that**, named by `<datadir>/thumbnailers/*.thumbnailer` (`Exec`,
  `TryExec`, `MimeType`; looked up in `XDG_DATA_HOME`, then along `XDG_DATA_DIRS`, where a file hides those of the same
  name after it; of two that take a type the one whose name comes first). A type nobody takes has the
  thumbnail another program has left, of any size, or else its icon. A file whose thumbnailer
  crashes, takes longer than 20 s or writes no thumbnail has the icon too; it is not tried
  again for ten minutes, unless it is changed. They are read once, when the first thumbnail is to be made.
- **JPEG files have one of ours**, `<libexecdir>/banyan-thumbnailer INPUT OUTPUT SIZE`, with its
  `<datadir>/thumbnailers/banyan.thumbnailer`: any program that goes by such files may use it. It takes a few MiB for a
  photo, and turns it as the camera was held; SIZE is 2560 at most, and a picture larger than 1024 pixels, which takes up to 40 MiB,
  is written without compression, for somebody waits for it. A package may leave it out (`-Djpeg-thumbnailer=disabled`): then another
  one takes these files.
- **PDF files have one of ours too**, `<libexecdir>/dodo-preview-pdf --thumbnail INPUT OUTPUT SIZE`, with its
  `<datadir>/thumbnailers/dodo-preview-pdf.thumbnailer`: the first page, on white, its longer side of SIZE pixels, 2560 at most. One with a password
  has the icon of its type.
- **In a sandbox** (`bwrap`): no net, no file of the user but that one, to read, and nothing to write
  to but memory of its own, which goes with it: what it has made is handed to Banyan, 8 MiB at most, or 25 of a picture for one place, and nothing is left in the
  folder for temporary files. The program is told no name but `file` and the ending; where the file is it
  could find out, and tell nobody. Each of its processes may take 1.25 GiB of memory, and write no file larger than 640 MiB, in memory or
  not: enough for a picture of a hundred million pixels, or a film of 4K. Without `bwrap` none are made, and those that are there are shown.
- **Only for what is in sight**, once nothing new has come there for a tenth of a second, up to 4 at a time and never more than half the processors. A file changed less
  than 2 s ago waits until it has rested. Files on the disks of other computers are left out unless the settings say
  `always`. Nothing of it stays resident, and nothing runs on when Banyan exits.
- **What Banyan writes there** is a thumbnail made for it, as a whole or not at all, for the user alone (`0600`),
  with the address, the time in whole seconds, which every program takes, and the size of the file. Nothing there is deleted.

## Keys

Only this table is promised in the first step.

| Key | Action |
|---|---|
| Space | show the selected file in the preview window, or close that when it shows it already; of several files the first |
| Up, Down | the file before, the next one; among icons the arrows lead to the one there; in the gallery Left and Right do the same |
| Right | columns and list: into the selected folder |
| Left, Backspace | columns: to the column before; from the first column, to the folder it is in. List: to the folder above, where the one left is selected; among icons and in the gallery only Backspace |
| Ctrl+1, Ctrl+2, Ctrl+3, Ctrl+4 | the icons, the list, the columns, the gallery |
| Ctrl with +, = or - | the icons or the rows of the view that is shown larger or smaller, by a step: icons of 48, 64, 96, 128, 160, 192 and 256 pixels, in the gallery up to 128, rows of 24, 28 and 32, in the list 40 and 56 too. The wheel with Ctrl does the same. It writes the settings of that view |
| Ctrl+0 | the size of them as at first |
| Alt+Left, Alt+Right | back to the folder before, forward to the next; the side buttons of a mouse do the same |
| Enter | a folder: into it; a file: open with the default application, without asking; the desktop portal asks for one when there is none |
| F2 | rename the selected file; with several nothing |
| Delete | move what is selected to the trash |
| Ctrl+Z | undo the last of these two |
| letters | the first ones of a name select it |
| Ctrl+H | show or hide hidden files |
| F9 | show or hide the sidebar |
| F7, Ctrl+Shift+P | show or hide the preview pane; Escape hides one that lies over the files |
| Ctrl+D | the selected folder, or the open one, becomes a favorite |
| Shift+F10, Menu | what can be done with the row that has the focus: the menu of a file, or of a row of the sidebar |
| Ctrl+L | the path as text: to copy, or to type another |

- **While a text is typed**, a path or the name of a file, F2, Delete, Ctrl+Z and the letters belong to that.
- **Enter never runs a file**, whatever its permissions: it is opened with
  the default application for its type. When there is none the desktop portal asks for one, and when that
  comes to nothing Banyan says so.
- **The columns.** A folder that is selected opens in the column after its own, without a key or a second
  click; with a file or several files selected the columns end there. Going into a folder selects its first
  file, going back closes nothing. A folder is opened with the way to it from the home folder on, or from
  the top of its disk for one that is not in it; a place of the sidebar, from there. An arrow held down opens only the folder it stops at.
  There are 16 columns at most, then the first one goes.
- **The letters of a name**, typed with less than a second between them, select in the active column the first
  file that begins with them, in any case; one letter again and again goes from one such file to the next. A
  space belongs to the name when there is a file whose name goes on with it, and otherwise is the key it is.
- **Back and forward** go from folder to folder; files are no steps. A folder is found again as it was left: the
  same file selected, the lists scrolled as far. Folders passed with the arrows in one column are one step, the
  last of them. A folder that got another name while it was in sight is found under it; one that is deleted
  while it is open is no step any more. The last 100 are kept, until the window is closed.
- **Their width** follows the window, not the depth: as many as 260 pixels fit, at least three while each
  has 200. An edge can be dragged, from 200 to 800 pixels: the columns left of it stay as they are, those
  right of it share what is left; a double click on the edge undoes that. Such widths last until the
  window is closed.
- **A folder that cannot be shown** says why in its place, and "Try Again" looks once more. One that gets
  another name while it is open stays open under the new one. One that is deleted closes in the columns; the other
  views say that it is no longer there.

## What it writes

Of the files it shows, Banyan changes only two things, both on the user's request: **move to the
trash** and **rename**, and it undoes the last of them (see "What is done to files"). A file the trash cannot take is not deleted: the
move is refused with a message. The trash is that of freedesktop.org, which all programs of the user share.

In the thumbnail cache it writes thumbnails (see "Thumbnails").

Of the user's settings outside its own it writes one file, the GTK bookmarks, when a favorite is added, moved or
removed, and never by itself. Only the line of that folder changes, in the file as it is at that moment: what
another program has written meanwhile stays, and so do lines Banyan does not understand. The file is replaced as a
whole or not at all, with the same owner and permissions, and a link to it stays a link. When it cannot be replaced
(its folder or the file itself is closed to the user, the disk is full, or the file has a second name, a hard
link, which would go on with the old list) it stays as it is and the window says why.

## What the first step does not do

Copy, move, paste, drag and drop of files; delete past the trash; empty or restore from the trash; creating
folders and files; undoing more than the last thing; search; a properties window; renaming many files at once; the window that arranges the toolbar by drag and drop and the preferences window (the toolbar
and the sidebar are built from the keys above and change through `gsettings`, the sidebar with the mouse too); tabs and two panes;
extensions; the desktop; a file chooser portal backend; unmounting and ejecting (mounting by a click works);
network places beyond what GIO gives, with no promise and no tests; other names for favorites.
