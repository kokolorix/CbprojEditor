#pragma once

#include <windows.h>
#include <commctrl.h>

#include <initializer_list>

/// Index into the image list that CreateIcons() returns.
enum class Icon {
    Group,
    Project,
    ProjectError,
    Configurations,
    Configuration,
    Platforms,
    Platform,
    OptionSet,
    Folder,
    Unit,
    Cpp,
    Header,
    Pascal,
    Form,
    File,
    Open,
    Add,
    Save,
    Reload,
    ExpandAll,
    CollapseAll,
    Find,
    Units,
    Properties,
    CopyJson,
    Update,
    CFile,
    Frame,
    DataModule,
    Thread,
    AlignGrid,
    BringToFront,
    SendToBack,
    Align,
    Size,
    Scale,
    TabOrder,
    CreationOrder,
    Flip,
    Back,
    Forward,
    Run,
    Stop,
    Build,
    Rebuild,
    Clean,
    BuildAll, ///< This and the next two are for a group.
    RebuildAll,
    CleanAll,
    More,
    History,
    Symbols,
    SymbolClass, ///< This and the next ones are for the kinds of symbols, see symbols::IconOf().
    SymbolEnum,
    SymbolEnumerator,
    SymbolFunction,
    SymbolVariable,
    SymbolType,
    SymbolMacro,
    References,
    Reference, ///< A place that uses a symbol.
    PanelLeft, ///< This and the next two show and hide what is around the file.
    PanelBottom,
    PanelRight,
    Check, ///< For a menu, see CreateIconBitmap().
    Count
};

/// Draws all icons at the given size in pixels, so they are sharp at every DPI, and for a light or
/// a dark background.
/// The caller destroys the list. GDI+ must be running.
HIMAGELIST CreateIcons(int size, bool dark);
/// Some of them side by side for a menu, usually one; Icon::Count leaves a place empty. The caller deletes it.
HBITMAP CreateIconBitmap(HIMAGELIST icons, std::initializer_list<Icon> row);
/// Next to the text of a command. The menu does not own the bitmap.
void SetMenuPicture(HMENU menu, UINT id, HBITMAP bitmap);
