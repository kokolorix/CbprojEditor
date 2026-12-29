#pragma once

#include <windows.h>
#include <commctrl.h>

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
    Build,
    Rebuild,
    Clean,
    BuildAll, ///< This and the next two are for a group.
    RebuildAll,
    CleanAll,
    More,
    Count
};

/// Draws all icons at the given size in pixels, so they are sharp at every DPI, and for a light or
/// a dark background.
/// The caller destroys the list. GDI+ must be running.
HIMAGELIST CreateIcons(int size, bool dark);
/// One of them for a menu. The caller deletes it.
HBITMAP CreateIconBitmap(HIMAGELIST icons, Icon icon);
/// Next to the text of a command. The menu does not own the bitmap.
void SetMenuPicture(HMENU menu, UINT id, HBITMAP bitmap);
