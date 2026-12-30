#pragma once

#include <windows.h>

#include <filesystem>
#include <string>

#include "FileView.h"
#include "FloatingPanel.h"
#include "FormDesigner.h"
#include "TabStrip.h"

/// What shows one of the open files: its text or, for a form file, the designer, with tabs below to choose. One is in
/// the main window, for all files that have a tab there. Each file with a window of its own has another one.
struct Editor {
    Editor() = default;
    ~Editor()
    {
        if (window.Handle()) {
            DestroyWindow(designer.PanelHandle()); // that is with the other properties
            window.Destroy(); // before what its controls belong to
        }
    }
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    /// Whether the window is one of its own controls or in one.
    bool Contains(HWND control) const
    {
        return IsChild(file.Handle(), control) || control == designer.ViewHandle() ||
               IsChild(designer.PanelHandle(), control);
    }

    FloatingPanel window; ///< Without a handle for the one in the main window.
    FileView file;        ///< Empty while no document is open.
    TabStrip tabs;        ///< Below a form file: the designer or the text.
    FormDesigner designer; ///< In place of the text and of the properties.
    std::filesystem::path document; ///< See Documents::Find(); empty for none.
    bool editable = true;   ///< The file shown can be changed.
    bool design   = true;   ///< A form file is shown in the designer.
    std::wstring revealed;  ///< The place that the designer has selected last because of the tree.
    HFONT font = nullptr;   ///< That it has got from its own window.
};
