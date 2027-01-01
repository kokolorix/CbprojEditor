#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <objidl.h>
#include <ole2.h>
#include <shellapi.h>

#include <algorithm>
#include <optional>
#include <thread>

// The GDI+ headers use min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

#include "ChangesView.h"
#include "ChatView.h"
#include "CommandLine.h"
#include "DebugView.h"
#include "DocumentTabs.h"
#include "ExplorerView.h"
#include "FileView.h"
#include "FilterBar.h"
#include "FloatingPanel.h"
#include "FormDesigner.h"
#include "MainWindow.h"
#include "OutlineView.h"
#include "PanelTitle.h"
#include "Settings.h"
#include "StartedPrograms.h"
#include "TabStrip.h"
#include "Theme.h"
#include "Updater.h"
#include "WorkingFilesView.h"
#include "ZipArchive.h"
#include "resource.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' " \
                        "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

int Run(HINSTANCE hInstance, int nCmdShow)
{
    // Also from "Open with" in Explorer.
    CommandLine line;
    int argc = 0;
    if (wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        line = CommandLine::Parse({argv + std::min(argc, 1), argv + argc});
        LocalFree(argv);
    }
    if (line.help || !line.error.empty()) {
        const std::wstring text = line.error.empty() ? CommandLine::Usage() : line.error + L"\n\n" + CommandLine::Usage();
        MessageBoxW(nullptr, text.c_str(), L"CbprojEditor", MB_OK | (line.error.empty() ? MB_ICONINFORMATION : MB_ICONERROR));
        return line.error.empty() ? 0 : 1;
    }
    if (MainWindow::HandOver(line)) {
        return 0;
    }

    const Settings::View view = Settings::LoadView();
    Theme::Initialize(view.theme); // the windows and menus take their colors from it

    std::thread(Zip::RemoveTempFiles).detach();
    Updater::RemoveOldFiles();

    MainWindow window;
    if (!window.Create(hInstance, view, nCmdShow)) {
        return 1;
    }

    window.Open(line);

    HACCEL accelerators = LoadAcceleratorsW(hInstance, MAKEINTRESOURCEW(IDR_MAIN));
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        window.FollowFocus();
        if (!window.HandleSettingsKeys(msg) && !window.HandleDebugKeys(msg) &&
            !TranslateAcceleratorW(window.Handle(), accelerators, &msg) && !window.HandleDialogKeys(msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (window.RestartWanted()) {
        if (const std::wstring error = Updater::StartAgain(window.OpenFiles()); !error.empty()) {
            MessageBoxW(nullptr, (L"The new version is installed, but it cannot be started.\n\n" + error).c_str(),
                        L"CbprojEditor", MB_OK | MB_ICONERROR);
        }
    }
    return static_cast<int>(msg.wParam);
}

} // namespace

int WINAPI wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int nCmdShow)
{
    if (const std::optional<int> result = StartedPrograms::RunHelper()) {
        return *result;
    }
    // The file dialog needs an apartment-threaded COM.
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
        return 1;
    }
    // Copy and Cut in the menu of the Windows Explorer need OLE for the clipboard.
    const bool ole = SUCCEEDED(OleInitialize(nullptr));
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES | ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES |
                                            ICC_PROGRESS_CLASS | ICC_UPDOWN_CLASS};
    InitCommonControlsEx(&controls);

    ULONG_PTR gdiplus = 0;
    const Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&gdiplus, &input, nullptr);

    const bool registered = FileView::Register(hInstance) && FilterBar::Register(hInstance) &&
                            ExplorerView::Register(hInstance) && TabStrip::Register(hInstance) &&
                            DocumentTabs::Register(hInstance) && WorkingFilesView::Register(hInstance) &&
                            OutlineView::Register(hInstance) &&
                            SearchesView::Register(hInstance) && FormDesigner::Register(hInstance) &&
                            BuildMonitor::Register(hInstance) && BuildOutput::Register(hInstance) &&
                            ReferencesView::Register(hInstance) && DebugView::Register(hInstance) && ParallelStacks::Register(hInstance) &&
                            FloatingPanel::Register(hInstance) &&
                            PanelTitle::Register(hInstance) && ToolbarArea::Register(hInstance) &&
                            ChangesView::Register(hInstance) && ChatView::Register(hInstance);
    const int result = registered ? Run(hInstance, nCmdShow) : 1;
    FileView::Unregister();

    Gdiplus::GdiplusShutdown(gdiplus);
    if (ole) {
        OleFlushClipboard(); // keeps what was copied
        OleUninitialize();
    }
    CoUninitialize();
    return result;
}
