# CbprojEditor
An editor for cbproj structures, without the C++Builder's annoying quirks

## Usage
File → Open (Ctrl+O) reads a `.cbproj` or a `.groupproj`; a file name on the
command line does the same. The tree on the left shows the content the way the
Projects window of C++Builder does, with the active project, configuration and
platform in bold and the full path as a tooltip. F5 reads the file again.
See *Command line* for going to a file and a line.
File → Recent Files has the last ten of them, the latest first, and asks before
it clears the list; the arrow next to *Open* in the toolbar opens the same list.
Files are read in the background; the status bar shows the
progress of a large group, and Escape cancels it.

The projects of a group are in the order in which they are built; View → Sort Projects
shows them by name instead, which changes nothing in the file.

Project → Show in File Explorer, also in the context menu of the tree, opens the folder of the
selected file, project or group. Copy Path copies its name, its full path or the relative
one: that of a file from its project, that of a project from its group. In the *Filesystem* it is
relative to the folder shown at the top.

Each project has the nodes *Contains* and *Requires*, as C++Builder shows them
for a package. An application or a DLL requires the packages it is linked with
(`LinkPackageImports`), or without runtime packages the static libraries
(`LinkPackageStatics`, `AllPackageLibs`). If the
active configuration and platform have no such list, it is taken from another
one, and the properties name it. *Link with Runtime Packages* in the context menu of *Requires*
and in the Project menu switches between the two, for the active configuration and platform. If
these have no list for that yet, they get the packages of the other one. The properties of the node
show where the setting comes from, and all levels that have one or a list can be changed there.

*Contains* shows the virtual folders first, as they are nested in the project,
then the directories of the files that are in none of them, and at last the files
next to the project. A leading `..\..` is one node, as in C++Builder.

A required file is looked up in the library path, the output folders and the
library folder of C++Builder (BDSLIB) for the active platform and configuration,
and shown with the path found there. If it is in none of them, its properties
list the folders.

The field above the tree (Ctrl+Shift+P) filters it as the Solution Explorer of
Visual Studio does: only the projects, folders, files and option sets whose name
contains the text stay, with the nodes that lead to them, and the text is
marked. `*` and `?` are wildcards, and `;` separates several patterns. The arrow next to it has
two options: *Search within file contents* also finds files by their text and
goes to the first place in the selected one, *Search within Requires* includes
the required files. Escape clears the field, and so does the gray cross at its right end, which all
fields for a search or a filter have; the tree is then as it was before.

The tabs below switch between the projects (Ctrl+Shift+P), the *Working Files* (Ctrl+Shift+W, see *Open files*), the
*Pending Changes* (Ctrl+Shift+G, see *Subversion*), the *Filesystem* (Ctrl+Shift+E), the *Saved Searches* (Ctrl+Shift+S),
the *Properties* (F4), *Claude* (Ctrl+Shift+A, see *Chat with Claude*) and the *Outline* (Ctrl+Shift+M, see *Outline*). At first the
working files, the pending changes, the properties, Claude and the outline are on the right. Each of these pages
except the projects can be on the left or on the right: drag its tab to the other side, or choose that in the context menu
of the tab, in View → Pages on the Right or in the settings. With
the projects on one side and the filesystem on the other, the commands and the properties are for the one that had the
focus last.

Three buttons in the toolbar, also in the View menu, hide and show what is around the file: the left side (Ctrl+B), the
bottom with the output, the references, the debugger and its parallel stacks (Ctrl+J), and the right side (Ctrl+Alt+B). A side
that is hidden stays hidden when a project is opened or you go to another file; only a command for one of its pages shows it
again.

A double click on a tab of these panels maximizes the panel over everything between the toolbar and the status bar. Another
one on the title above it, or on the tab, docks it again, and so does going to a file. Ctrl and a double click on the tab put
the panel into a window of its own, which can be on another monitor. A double click on the title of this window maximizes
the window or restores its size, Ctrl and a double click dock the panel. The window keeps its place and its size: it opens there again after it was closed or docked, and after a restart. The
command of the panel, such as Ctrl+Shift+E, opens a closed one. The context menu of the tabs has all of this as well.

The tabs of the open files do the same. A double click maximizes the files, which hides all panels until another double click
on the title or on a tab. Ctrl and a double click put the file into a window of its own, a form with its designer. The
commands, the status bar and the properties are for the file that had the focus last, wherever it is. Here, too, a double
click on the title of the window maximizes it, and Ctrl and a double click dock the file. Closing the window closes the file, which gets its window at the same place again when it
is opened the next time.

The *Filesystem* is the explorer of ClipWatch. It starts with the folders of the open projects;
other folders and ZIP archives can be dropped on it or chosen in its context
menu, and are remembered. ZIP archives open like folders. The first field
filters by file name, the second one (Ctrl+Shift+F) lists the lines with a text,
in archives as well; a click on such a line goes to it. The buttons next to them
stand for match case, whole word, regular expression and a flat list without
folders. The search runs in the background: it starts again with every change of a field, and
Escape stops it and keeps what was found; another Escape clears the field. Ctrl and
Shift select several items, and Ctrl+C copies them as files.
A double click on a `.cbproj` or `.groupproj` opens it. F5 reads the folders
again while they are shown. *Explorer* in its context menu is the menu of the Windows Explorer for the
selected files and folders, with the commands of the installed programs, such as TortoiseSVN; Shift adds
the extended ones. It is not there for the content of archives.

The *Saved Searches* keep searches of the projects and of the filesystem with all
their parameters: the texts, the options and the folders chosen for the explorer, like the
sessions of Beyond Compare. *Save Current Search* there, or Edit → Save This Search,
saves the present one and lets you type its name. New folders are made in the context menu,
also within each other, and searches and folders are dragged from one to the other. A
double click or Enter shows the results in the tab the search is from; F2 renames and Del
deletes. *Auto-saved* has the last 100 searches by day. A search gets there once it has
stayed for five seconds, unless it is saved already; dragging it to a folder keeps it. A search
without chosen folders goes through those of the projects that are open then.

Several files opened at once, in the dialog or on the command line, are shown
in a temporary group, which exists in memory only. File → Add Projects
(Ctrl+Shift+O) adds more projects to it, one after the other or several at
once; a single open project becomes a temporary group by that. If a project
group is open, the projects are added to that group, see *Editing*. A project is
never in the group twice. The properties
of a group show the number of its projects and the time it took to read them.

The middle shows the file of the selected node, be it a project, a group, an
option set, a source file, a form or a header; a node without a file, such as
a configuration or a temporary group, leaves the present one there. The text can be edited, see
*Editing*; it has syntax colors, line numbers and folding. A form has a designer as well,
see *Form designer*. Ctrl+wheel, Ctrl++ and Ctrl+- zoom, and
Ctrl+0 goes back to 100 %. The status bar shows the line and the column, or what
is selected with the number of characters and lines, then the language, the
encoding and the line ends, and the zoom. A click on the zoom opens a menu, a
double click goes back to 100 %. Without a byte order mark a file
counts as UTF-8 if it is valid as such, otherwise as ANSI. Binary files are not
shown.

A click on the encoding in the status bar opens a menu with two commands, as in Visual Studio. *Reopen with Encoding* shows
the same bytes in another encoding and changes nothing in the file; CbprojEditor remembers it until it is closed, and
*Detect Automatically* forgets it. *Save with Encoding* writes the text in another encoding, with or without a byte order
mark, along with all other changed files as *Save* does. If the encoding does not have all characters of the text,
it asks first. Undo brings the old encoding back, unless the
bytes are the same in both; then there is nothing to undo, and *Detect Automatically* does it. Projects, groups and option sets can only be saved as UTF-8, and forms
as UTF-8 with a byte order mark or in the ANSI code page of Windows, as C++Builder does not read others; these files cannot be reopened with
another encoding.

Edit → Find (Ctrl+F), or the magnifier in the toolbar, opens the search bar
above the file, as in ClipWatch. All matches are marked while typing; Enter or
F3 goes to the next one, with Shift to the previous one. The options are match
case (Alt+C), whole word (Alt+W), regular expression (Alt+R) and *only the lines
with matches* (Alt+L); with the last one a double click in the text switches
between these lines and all of them. The search goes on in the next file that is
selected. Escape closes the bar.

Edit → Search for Units (Ctrl+F12), or the two pages in the toolbar, goes to a file by its name, as in
C++Builder. A part of the name is enough, `*` and `?` stand for any characters or for one, and names that begin with
the text come first. The arrow keys move through the list from the field above it, and Enter or a double click opens
the file and selects it in the project tree. A unit is listed once, with its source; its header or form appears
when only that one matches, as with `main.h` or `*.dfm`. The list has the files of the project that the toolbar shows, see
*Lists in the toolbar*, and with *All files in project group* those of all projects.

In C++ files, Ctrl+click or Alt+G goes from a name to its definition, from the definition to the declaration, and from there
back again. While Ctrl is held, the name under the mouse is underlined. This works for classes, methods, properties,
variables, types and macros, also through the ancestors of a class and with overloads, and on an `#include` it opens
the header. If it is not clear which one is meant, a menu lists them, and otherwise the status bar tells why there is
nowhere to go.

Operators work in the same way. Where `operator()` or `operator==` is declared, it leads to the definition with the same
parameters. Where one is used, it is the operator itself that leads there: the `==` in `a == b`, the bracket in `log(msg)` or
`list[i]`. The types of the operands choose among the overloads, and the menu appears only if they do not tell enough.
Under the mouse an operator is underlined only if there is a function for it. With the caret between `log` and the bracket,
Alt+G takes the name.

Dragging with Ctrl still adds a selection, and a click beside all these another caret.
Alt+O switches between header and source, also from a form to its source. F12 switches between a form and its source, as
in C++Builder; from a header it goes to the form as well. Back returns to
where you were.

A C++ file with symbols has a bar above the text, which names the function or the class at the caret. A click in it, or
Edit → Symbols of This File (Alt+M), lists all classes, functions, variables, types and macros of the file in the order of
the text, and typing filters them. A part of the name is enough, also with the class as in `TForm1.But`; `*` and `?` are
wildcards, and `;` separates several patterns. The arrow keys move through the list, Enter or a click goes to the symbol, and
Escape returns to the text. The values of enumerations are listed only if the text matches them.

Edit → Find Symbol (Shift+Alt+S), or the cube with the magnifier in the toolbar, does the same for the files of all open
projects. What is declared in one of them and defined in another one is listed once, with its definition. *Projects only*
(Alt+P) leaves out the headers from elsewhere, *Fuzzy search* (Alt+F) also finds names with other letters in between, and
*Classes and enums* (Alt+C) lists only types. A name that is selected in the text is what the dialog looks for at first.

Edit → Find References (Shift+Alt+F), also in the context menu of the text, in the toolbar and as a button of Find Symbol,
lists where the symbol at the caret is used, by project and file, below the text. It looks for the symbol and not only for its
name: other overloads, members of other classes and local variables with the same name are left out, and for a variable of a
function only that function counts. The search covers the files of all open projects with their forms, where events and
components are named, and the headers they include, but not those of C++Builder. Declarations and definitions have the icon of
the symbol. Where the type of an object is not known, the line has a question mark, which *Uncertain* hides, and
*Comments* also shows the name in comments and strings; the bar tells how many are hidden. The filter keeps the lines that
contain all its words, in their text or in the path of the file. While the files are still being read, the list is completed
as soon as that is done. Enter or a double click goes to the place, F8 and
Shift+F8 go to the next and the previous one, also from the text, and Ctrl+C copies the lines. Escape closes the list. If the
output of a build is open as well, tabs below switch between the two.

While C++ is typed, a list suggests what may follow: from the second letter of a word on the variables of the function, the
members of the class and what the headers declare, and behind `.`, `->` and `::` the members, also of smart pointers and
containers. Beside the list is the declaration of the selected name with the comment for it. The beginnings of the words in a
name are enough, as `BC` for `ButtonClick`, and so is a part of it. Enter, Tab or a click takes the selected name; a `.` behind a
pointer then becomes `->`. As long as nothing fits well, the name has only a frame, and Enter remains a new line. Escape
closes the list. Edit → Suggestions (Ctrl+Space) opens it anywhere, also before the first letter.

Behind the bracket of a call its parameters are shown, with the present one in bold; Up and Down choose
among overloads, and Edit → Parameters (Ctrl+Shift+Space) brings them back. A name under the mouse shows its declaration.
View → Suggestions While Typing and Quick Info under the Mouse switch both off; the keys still work then.

If no header is included for the name at the caret, its context menu begins with `Add #include <System.IniFiles.hpp>`, with
one entry for each header that declares it. That covers the units of C++Builder, the headers of the projects, those beside
their files and in their include path, and the standard library behind `std::`, but not the Windows SDK. The line goes behind
the last `#include` of its kind, and always behind `#pragma hdrstop`; the caret stays, and Ctrl+Z takes it back. What comes
in through another header counts as included.

For all that, the C++ files of all open projects and the headers they include, also those of C++Builder, are read in the
background, and again when they have changed; what is not saved yet counts as well. It is not a compiler: macros
are not expanded, and of `#if` both branches count.

The minimap on the right shows the file in tiny print, with the visible lines
shaded and the matches marked. Dragging the shaded part goes through the whole
file, as in Visual Studio Code, and a click elsewhere goes there. Dragging its
left edge changes its width, and the print grows with it. View → Minimap hides
it and brings back the scroll bar.

View → Back (Alt+Left) and Forward (Alt+Right), the arrows in the toolbar or the
buttons on the side of the mouse go through the places where you were in the open
project or group: the file with its line and column, and for a form whether the
designer or the text was shown. A place counts after a short stay, and up to ten
lines away it is still the same one; in the designer the whole form is one place.
View → History (Ctrl+Shift+H), or the clock in the toolbar, lists the places of all projects and groups, the
latest first, also after a restart. The field above the list filters it, and Enter
or a double click goes to the place; if it belongs to another project or group,
that is opened. View → History Length sets how many places are kept.

A project or a group opens at the file that was shown last in it, at the same
line and column, with all files that were open in it, see *Open files*.

## Open files
Several files can be open at once, each with a tab above the text. A file that is only selected in the tree
or in the filesystem is a preview: its tab is italic and on the right, apart from the others, and the next selected file takes
its place. The arrow on the tab, or Ctrl+Alt+Home, moves it to the files that stay open. So does dragging it there, a change of
its text, or a double click on the node or on the tab. Results of a search for units and places from messages
stay open as well. Every file keeps its caret, its scroll position and its folded parts.

Ctrl+Tab goes to the file that was used before, and further back while Ctrl is held; Ctrl+Shift+Tab goes the other way.
Ctrl+W, Ctrl+F4, the cross or the middle mouse button closes a file; the context menu also has *Close Others* and
*Close All*. The tabs can be dragged into another order, and if they do not fit, the wheel scrolls them and the button at the
end lists all. Unsaved changes are not lost with a closed tab: they are saved with everything else.

The *Working Files* list the open files by project, with a field to search them. The active one is bold, `*` marks
those with changes, and a file that has changes but no tab is gray; a click opens it. Del closes the selected one.

Each project and each group remembers its working files: they are open again the next time, in the same order and at the same
places, also in windows of their own. Files that are gone by then are left out. A temporary group has nothing to remember
them for, and files in archives are not remembered.

F6 and Shift+F6 go from one pane to the next, and from the window of a panel back to the main window.

The page *Properties*, at first on the right, has those of the selected node as the file sets them, by
platform or configuration; inherited values are not repeated. F4, or View →
Properties, shows them, and hides them again together with their side. The selected value is shown in full
below the list. Option sets (`.optset`) are nodes below the configuration that
imports them, and their values are listed there as well.

A click on a value, or F2, selects it for copying in part or as a whole. Ctrl+C
copies the value of the selected row, Ctrl+Shift+C all properties of the node
as JSON.

F1, or Help → C++Builder Help, opens the online help of C++Builder, the
[DocWiki](https://docwiki.embarcadero.com), in the browser, as the IDE does it for
what has the focus. It is also in the context menus of the text, the designer and
the properties:

- **C++ and Pascal:** the word at the caret. In `Button1->Font->Color` that is the
  property of the class that `Button1` is declared with, in the unit or in its
  header; on `Button1` itself it is this class. Casts and `this` count as well.
- **Form files:** the property or the event at the caret, otherwise the component.
- **Form designer:** the selected component, in the list its selected property or
  event, in the palette the selected class.
- **Options of a project:** the page about the compiler or the linker that the
  option is for.

For a class of its own it is the one of the VCL that it derives from. What has no
page that is known, such as a method, is looked up with the search of the DocWiki.
Without anything of these its main page opens. The pages are those for the
version of C++Builder that is installed, see *Settings*, or for the latest one. The
status bar shows the address.

## Outline
The page *Outline* (Ctrl+Shift+M) shows the structure of the C++ file, like the VA Outline of Visual Assist: namespaces, classes
with their members, functions, variables and directives in the order of the text. The methods of a class that follow each other
are below a node of their own, such as *TForm1 methods*. The item at the caret is bold. A click goes to the item, Enter or a
double click moves the focus there as well, and the field above filters the items.

Dragging a method moves it in the file; a line shows where it will go. Alt+Up and Alt+Down do the same with the keyboard, but
do not go past an #include or another directive of that kind. What belongs to it moves along: the comment directly above it,
the line of dashes above that, as C++Builder writes it, and its breakpoints. The comment is gray behind the name. The line of
dashes at the end of the file stays there, and the empty lines between the methods stay as they are. It is one step for
Ctrl+Z. Variables, types, classes and whole namespaces can be moved as well.

An item stays in its namespace or class and on its side of an `#if`, and what is in `__published` stays there, since the form
looks for it there. What shares a line with something else cannot be moved, and nothing can while the brackets of the file do not
match; the status bar tells the reason. Only the order in this file changes: a function that is used before its definition then
needs a declaration, and that in the header stays where it is.

*Show Comments* in the context menu hides the comments; they still move along.

## Subversion

If the projects are in a working copy of Subversion, a dot before each node of the tree shows its state: green for unchanged,
yellow for a change, red for a conflict or a missing file, and a ring for a file that is not versioned. A unit, a folder and
a project show whether there is a change in them. The tooltip names the state.

The page *Pending Changes* (Ctrl+Shift+G) lists by folder what is changed in the whole working copy, also files that are in no
project. A click shows the file, a double click or Enter its differences. The buttons above commit and update the working
copy, show the differences and the log of the selection, revert it, and check for modifications on the server as well.

Two more buttons there, also in the menu Subversion, show the files that are not versioned and those that are ignored; a
folder that is so as a whole is one entry. The context menu of such a file or folder adds it, ignores it by its name or its
extension, there or also in all folders below, or moves it to the recycle bin (Del), which asks before.

A folder, and the working copy itself, has more commands there, as in VisualSVN: Show Changes (Ctrl+D), the folder in the
File Explorer (Disk-Browser) and in the repository (Repo-Browser), Branch, Switch, Merge, Update To Revision and the
Subversion properties. *Revert Properties Only* takes back the properties of that folder and nothing else; it needs the
`svn.exe` that can be installed with TortoiseSVN. The *Repository Configurator* of VisualSVN Server is there if it is installed.

Lines that differ from the repository are marked to the left of the line numbers: green if they are new, yellow if they are
changed, and with a red arrow where some were removed. What is not saved yet counts as well. The strip on the right of the
minimap has these marks for the whole file; a click there goes to the place. Alt+F3 goes to the next change and Shift+Alt+F3
to the previous one.

If the topmost level of the working copy does not matter, Subversion → Working Copy Root sets the folder that does, such as
`Prod13` below that of the group. Then only the files in there have a state and are among the pending changes, and the
commands for the working copy are for this folder. That is kept for each group.

The menu Subversion has the commands for the working copy and for what is selected; the latter are also in the context menus
of the tree, of the tabs and of the page. A unit stands for all its files, a project for all of its own. They open the dialogs
of TortoiseSVN, which has to be installed for that. What an update or a revert has changed is read again when the dialog is
closed.

The state is read from the database of the working copy (`.svn\wc.db`, Subversion 1.7 and later) without asking the server
and without changing anything there: when projects are opened, after saving, when the window becomes active, and with
Subversion → Refresh the State.

## Chat with Claude

The page *Claude* (Ctrl+Shift+A) is the chat of [claude.ai](https://claude.ai) beside the file. You sign in there with your own
account, as in the browser; an API key is not needed. The page is loaded when it is shown for the first time. Links that it
opens in a new window go to your browser.

Three commands in the context menu of the text, also in Edit → Claude, put code into the input field of the chat:

- **Send Selection to Claude**
- **Send Function to Claude:** the C++ function at the caret with its body
- **Send File to Claude:** the whole text, also what is not saved yet

The name of the file, without its folder, and the lines are added. Nothing is sent by that: you can write a question below it
and send both yourself. Several pieces of code can be added one after the other. If there is no input field, such as before
you have signed in, the code is in the clipboard instead.

The page needs the WebView2 Runtime of Microsoft Edge, which is part of Windows 11 and of most installations of Windows 10.
Without it the page says so and leads to the download. Its cookies are in `%LOCALAPPDATA%\CbprojEditor\WebView2`, apart from
those of Edge; deleting this folder signs you out. `Url` in the section `[Chat]` of the INI file, see *Settings*, is another
address to begin with.

## Command line
```
CbprojEditor [group or projects] [file] [--group <file>] [--project <file>] [--file <file>] [--line <number>] [--column <number>]
```

    CbprojEditor --group All.groupproj --project Main\Main.cbproj --file Main\Unit1.cpp --line 120 --column 5

opens the group, selects the file in the project and goes to the line and the
column, which count from 1 as in the status bar. Everything is optional: without a
file the project is selected, without a project the first one with the file.
Without a group the project is opened itself. A `.groupproj`, a `.cbproj` or
another file may also stand there without its option, and `--line=120` is the same
as `--line 120`.

If the group and the projects are open in a running CbprojEditor already, that window comes
to the front and goes there, and no other one is started. A project counts as open in a
group as well, and a file without a group and a project where it belongs to an open one. While
a dialog is open or files are read, the window goes there afterwards. `--help` shows the options.

## Editing
Only the places that really change are written. The order of the elements, the
indentation, the line ends, the encoding and everything else in the file stay
exactly as they are, so that a version control system shows nothing but the
change. Without a change the file is not written at all.

- **Properties:** a click on a value, or F2, edits it in the list, the field
  below the list does the same with more room. Enter or leaving the field applies
  the value, Escape discards it, and Ctrl+Enter starts a new line in the field
  below. The value is changed on the level under whose heading it stands.
  Project → Add Property adds one on a chosen level, Remove Property removes the
  selected one, so that the inherited value applies again.
- **Project options:** Project → Options (Ctrl+Shift+F11), also in the context menu of the
  tree, changes what C++Builder has in its dialog of that name, see *Project options*.
- **Option sets:** the same goes for the options of an `.optset`, on its own node
  in the tree. A change is saved in that file and applies to all projects that
  import it. Among the properties of a configuration its options are only shown.
- **Configurations:** *New Configuration* in the context menu of *Build Configurations* adds one that derives from
  all configurations (`Base`), on a configuration one that derives from that. It has no settings of its own at first,
  but one that derives from `Base` takes the compiler for Win32 and the packages to link from the configurations next to it.
- **Applying option sets:** in the same menus *New Option Set* makes an empty `.optset` that the configuration
  imports, and *Apply Option Set* takes a file that is there already. The configuration refers to it, or gets a copy of
  its values, which replace its own ones or only complete them. What the configuration sets itself wins over an
  option set that it refers to.
- **Target platforms:** *Add Platform* in the context menu of *Target Platforms* enables one, and on request makes it
  the active one. A platform of Windows that is new to the project gets the settings that C++Builder makes for it.
  *Delete Platform* (Del) on a platform asks, then removes all that is set for it, its build events included. At least one
  platform stays. The options of single files and the deployment are not touched.
- **Context menu of the tree:** each node has only the commands for itself, such as *Activate Project*
  on a project, *Add Files* and *Add New* on *Contains* and the virtual folders, *Add Projects* on
  the group and *Add Reference* on *Requires*. The Project menu has all of them for every node.
- **References:** *Add Reference* on *Requires* adds packages, by their `.bpi` files or by the
  `.cbproj` that makes them. A package lists them as items. In an application or a DLL they are
  added to `LinkPackageImports` for all configurations and enabled platforms that use runtime packages,
  otherwise to `AllPackageLibs`. The folder of a `.bpi` file that C++Builder does not search
  by itself is added to the library path, with `$(Platform)` and `$(Config)` in place of folders
  with these names. If the project of the package is in the same group, the group gets a
  dependency and builds it first, for which it moves before the project in the build order. Remove (Del) takes a package off all lists again; the library path and the
  dependency stay. Without runtime packages the package has to make a static library, see
  `ILINK_GenerateLibFile`; a message names those that do not.
- **Files:** Project → Add Files adds files to the selected project, Remove (Del)
  removes the selected one. The file itself is never deleted from the disk. The
  main source of a project cannot be removed.
- **New files:** Project → Add New, also in the context menu of *Contains* and the virtual folders, creates
  a VCL form, a VCL frame, a data module or a unit. *Other* lists these and a C
  file, a CPP file, a header file and a thread object. The dialog asks for the
  name of the file, which may have a path relative to the project, and of the
  class. The files are written when the project is saved.
- **Virtual folders:** Project → Add New → Virtual Folder creates one in the
  selected folder or below *Contains*. New, added and cloned files go into the
  folder of the selected node. The mouse drags a unit or another file into a folder, or to
  *Contains* to take it out; Escape cancels that. Move to Folder does the same, Rename Folder (F2) changes the name. Remove (Del)
  removes the folder with the folders in it; their files stay in the project and
  move to the folder above. On the disk no file is moved or deleted by that.
- **Clone a unit:** Project → Clone Unit, also in the context menu of the tree,
  copies the selected `.cpp` with its header and form into the same folder and
  adds the copy to the project with the same settings. It asks for the name of
  the file and of the class and puts them in place of the present ones: in the
  code, the form, the includes, the include guard and the comments. Text in
  quotes stays. If the unit defines more classes, the dialog names them, as they
  keep their names.
- **Main source:** a form, frame or data module that is created, added or cloned gets
  its `USEFORM` line there.
  With the unit this line is removed again, and so is the line
  `Application->CreateForm` for it, which would not compile any more.
- **Text:** the file in the middle can be edited, one from the filesystem as well.
  What is typed into a project, a group or an option set shows in the tree and in
  the properties after a short pause. While such a text has errors, the tree stays
  as it was and the status bar names the error; saving is still possible. New
  lines get the line end of the file and the indentation of the line above. The
  encoding stays; a character that it does not have becomes a question mark at
  once. The first letter beyond ASCII in a C++, Pascal or form file without a byte
  order mark is written as ANSI, as C++Builder does it. Tab belongs to the text,
  F6 leaves it. In C++, Pascal and PowerShell the closing bracket or quote comes along with the opening one,
  except in comments and strings and right before a word. Typing it anyway goes behind it, Backspace
  right after the opening one removes both, and Enter between two braces puts the closing one on a line of
  its own. View → Close Brackets and Quotes, also in the settings, turns that off. Files in archives cannot be edited, nor can any text while
  only the lines with matches are shown.
- **Comments:** Ctrl+§, the key left of the 1, comments out the selected lines, or the line of the caret, with
  `//` or what the language has instead. If all of them are commented out already, it takes the marks
  away. Ctrl+K, C puts exactly the selection into a block comment, `/* */` in C++, and Ctrl+K, U removes the
  block comments that the selection or the caret touches; strings are left alone. As block comments do not
  nest, a selection that has the end of one in it is refused, and the status bar tells why. Edit → Comments
  has the same commands.
- **Projects:** File → Add Projects adds projects to the open group, Remove (Del)
  removes the selected one from it, with its targets.
- **New projects:** File → New Project, also in the context menu of the group, creates a VCL, console or WinAPI
  application, a package, a DLL or a static library in a folder of its own and adds it to
  the group. The files of the project are written at once, the group when it is saved. Win32 and
  Windows 64-bit (Modern) are enabled. Projects for several devices (FireMonkey) come from C++Builder.
- **Active project:** Project → Activate Project makes the project of the selected node the
  active one. As in C++Builder that is not in the group but in the `.groupproj.local` next
  to it, which is made if it is missing. If C++Builder has the group open at
  the same time, it may write its own active project there later.
- **Active configuration and platform:** Project → Active Configuration and Active Platform, or a
  double click or *Set as Active* in the context menu on one in the tree. The tools get them, the options of the project start with
  them, and *Requires* goes by them. The `.cbproj` stays as it is: the choice is in a file
  next to it, see *Files next to a project*, so C++Builder keeps its own.
  The same nodes at the top of a group stand for all of its projects: one is bold if it is active in every
  project, and a double click or *Set as Active* there makes it active in all projects that have it. The
  others stay as they are; the tooltip tells in how many it is active or missing, and the status bar how many
  were switched.
- **Build order:** Project → Build Sooner and Build Later move the selected project, Build Order
  shows all of them in a list, to be moved with buttons or the mouse. The `.groupproj` then has
  its list of projects, their targets and the calls in `Build`, `Clean` and `Make` in this order.
  Dependencies between projects stay as they are and still come first.

The target platforms cannot be edited in the list, see *Target platforms* for the commands.

Changes are kept in memory until File → Save (Ctrl+S) writes all changed files.
Until then the title and the files concerned have a `*`, and the middle shows
the file as it will be saved. Edit → Undo (Ctrl+Z) and Redo (Ctrl+Y) go back and
forth, also after saving. In the text they concern only its file, elsewhere the
last change of all. Before changes would get lost, CbprojEditor asks. It
also asks before it overwrites a file that another program has changed in the
meantime.

## Project options
Project → Options shows the build events, the icons, the version information, the manifest,
the appearance, the forms and the settings of the debugger as C++Builder does. *Configuration* and *Platform* at the top choose what is edited: one of
them, or all. The dialog starts with the level of the selected node, otherwise with the
active configuration and platform. Names in bold are set on this level, the other values
are inherited; a right click on a bold name lets the inherited value apply again, and
*Reset Page* does so for the page. The text below names configurations and
platforms that a change does not reach, as they have values of their own. OK applies
all changes as one step to undo; as always, the file is written with File → Save.

- **Build Events:** the commands before the build, before linking and after the build, one on
  each line. *Then the inherited commands* also runs those of the levels above, after the own
  ones. C++Builder keeps the commands a second time at the end of the file, for each
  configuration and platform, and MSBuild uses those. CbprojEditor changes them along, also
  when a build event is changed in the list of properties, but not after a change in the text
  or in an option set. *Edit* opens the commands in the dialog for scripts, see *Scripts*.
- **Icons:** the icon and the two logos with a preview. A file is stored relative to the project;
  *Default* is what C++Builder sets for a new project.
- **Version Info:** the numbers, the attributes, the language and the keys. A program gets
  its version from the key `FileVersion`, not from the numbers, so both are changed
  together. If the keys of another level decide, the dialog tells. A value cannot
  contain a semicolon, as C++Builder has no way to write it.
- **Manifest:** none, the one that C++Builder generates or a file, with the runtime themes, the
  DPI awareness and the execution level.
- **Appearance:** the title, the help file and the styles of the VCL. The checked styles are
  linked into the program. The dialog tells if the default style is missing for a
  configuration. There is no preview.
- **Forms:** the main form and the forms that the program creates at its start, in their
  order. A form that the main source creates under a condition or between other code is only
  shown.
- **Debugger:** the host application, the parameters, the folders and the launcher, on pages of
  their own the symbol tables and the environment variables.
- **Runtime Packages:** whether the program is linked with runtime packages (`UsePackages`), and the
  import libraries that C++Builder chooses from (`PackageImports`). *Options* on *Requires* opens this page.

The title, the help file, the default style and the forms are not in the project, but in its
main source, for all configurations and platforms. Only the lines concerned change there. A
title that is an expression instead of a plain text is only shown.

## Toolbars
There are seven toolbars: *File*, *Navigation*, *Project and Run*, *Build*, *Search*, *View* and *Tools*. Drag one by the dots at its
left end to another place. A line shows where it goes: between two others, or above, below or between the rows into a row of
its own. Escape or the right mouse button cancels that. If a row is too long for the window, the toolbars at its end
go to the next line until there is room for them again.

View → Toolbars, the context menu of the toolbars and the settings show or hide each of them. The three dots at the right
end, which are always there, open a menu with the toolbars and with all buttons and lists of those that are shown. A click
there shows or hides one of them, and the menu stays open for the next one. *Show All* brings all of them back, and *Reset
Arrangement* puts the toolbars into one row again. A hidden button is still in the menu bar, and its shortcut works.

All of this is saved at once, for the computer and the resolution of the monitor that the window is on. When the window
moves to a monitor with another resolution, or the resolution changes, the toolbars for that one appear. A new resolution
starts with the toolbars that were used last.

The lists get narrower before a toolbar goes to the next line. Only if the window is too narrow for a single toolbar, buttons
at its end are left out.

## Lists in the toolbar
Four lists next to *Run* show the project, its active configuration and platform, and the parameters it is started with. They
are for the project of the node that is selected in the project tree, wherever the focus is, also while the filter hides it.
Only if that is the group, or a configuration or platform of it, they are for the active project. *Run* starts the same one,
and *Build*, *Rebuild* and *Clean* for a single project take it as well.

- **Project** makes another project the active one, as *Activate Project* does. In a temporary group that lasts until it is
  closed.
- **Configuration** and **platform** are those of *Active Configuration* and *Active Platform* in the Project menu.
- **Parameters** has the present start parameters and those that the project had before.

### Start parameters
The debugger options of a project can refer to environment variables of C++Builder (Tools → Options → IDE → Environment
Variables), such as `$(Sample_Parameter)` as the parameters. CbprojEditor reads them from the registry,
`HKCU\Software\Embarcadero\BDS\<version>\Environment Variables`, resolves the variables in them, and writes a change back
there. So C++Builder debugs with the same values. One that is running already takes them over when its Options dialog is
opened.

An entry of the list stands for all variables that the project uses for the parameters, the host application and the working
directory. Choosing one writes them to the registry. *Edit*, also as Project → Start Parameters, changes them and removes
entries from the history. A change that C++Builder has made is taken over, also into the history, when the
window becomes active again. If several projects use a variable, the change is for all of them; the dialog names them.

Parameters without a variable are only shown, as they are in the project itself; see *Options*. The history has up to 30
entries for each project, in `CbprojEditor.starts`, see *Settings*.

## Run
Project → Run (F9), also in the toolbar and in the context menu of a project, starts the program of the project that the
toolbar shows, for its active configuration and platform. The menu names the program:

- the **host application** of the debugger options if there is one, so that a DLL or a package can be run as well,
- otherwise the `.exe` that the project builds.

It gets the parameters, the working directory and the environment variables of the debugger options, also those that
are not saved yet, and the environment variables of C++Builder, among them its `PATH`. Relative paths begin at the folder of the project; without a working directory the program starts in its own
folder. It runs without a debugger, see *Debug* for one, and nothing is built before, see *Build* for that. The command is not available for a
project without such a program or for another system than Windows.

### Ending the programs
Project → Close Started Programs (Ctrl+F2), the red square next to *Run* in the toolbar, ends all programs that were started
with *Run* and still run. The menu and the tooltip name the program or how many there are.

- **The first time** each one is asked to close, as the cross of its window does, so it can still ask about changes. A console
  program without a window of its own, as in Windows Terminal, gets Ctrl+Break.
- **The second time**, within 30 seconds, those that still run are ended by force, and changes in them are lost. After that
  time the command asks again, as the program may have been in use meanwhile.

A program that waits for a dialog, or that has no visible window, cannot be asked; only the second time ends it.

Only what this window has started counts: never another instance of the same program, nor what a program has started itself.
The programs go on when CbprojEditor is closed, and it does not know them any more after a restart. A program that runs as
administrator can only be ended if CbprojEditor does so as well.

## Debug
Debug → Run with Debugger (Alt+F9), also in the toolbar and in the context menu of a project, starts the same program as
*Run*, but under a debugger. This is for the platform **Windows 64-bit (Modern)** only, `Win64x`; for others the command is
not available. A DLL or a package is debugged in its host application.

It uses the debug engine that is part of Windows (`dbgeng.dll`), so there is nothing to install, not even C++Builder. The
engine reads the `.pdb` files that the compiler of this platform writes beside the program. They are only there if it was
built with debug information, as the configuration Debug does. If a source has changed since the build, a question offers to
build first; the program starts by itself after that.

| Key | Command |
|---|---|
| Alt+F9 | Run with debugger |
| Ctrl+F8 | Set or remove a breakpoint in the line of the caret |
| F9 | Continue |
| F8 | Step over |
| F7 | Step into |
| Shift+F8 | Step out |
| F4 | Run to the cursor |
| Ctrl+F2 | End the program |

The last six, as in C++Builder, are only for the debugger while a program is being debugged. Otherwise they keep their usual
meanings, such as F9 for *Run*. Their buttons are only in the toolbar during that time.

**Breakpoints** are set with a click on the left edge of a C++ file as well. They move along with the text and are kept
with the project, see *Files next to a project*. A file that several open projects have keeps them in each of these. Only those
of the open projects are there, so a `MainFm.cpp` of another project has its own. What is set while no project is open goes
to the project with that file as soon as it is opened.

While a program is being debugged, a hollow circle is one where the program does not stop: the DLL with it is not loaded yet,
the file does not belong to the program, or there is no code. In a line without code the program stops at the next one that
has some, and at the beginning of a function where its parameters have their values, mostly the first statement. Breakpoints
can be changed while the program runs.

When the program stops, the file opens at that line, which has a yellow arrow. The pane *Debug* below the file (View → Debug)
shows

- the **threads** of the program and, with the tab *Call Stack*, the **calls** that led there. Those without source, or with
  one of C++Builder, are gray. The button *External Code*, also Debug → Show External Code, turns them into one line for
  those that follow each other. Selecting another call shows its line, with a green arrow, and its variables.
- with the tab *Breakpoints* a list of them, also without a program. A double click goes to the source, Del removes one.
- the **variables** of the call: parameters, local ones and `this`. What has changed since the last stop is red. Strings of
  C++Builder and of the standard library are shown as text, `std::vector` and `DynamicArray` with their elements, `Set` with
  the names of what is in it, and an object of Delphi with the name of its class.
- the **watches**: expressions that stay there. Enter in the field at the top adds one, Debug → Add Watch the name at the
  caret, and Del removes one.

**Parallel Stacks** is a tab of its own beside *Debug* (View → Parallel Stacks), so it can be put into its own window to see it
together with the calls and the variables. It has the calls of **all threads** in one picture. What several threads have in
common is in one box, and above it is how each goes on. A click selects a call, also in the pane *Debug*, a double click goes
to its source, and the context menu has the threads of a box. Ctrl and the mouse wheel change the size, dragging the
background moves the picture. The tab comes with the debugger; once it is closed with Escape or in the View menu, it stays
away until that menu brings it back.

The **filter** above the variables leaves only those with the text in their name, value or type. It looks into the objects at
the top level, such as `this`, and below that into what was expanded before.

Objects of Delphi, such as those of the VCL, have a node **Properties** with the published and public properties of their real
class, also if the variable is only a `TObject*`. Many are read from a field. Others, such as `Caption`, have a function for
that, which is only called when the property is expanded. The whole program runs for that moment, for two seconds at most.
This is possible in the thread that has stopped at a breakpoint or after a step.

The value of a variable under the mouse appears in the file, also of a selected expression. An expression can have
members and properties (`.` and `->`), elements (`[2]`, `[i]`) and `*`, but no calculations and no calls.

**Visualizers** tell how the objects of a class are shown. They are `.natvis` files as for Visual Studio, in the folder of the
project or for all projects in the folder `Visualizers` beside the settings, and are read when a program is started:

```xml
<AutoVisualizer xmlns="http://schemas.microsoft.com/vstudio/debugger/natvis/2010">
  <Type Name="Invoice">
    <DisplayString Condition="paid">{number} (paid)</DisplayString>
    <DisplayString>{number}: {total}</DisplayString>
    <Expand>
      <Item Name="Customer">customer-&gt;name</Item>
      <ArrayItems><Size>count</Size><ValuePointer>items</ValuePointer></ArrayItems>
    </Expand>
  </Type>
</AutoVisualizer>
```

They can have `DisplayString`, `Item`, `ArrayItems`, `IndexListItems`, `LinkedListItems` and `ExpandedItem`. The expressions are
those of above; a `Condition` can also compare two of them and join comparisons with `&&` and `||`. A class without a
visualizer uses that of its base class. *[Raw View]* has the fields themselves. `TStringList` and `TList` have a visualizer
already.

*Step into* passes over functions without source, such as those of the VCL. A step at the end of an event handler lets the
program run on until something else stops it.

With Debug → Stop at Exceptions, the program stops where an exception of C++ or Delphi is thrown, with its class and its
message in the status bar; otherwise only at those that nothing handles. Access violations and other errors of the processor
always stop it. *Continue* passes the exception on to the program, and a step leads to the `catch` block that handles it.

The output shows what the program writes with `OutputDebugString`, and its exit code. *End Program* ends it by force, and
so does closing CbprojEditor, after a question. A program that runs as administrator needs CbprojEditor to do so as well.
Values cannot be changed, and there are no conditions for breakpoints.

## Build
Project → Build all Projects from the group (Ctrl+Shift+F9), also in the context menu of the group, and Build with the name
of the project (Ctrl+F9), also in the context menu of a project, build with Visual Studio. The second one takes the
project that the toolbar shows, see *Lists in the toolbar*.

*Rebuild* (Shift+F9 for the project) and *Clean* are next to them: the first one compiles everything again, the second one
only deletes what a build has made. They work in the same way.

All six are in the toolbar as well. The icons for the whole group have two small windows in the corner, and the tooltips
name the file, the configuration and the platform.

All changed files are saved first. Then the files for Visual Studio are generated, but only if they are out of date: a
`.vcxproj` if it is missing or older than its `.cbproj`, the `.slnx` if it is missing or older than the `.groupproj`, or
if one of its projects was generated. If nothing changes in an outdated file, it only gets the current time. Another
change, such as one in an option set or in `CbprojEditor.VisualStudio.json`, needs *Generate Visual Studio Solution* or
*Generate Visual Studio Project*, which always look at everything, see *Visual Studio*. Finally `devenv.com` builds this
file, for the active configuration and platform, which the menu names. Only what has changed since the last build is
compiled.

- A group is built for what is active in its active project, otherwise in the first one. If another project has
  something else active, the output says so. The same nodes at the top of the group switch all projects.
- Visual Studio has only Debug and Release, and as platforms those that the projects were generated for.
- The newest Visual Studio that has the toolset `CppBuilder` is used, otherwise the newest one. The Build Tools alone
  have no `devenv.com`.
- A project is built alone; those that it depends on have to be there already. The group builds all of them in the right
  order.
- `devenv.com` gets a temporary solution, such as `Main.com.slnx` for `Main.slnx`, in the folder of the group. It lacks the
  settings of the extension VisualSVN, with which `devenv.com` ends with an error. For a project it has only that one. It is
  deleted after the build.

The pane below the file shows the output. A double click or Enter on a line goes to the place that it
names. Escape in the pane or View → Output hides it. Project → Stop Build (Ctrl+Break) ends the build.

Edit → Find (Ctrl+F) opens a search bar above the output if the output has the focus or no text file is open. It has the
same keys and options as that of a file, also *only the lines with matches*; lines that come while a build runs are
searched as well. Escape in the bar clears the text, and then closes the bar.

### Build monitor
Beside the output is a chart like that of the extension Parallel Builds Monitor for Visual Studio, with a bar for each
project of the build: blue while it runs, green or red once it has succeeded or failed, gray if the build was stopped
before its end. Those that have ended come first. Below are the load of the processors and of the disks, and the last
line has the most projects that ran at the same time, their average and the time of the whole build.

A click on a project, or an arrow key, shows only its lines in the output: the first error if the project has failed,
otherwise the last line. If it fails while it is selected, the output goes to the error then. The search bar of the output
searches only these lines. A click below the projects, Escape or *Show All Projects* in the context menu of the output
shows all lines again. A double click or Enter on a project also moves the focus to the output.

The splitter changes the width; Escape without a selected project or View → Build Monitor hides the chart. It is only
there together with the output.

- `devenv.com` does not tell when a project ends. So during the build the environment variable
  `ForceImportAfterCppTargets` names `%LOCALAPPDATA%\CbprojEditor\CbprojEditor.Build.targets`, with which each project
  writes the time of its end. The output does not show that line. A file that the variable named before is imported as well.
- Visual Studio does not name projects that are up to date, except those with the toolset `CppBuilder` and makefile
  projects, so the others are missing in the chart.
- With the verbosity *Quiet* in the options of Visual Studio, the ends are only known when the whole build is done.

### Output colors
The lines of the output have colors, as with the extension VSColorOutput for Visual Studio. View → Configure Output
Colors, also on the settings page, changes them:

- **Rules:** each one has a regular expression and a kind, such as *Error* or *Custom 1*. The first rule with a match
  gives the whole line its color, so the order counts. Lines without a match are *Text*.
- **Colors:** each kind has one color for the light theme and one for the dark theme.

*OK* also colors the output that is there already. *Defaults* brings back the rules and the colors of CbprojEditor. The
regular expressions are those of ICU, which is part of Windows; patterns of VSColorOutput mostly work as they are. With a
high contrast theme of Windows only errors have a color of their own.

What differs from the defaults is in `%LOCALAPPDATA%\CbprojEditor\CbprojEditor.colors`, an XML file.

## Form designer
A form file (`.dfm`) opens in the designer. The tabs below the middle switch between
*Design* and *Text*, as does View → Form Designer (Alt+F12); the selected
component and the line of the text go along. Both work on the same text, with
the same undo and saving. While the text has an error, the designer names it
with its line, and nothing gets lost. A form in the binary format is not shown;
C++Builder saves it as text.

The middle draws the form from its file, without C++Builder: the usual controls
of the VCL with alignment, margins, fonts and colors, the content of the forms
it is derived from, and components that are not visible as an icon with their
name. A class that CbprojEditor does not know is a frame with its name. The
forms above are looked up through the headers of the project.

- **Select:** a click selects a component, the arrow keys go to its neighbours,
  Escape to its parent. A click on the tab of a page control shows the page. The
  tree on the right has all components, with the items of collections such as
  the columns of a grid.
- **Several at once:** Shift+click adds a component to the selection or takes it
  away, a frame drawn with the mouse selects what it touches, Ctrl+A everything.
  In the tree, Ctrl+click and Shift+click do so. They are moved, resized and
  deleted together, and the list shows the properties that all of them have.
- **Add:** the tab *Palette* has the components of C++Builder on the pages of its
  palette, with a search. Choose one and click on the form, or draw its
  rectangle; with Shift for several. A double click puts it into the selected
  component. *New Page* in the context menu of a page control adds a page.
- **Delete, rename, copy:** Del deletes, F2 or the property *Name* renames, and
  Ctrl+X, Ctrl+C and Ctrl+V use the text format of C++Builder. In the tree a
  component can be dragged into another parent.
- **Rename the form:** F2 or the property *Name* does so for the form itself, too. As in C++Builder, its
  class is then `T` with the new name. The header, the source, the `.cbproj` files of the open projects that have the
  form and their main sources (`USEFORM`, `CreateForm`) change along, in one step to undo. The files keep their
  names. Where other files name the form or its class, CbprojEditor lists the places before and does not change them.
- **Menus, actions and lists:** the context menu adds what C++Builder has editors
  of its own for, in the tree and on the form. *Add Item*, *Insert Item Before*, *Add
  Submenu Item* and *Add Separator* are for menus; the caption is entered next, and
  the first one also names the entry, such as `SaveAs1`. An action list or action
  manager has *Add Action*, with the category of the selected action, and *Add
  Standard Action*. *Add Item* is there for all other lists as well, such as
  the actions of a web module, columns, panels, sections and bands, also for an empty one. In the
  tree, Ins adds, Del deletes, and Ctrl+Up and Ctrl+Down move an entry; Ctrl+click
  and Shift+click select several of one list. Deleting an action
  leaves its caption, shortcut and event handler with the controls that had it, as in C++Builder.
- **Images:** a double click on a `TImageList`, or *Edit Images* in its context menu,
  opens a dialog to add, replace, delete and export images. The mouse moves them to another
  place. BMP, ICO, PNG, JPEG and GIF files can be added, several at once, and one that
  holds several images is divided on request. For added images, the transparent
  color, the fill color and *Crop*, *Stretch* or *Center* can be chosen until the dialog is
  closed; a click on the large image picks the transparent color. The form changes
  only with *OK* or *Apply*, each in one step to undo, and gets the format of C++Builder.
  Components keep their `ImageIndex`, as there.
- **Move and resize:** the mouse moves and resizes on a grid of 8 pixels, with
  Alt freely. View → Form Grid shows its dots on the form. Ctrl+arrow moves and Shift+arrow resizes by one pixel,
  Ctrl+Shift+arrow moves by eight. What the alignment of a component decides
  stays as it is.
- **Anchors and constraints:** when a form or a container gets another size, with the
  mouse, the keys or in the list, the controls in it follow their `Anchors` and
  `Align` at once, also in containers within it and on the pages behind. The smallest and largest sizes in
  `Constraints` hold for the control under the mouse as well as for those that follow. A control that has
  met its limit is back at its place when the parent is as large as before. The form gets the
  values that C++Builder writes, with `ExplicitWidth` and `DesignSize`, in one step to undo.
- **Guidelines:** as in C++Builder, lines appear while the mouse moves or resizes a
  control or draws a new one, and it snaps to them from 8 pixels on, before
  the grid: blue where edges line up with those of other controls, also in other
  containers, magenta where the texts are on one line, orange where the distance to a
  neighbour is that of the margins of both, and dark red where the distance to the
  edge of the parent is that of its padding and the margin. Of several components
  the one under the mouse lines up. View → Form Guidelines turns them off.
- **Arrange:** the commands of C++Builder are in the Edit menu and in the context
  menu of the designer. *Align to Grid* puts the selection on multiples of 8.
  *Bring to Front* and *Send to Back* change the order within the parent; what has
  no window of its own, such as a label, stays behind all that has one. *Align* and
  *Size* go by the component that was selected first and only concern those in the
  same parent. *Scale* always takes the whole form with its fonts. *Tab Order*
  lists the controls of the selected container, *Creation Order* the components
  that are not visual; the buttons or the mouse move a line. *Flip Children*
  mirrors all of the form or what is in the selection.
- **Lock Controls** keeps the mouse, the keys and these commands from moving or
  resizing anything, in all forms and also after a restart; Scale, Flip Children
  and the list of properties still work, as in C++Builder. **Hide Non-Visual
  Components** (Ctrl+H) hides timers, dialogs and the like until the program is
  closed. Neither changes the form.
- **Properties and events:** the list below the tree has all of them, also those
  that the form does not set. Bold values are in this file, colored ones come
  from a form above. A click or F2 edits a value, with a list, a check box, the
  color dialog or a dialog for several lines where that fits. Del resets a
  property to its default or to the inherited value. The field beside the tabs filters both
  lists by a part of the name; it stays for the next component, and Escape or the cross clears it.
- **Event handlers:** a double click on an event creates its method in the header
  and the source and goes there, or goes to the present one; so does a double
  click on a component, for its most usual event. A name that is typed into an empty
  event creates a method too. Over the name of a method, a new name renames it: in the
  header, in the source and for all events of the form that use it. A method
  that is there already is only assigned. For the method of a form above, CbprojEditor
  asks after a double click whether to create an own one that calls it.
- **Empty event handlers:** as in C++Builder, saving a unit removes the published event
  handlers without content from the form, the header and the source, also those that
  were empty before. Only white space is no content: a comment, a directive or a
  single `;` keeps the method. This is one step to undo, and the status bar
  names the methods. A handler that was added since the last save and is still empty
  leaves no trace: the source is the same as before, to the byte. Unlike in
  C++Builder, a method stays that is still used in the
  open projects: in the code, by a form that is derived from this one or
  contains it, or by name in a string. So does one with a comment above it or on
  its lines, and everything in a unit that is not understood for certain, that has
  a read-only file or that belongs to no open project. An empty method that takes the
  place of the one of a form above goes too, so that the one above applies
  again.

A ribbon and the toolbars and menu bars of an action manager show what the manager
stores for them in `ActionBars`: tabs, groups, large and small buttons with their
pictures, check boxes, and controls in a group, in the colors of the styles Luna,
Obsidian and Silver.

- A click on a tab shows its page, a click on the caption of a group selects the
  group. A click on a button selects its item in `ActionBars`, whose properties
  the list shows, and Escape goes on to the group. A double click opens the
  event handler of its action.
- With another `CommandStyle`, the `CommandProperties` go that the new style does
  not have, as C++Builder could not read the form otherwise.
- New pages, groups and items come from the editor of the action manager in
  C++Builder. An item is deleted there or in the text.
- What would make a form that C++Builder cannot read is refused with the reason,
  such as a second ribbon, or deleting the action manager of a ribbon.

A change replaces only the lines concerned and writes them as C++Builder does; a
value that equals the default is removed. The declaration in the header, the
`#include` of the VCL and, after renaming, the source of the form change along, in
one step to undo. Only whole identifiers are renamed, not those in strings and
comments. Other files stay as they are; CbprojEditor lists the places in them that
use a component or a method before it renames or deletes it. Event handlers stay in the
code, unless they are empty. A header that is not understood for certain is not changed, with the
reason.

Components of a form above or of a frame can only be deleted or renamed there, and
a data module takes no controls. What is within an item from a form above, such as
the buttons of a category, can only be changed there. Standard actions come without the
pictures that C++Builder has for them, and columns and rows of a grid panel can only be deleted when
they are empty. The images of other components than `TImageList`, such as
`TImageCollection`, are edited in C++Builder. A cool bar takes new controls only in C++Builder. If a component comes from
a package that the project does not require yet, such as `adortl`, it has to be
added under *Requires* for the linker.

The properties and their defaults come from `Res/VclCatalog.txt`, the palette and
the parameters of the events from `Res/VclPalette.txt`. `Tools/VclCatalog.cpp` and
`Tools/VclPalette.cpp` write them from the run-time type information, the packages
and the headers of C++Builder.
The units of the types for the online help are in `Res/VclUnits.txt`, which
`Tools/VclCatalog.cpp` writes as well.

## Tools
Tools → Configure Tools, also on the settings page, keeps a list of up to 50 programs and scripts. They are in
the Tools menu and in the context menu of the project tree, the first ten with a digit: Alt+T, 1 starts the first
one. There are three types:

- **Program:** a program or a document with its arguments.
- **PowerShell:** the path of a script, or its text, for Windows PowerShell. It starts with the execution policy
  *Bypass*.
- **Cmd:** the path of a batch file, or its text, for cmd.exe.

*For* tells whether a tool is there for all projects or only for the present one. The first are in
`%LOCALAPPDATA%\CbprojEditor\CbprojEditor.tools`, the others next to the project.

The toolbar *Tools* has a button for each tool, with the name as its tooltip and those of the project at the end. It is only
there if there are tools, and it can be moved and hidden like the others, see *Toolbars*.

*Icon* is what the menu and the toolbar show. Without one it is that of the program, of PowerShell or of cmd.exe. The button
`...` opens the dialog of Windows with the icons of a file, such as an .exe, .dll or .ico; `C:\Tools\some.dll,2` is the third one
in it. Placeholders work as well, such as `$(ProjectDir)\tool.ico` for an icon that is shared with the project. If the file is
missing, the tool has its usual icon.

For the last two types the console can stay open after the end. Unless that is turned off for a tool, all changed files
are saved before it starts. What a tool has changed in a file shows after F5.

The command, the arguments and the folder can have placeholders. The button `$` lists them with their present
values:

| Placeholder | Value |
| --- | --- |
| `$(Group)`, `$(GroupDir)`, `$(GroupName)` | the project group, its folder, its name without the extension |
| `$(Project)`, `$(ProjectDir)`, `$(ProjectName)` | likewise the project of the selected node, otherwise the active one |
| `$(Config)`, `$(Platform)`, `$(Target)` | its active configuration and platform, and the file that it builds |
| `$(File)`, `$(FileDir)`, `$(FileName)`, `$(FileExt)` | the file in the middle |
| `$(Line)`, `$(Column)`, `$(Selection)` | the caret and the selected text; in the designer the place of the component |
| `$(DebuggerArgs)`, `$(DebuggerHost)`, `$(DebuggerDir)` | parameters, host application and working directory of the debugger options |

Every property of the project works as well, such as `$(IncludePath)`, with the value for the active configuration
and platform. `$(Target)` does not know a suffix `$(Auto)` or an output folder that only the options of C++Builder
name, and its name is only right for Windows. A tool does not start if a file that it names is missing, such as `$(Group)` without a group.

A value with spaces gets quotation marks by itself, and characters such as `&` in it are no commands. Only
`$(DebuggerArgs)` stands for several arguments. In PowerShell a value works within `"..."`, but not within `'...'`.
cmd.exe cannot take a selection of several lines, and a batch file replaces percent signs in its arguments once more.
PowerShell scripts and batch files also find the values in variables such as `CBP_File`.

### Scripts
A command of one line runs as if it was typed. Several lines run as a file in the folder for temporary files, with the
arguments as `%1` or `$args`; in a batch file a loop then has `%%i` instead of `%i`. The script starts in the
folder of the tool, not in that of its file.

*Edit* opens the script in a window of any size, with these functions for a trial:

- **Resolve (F6)** shows the script with the present values in it.
- **Test Run (F5)** runs the script with the present values and arguments and shows what it writes, its exit code and
  the time. It has no input, so `pause` goes on by itself. *Stop* also ends what the script has started. The run is a real
  one: what the script deletes is gone. Changed files are not saved before.

Ctrl+Enter takes the script over, Ctrl+Tab leaves the text.

For the build events the same dialog does what MSBuild does: the macros such as `$(OUTPUTPATH)` become text, `%25`
becomes a percent sign, and the lines are joined with `&&`, so that an error ends them. A percent sign before two
hexadecimal digits has to be written as `%25`: `%DATE%` arrives broken, `%25DATE%25` does not. A remark names macros
that CbprojEditor does not know. The values are those of the chosen configuration and platform, or of the active ones if
all are chosen. The inherited commands are not part of the trial.

### Files next to a project
`Sample.cbproj.editor` next to `Sample.cbproj` has what CbprojEditor keeps for a project: the active configuration and
platform, if they are others than in the project, and the tools that are only for it. The file is there only if there
is something in it. Add it to the version control to share the tools, or ignore it like `.cbproj.local`.

`Sample.cbproj.editor.local` has the breakpoints of the project, with paths relative to its folder. It is there only if there
are some, and it is for one user, so leave it out of the version control.

| Example | Type | Command | Arguments |
| --- | --- | --- | --- |
| Visual Studio Code at the caret | Program | `code` | `-g $(File):$(Line):$(Column)` |
| Build | Cmd | `call "$(BDS)\bin\rsvars.bat"` | `&& msbuild $(Project) /p:Config=$(Config) /p:Platform=$(Platform)` |
| Run with the debugger parameters | Program | `$(Target)` | `$(DebuggerArgs)` |
| Search the selection | PowerShell | `Get-ChildItem $(ProjectDir) -Recurse -Include *.cpp, *.h` | `\| Select-String -SimpleMatch $(Selection)` |

## Refactoring and comments
In a C++ file, Edit → Refactor and Edit → Claude, both also in the context menu of the text, change the code. Each command shows
all changes before anything happens, makes them one step to undo even over several files, and leaves saving to you.

* **Rename** (Shift+Alt+R) needs no Claude. It lists all places that Find References knows, also in the forms, together with the
  same method in base and derived classes if it is virtual. What surely means the symbol is checked; the same word in comments,
  strings and behind objects of an unknown type is not. *Ask Claude about the Uncertain Ones* looks at these and checks what fits.
  What C++Builder declares cannot be renamed.
* **Change Signature** (Shift+Alt+C) takes the new declaration, or in words what is to change. Claude adapts declarations,
  definitions, overrides and calls.
* **Extract Function** (Shift+Alt+E) moves the selected code into a function or method of its own, with its declaration in the
  class. Without a name Claude chooses one.
* **Document Symbol** (Shift+Alt+D) writes a Doxygen comment for the symbol at the caret, or a new one in place of the one it has.
  **Document File** does that for all symbols of the file that have none.
* **Comment Code** writes comments into the function at the caret or into the selection.

Comments follow the style and the language of those in the file. Whatever Claude answers, these commands only add comments and
never change code. For the refactoring that is not so: look at the preview, and build afterwards.

## Claude
Some commands ask Claude, over the API of Anthropic. They need an API key of your own, whose account pays for the
questions; a subscription of claude.ai has none. Edit → Claude → API Key, also in the settings, takes it, and *Test* there
finds out whether it works, which costs nothing. Windows keeps the key encrypted in the Credential Manager, not in a file of
CbprojEditor.

Edit → Claude → Continue the Code (Ctrl+Enter) suggests the code that follows at the caret of a C++ file, in gray. Tab
takes it, Escape dismisses it, and typing the same keeps the rest of it. Claude Haiku 5.5 does that, whatever the model
below is. It gets up to 16 KB of the code around the caret and as much of the header. With *Continue While Typing*, which
is off at first, Claude is also asked whenever you pause at the end of a line.

Edit → Claude → Suggest the Next Change (Ctrl+Shift+Enter) looks at what you have changed last and suggests what has to follow:
after a copied line with `Top`, the same one with `Left`; after a new name for a variable, the next line that still has the old
one. The words to replace are marked in red. The new line is beside them in green, or below if there is no room or if it
is more than one. Tab takes the change, and Escape dismisses it for as long as the file is shown. If the place is not on the
screen, the status bar names its line, and the first Tab goes there. With *Suggest Changes While Typing*, which is off at
first, Claude is asked whenever you pause after a change, also after one that you took, so that Tab leads from one to the next.
Claude Haiku 5.5 does that too, with up to 20 KB of the file, 8 KB of the header and the lines as they were before your
changes. If *Continue While Typing* is on as well, it comes first, and a change is suggested when it has nothing to add.

Code goes to Anthropic only when such a command asks for it or while *Continue While
Typing* or *Suggest Changes While Typing* is on. Edit → Claude → Model
chooses who answers the other questions: Claude Opus 5.6 is
the default and the most capable, Claude Sonnet 5.6 costs half of it, and Claude Haiku 5.5 is the fastest and cheapest.
Anthropic keeps what is sent to Opus 5.6 for 30 days; an account without data retention cannot use that model. If a model
declines a question for safety reasons, the API may let another one of Claude answer it.

For a gateway in front of the API, `Url` in the section `[Claude]` of the settings file has its address, such as
`https://gateway.example.com`.

## Visual Studio
Project → Generate Visual Studio Solution makes a `.slnx` next to the open group or
project, and a `.vcxproj` with its `.vcxproj.filters` next to each `.cbproj`. Project →
Generate Visual Studio Project, also in the context menu of the tree, does so for the
selected project only. The `.cbproj` files stay the ones to change: after a change,
generate again. The projects are read and generated on all processors; the status bar
shows the progress, and Escape cancels it.

Only files with another content are written. All others keep their time, so that Visual
Studio does not load them again and does not build them again. A comment or the formatting
alone is no other content, nor is what Visual Studio changes when it saves a solution. A project or a solution that would change but does not come from
CbprojEditor is only replaced after a question.

If an installed Visual Studio has the platform toolset `CppBuilder`, the projects are made for it,
for Win32 and x64, and Visual Studio builds them itself. It is not a part of CbprojEditor. x64 is
`Win64x` of C++Builder. A platform that the project has not enabled and that the toolset cannot
build is left out, such as Win32 with the classic compiler. A project of a kind that the toolset cannot
build calls MSBuild of C++Builder, and a message names it.

Without the toolset all projects call MSBuild of C++Builder, for the platforms that they have
enabled. In both cases the same compiler builds them as in the IDE.

The files are in the virtual folders of the project, and IntelliSense knows the include
paths and the defines of each configuration. Debug and Release are generated. The references
between the projects come from the packages they are linked with, `#pragma comment(lib, ...)` in
their sources, and programs of the group that the build events call. The dependencies in the
group go into the solution. If projects depend on each other in a circle, one link is left out, and a
message names it.

What is special about a source tree stands in the file `CbprojEditor.VisualStudio.json`, next
to the group or in a folder above it. Its paths begin at its folder.
If the files they name are not there, they begin at the folder below it that leads to the group and has all of
them, so that one settings file can serve several source trees next to each other.
If no folder has all of them, the message names the files that are missing in the one that lacks the fewest.
`{name}` stands for the
name of the project, and each entry is optional:

| Entry | Meaning |
|---|---|
| `platforms` | A list of `Win32`, `Win64`, `Win64x` or `x64`, which is the same as `Win64x`, for all projects |
| `projectPlatforms` | The same for single projects: an object with a list of platforms for a name. The solution does not build a project on the others |
| `allProjects` | A `.groupproj` with all projects, so that references to those outside of the open group are found as well |
| `dependencies` | Further dependencies: an object with a list of names for a project |
| `solutionFolders` | An object with a list of names for a folder in the solution |
| `solutionFolderRoot` | A folder; a project below it whose first folder is one of the solution folders goes there |
| `solutionTemplate` | A `.slnx` with what each solution has besides the projects. It needs the `Configurations` as well |
| `buildFirst`, `buildLast` | A `.vcxproj` that is built before or after all others |
| `intermediateFolder` | Instead of `Vs\{name}\...` next to the project |
| `buildLog` | The log file of a project |
| `debuggerArguments` | For the program when it is started from Visual Studio |
| `properties` | Further properties for each project, an object with their values |
| `imports` | A list of files that each project imports at its end |
| `makefileTemplate`, `userTemplate` | A `.vcxproj` and a `.vcxproj.user` for the projects that call MSBuild; `{0}` stands for the name of the file, `{1}` for the GUID, `{2}` for the include path and `{3}` for the name of the project |
| `toolset` | Another platform toolset than `CppBuilder`, or `""` for none, so that all projects call MSBuild |

```json
{
  "projectPlatforms": { "Service": ["x64"] },
  "allProjects": "All.groupproj",
  "solutionFolders": { "Libraries": ["Common", "Controls"], "Tests": ["CommonTest"] },
  "dependencies": { "Main": ["Common"] }
}
```

The projects hand over the switches of the compiler and the linker to the toolset, in properties and
metadata whose names begin with `Bcb`. They are found out from the `.cbproj`, its option sets and the
files of C++Builder.

## Display

View → Theme switches between light and dark; *System Setting* follows the app
mode of Windows, also while running. It is the default.

File → Settings (Ctrl+,), or the gear in the toolbar, opens a page with all
options, as in ClipWatch. Each of them is in the View menu as well and is saved
at once: the theme, the properties, the grid and the guidelines of the form
designer, and for the file view word wrap (Alt+Z), the minimap, the tab size and
visible spaces, line ends and indent guides. Escape or the back button closes
the page.

The list on the left has the sections of the page. A click goes to one of them, and while the page is scrolled
the list marks the one that is shown. A narrow window has no list.

The field at the top (Ctrl+F, or just start to type) filters the page: only the settings that contain all the
words stay, and the words are marked. They are looked for in the name, the description, the heading and the options; a setting
where only an option matches is unfolded. Down or Enter goes from the field to the settings, and Escape
clears it before it closes the page.

## About and updates
Help → About CbprojEditor shows the version, the time of the build, the commit
it was built from and all keyboard shortcuts.

Help → Check for Updates asks GitHub for the latest release and compares its
version with the running one. CbprojEditor also does this on its own, 20 seconds
after the start and every six hours; Help → Check for Updates Automatically
turns that off. A newer version shows as the button *Update* in the toolbar and
in the Help menu. Nothing is downloaded before *Update and restart* is chosen.

This downloads the ZIP of the release for the platform of the running program.
The ZIP must match the size and the checksum that GitHub names, and the program
in it the `CbprojEditor.version.json` next to it. The files in the folder of the
program are then replaced, and CbprojEditor starts again with the files that
were open. Before that it asks about unsaved changes; after *Cancel* the new
version runs from the next start on. If something fails, the present version
stays. The folder of the program must be writable for that.

## Settings
`%LOCALAPPDATA%\CbprojEditor\CbprojEditor.ini` keeps the position of the window,
the theme, the toolbars for each computer and resolution, the sizes of the panes, whether the properties and the output are shown, the side
of each page and the active ones, the options of the filters and the folders chosen for the explorer, the zoom
and the options of the file view, the recent files, the tools and whether to look for
updates. `HistoryLength` in the section `[View]` can be any number from 10 to
10000. It is a plain INI file and can be edited
by hand while CbprojEditor is not running; without it everything has its
default. `Src/Settings.h` lists the keys. In the same folder, `CbprojEditor.colors` has
the colors of the build output, see *Output colors*, `CbprojEditor.starts` the start
parameters that each project had, `CbprojEditor.searches` the saved
searches as XML with the folders nested as in the tab, `History.txt` the visited places
and `LastPlaces.txt` the last one in each project or group, see
`Src/NavigationHistory.h`, `WorkingFiles.txt` the files that were open in each of them,
see `Src/WorkingFiles.h`, and `Debug.txt` the watches and the breakpoints that were set without a project.

**Backup:** File → Backup of the Settings, also on the settings page, copies the settings to
`P:\Sachen\Settings\CbprojEditor`, beside those of WinAlign. *Backup folder* there chooses another one, which is kept as
`Folder` in the section `[Backup]`. Each computer has a folder with its name in it, with the files as they are called here:
`CbprojEditor.ini`, `.tools`, `.colors`, `.searches` and `.starts`, and the folder `Visualizers`. The visited places, the
open files, the watches and the sign-in of the chat are not part of it, nor is the API key for Claude, which is in the Credential Manager of Windows.
*Compare with the backup* opens the folder of this computer against the present settings in Beyond Compare 5 or 4.
To restore the settings, copy the files back while CbprojEditor is not running.

The library folder is the one of the newest C++Builder in the registry, unless
the environment variable `BDSLIB` or `BDS` is set. To use another one, set it in
the INI file:

```ini
[Environment]
BDSLIB=C:\Program Files (x86)\Embarcadero\Studio\37.0\lib
```

## Third-party code
The file view is [Scintilla](https://www.scintilla.org) with the lexers of
Lexilla, built from source and linked statically as in ClipWatch; see
`ThirdParty/README.md`. The page with Claude uses the loader of
[WebView2](https://learn.microsoft.com/microsoft-edge/webview2/), which is linked statically as well.

## Build
Open `CbprojEditor.slnx` in Visual Studio 2026 and choose the configuration
(Debug or Release) and the platform (x64 or ARM64); the program is written to
`Bin/<platform>/<configuration>`. ARM64 needs the MSVC build tools for ARM64
from the Visual Studio Installer. On the command line name the platform, as
`msbuild CbprojEditor.slnx -p:Configuration=Release -p:Platform=x64`; without it
MSBuild takes ARM64.

## Version
The base version (`major.minor.patch`) is in `Version.txt`. Before each build
`Tools/GenerateVersion.ps1` writes `Version.h` and `Version.doxyfile` from it
and from git: the fourth field is the number of commits, and the file
description of `CbprojEditor.exe` names the branch, the commit and an unclean
working tree. A Release build also writes `CbprojEditor.version.json` next to
the executable.

## Documentation
The project **Docs** (`Doc/Docs.vcxproj`, in the solution's *Tools* folder) is
built on request only: right click → Build. It generates the developer
documentation into `Bin/Docs/html` from `Doc/CbprojEditor.dox`. It needs
[Doxygen](https://www.doxygen.nl) and, for the graphs,
[Graphviz](https://graphviz.org), both on the PATH.

## Release
The project **Release** (`Release/Release.vcxproj`) is built on request only
as well, and **building it publishes**: it builds CbprojEditor in Release for
x64 and ARM64, packs each into `CbprojEditor.Version.<version>.<platform>.zip`
in `Bin/Release`, creates the tag `Version<version>` on the built commit and the
GitHub release with `Release/ReleaseNotes.md` as its text.

The update check of CbprojEditor finds the new version there, by the tag and the
names of the ZIPs. It does not see drafts.

1. Write `Release/ReleaseNotes.md`, commit and push.
2. Build the project **Release**.

A dirty tree, a commit that is not on GitHub yet or an existing tag stops it.
It needs the [GitHub CLI](https://cli.github.com), signed in with
`gh auth login`. `msbuild Release\Release.vcxproj -p:Platform=x64 -p:ReleaseDraft=true`
creates a draft.
