// The panels around the file: hiding their sides, maximizing them, and windows of their own. Those of the files are in
// MainWindowEditors.cpp.

#include "MainWindow.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "Theme.h"
#include "resource.h"

namespace {

constexpr int kFloatWidth  = 360; // at 96 DPI, the least of a window that is new
constexpr int kFloatHeight = 320;
constexpr int kFloatShift  = 32;  // from where the panel was

} // namespace

const wchar_t* MainWindow::PanelCaption(Panel panel)
{
    constexpr const wchar_t* kNames[kPanels]{L"Projects",       L"Working Files", L"Pending Changes", L"Filesystem",
                                             L"Saved Searches", L"Properties",    L"Claude",          L"Outline",
                                             L"Output",         L"References",    L"Debug",           L"Parallel Stacks"};
    return kNames[static_cast<size_t>(panel)];
}

bool MainWindow::Floating(Panel panel) const
{
    return IsPage(panel)                ? view_.pages.Floating(static_cast<Page>(panel))
           : panel == Panel::Output     ? view_.outputFloats
           : panel == Panel::References ? view_.referencesFloat
           : panel == Panel::Debug      ? view_.debugFloats
                                        : view_.stacksFloat;
}

/// @param panel  One of those below the file.
bool& MainWindow::BottomFloats(Panel panel)
{
    return panel == Panel::Output       ? view_.outputFloats
           : panel == Panel::References ? view_.referencesFloat
           : panel == Panel::Debug      ? view_.debugFloats
                                        : view_.stacksFloat;
}

bool MainWindow::PanelVisible(Panel panel) const
{
    return IsPage(panel)                ? view_.pages.Visible(static_cast<Page>(panel))
           : panel == Panel::Output     ? OutputVisible()
           : panel == Panel::References ? ReferencesVisible()
           : panel == Panel::Debug      ? DebugVisible()
                                        : StacksVisible();
}

/// Where the panel is while it has no window of its own.
Zone MainWindow::ZoneOf(Panel panel) const
{
    return !IsPage(panel) ? Zone::Bottom : view_.pages.OnRight(static_cast<Page>(panel)) ? Zone::Right : Zone::Left;
}

bool MainWindow::ZoneVisible(Zone zone) const
{
    return zone == Zone::Files    ? DockedDocument() != Documents::kNone
           : zone == Zone::Bottom ? BottomVisible()
                                  : view_.pages.SideVisible(zone == Zone::Right);
}

/// @param zone  Not the one of the files.
Panel MainWindow::PanelOnTop(Zone zone) const
{
    if (zone != Zone::Bottom) {
        return PanelOf(view_.pages.Active(zone == Zone::Right));
    }
    const std::vector<Panel> panels = BottomPanels();
    const auto present = [&panels](Panel panel) { return std::ranges::find(panels, panel) != panels.end(); };
    if (bottomTop_ == Panel::Stacks && !present(Panel::Stacks) && present(Panel::Debug)) {
        return Panel::Debug; // that belongs to the picture, which was closed or has got a window of its own
    }
    return panels.empty() || present(bottomTop_) ? bottomTop_ : panels.front();
}

/// Those with a tab below the file.
std::vector<Panel> MainWindow::BottomPanels() const
{
    std::vector<Panel> panels;
    if (view_.output && !view_.outputFloats) {
        panels.push_back(Panel::Output);
    }
    if (references_ && !view_.referencesFloat) {
        panels.push_back(Panel::References);
    }
    if (debug_ && !view_.debugFloats) {
        panels.push_back(Panel::Debug);
    }
    if (stacks_ && !view_.stacksFloat) {
        panels.push_back(Panel::Stacks);
    }
    return panels;
}

/// All children of the main window that belong to the panel.
std::vector<HWND> MainWindow::PanelWindows(Panel panel) const
{
    switch (panel) {
    case Panel::Projects:
        return {filter_.Handle(), tree_.Handle()};
    case Panel::WorkingFiles:
        return {working_.Handle()};
    case Panel::Changes:
        return {changes_.Handle()};
    case Panel::Filesystem:
        return {explorer_.Handle()};
    case Panel::Searches:
        return {searches_.Handle()};
    case Panel::Properties: {
        std::vector<HWND> windows{properties_.ListHandle(), properties_.ValueHandle()};
        std::ranges::transform(editors_, std::back_inserter(windows),
                               [](const Editor* editor) { return editor->designer.PanelHandle(); });
        return windows;
    }
    case Panel::Chat:
        return {chat_.Handle()};
    case Panel::Outline:
        return {outlineView_.Handle()};
    case Panel::Output:
        return {monitor_.Handle(), output_.Handle()};
    case Panel::References:
        return {referencesView_.Handle()};
    case Panel::Debug:
        return {debugView_.Handle()};
    default:
        return {stacksView_.Handle()};
    }
}

void MainWindow::SetPanelFont(Panel panel, HFONT font, UINT dpi)
{
    panelFonts_[static_cast<size_t>(panel)] = font;
    switch (panel) {
    case Panel::Projects:
        SendMessageW(tree_.Handle(), WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        TreeView_SetItemHeight(tree_.Handle(), MulDiv(20, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI));
        filter_.SetFont(font, dpi);
        break;
    case Panel::WorkingFiles:
        working_.SetFont(font, dpi);
        break;
    case Panel::Changes:
        changes_.SetFont(font, dpi);
        break;
    case Panel::Filesystem:
        explorer_.SetFont(font, dpi);
        break;
    case Panel::Searches:
        searches_.SetFont(font, dpi);
        break;
    case Panel::Properties:
        properties_.SetFont(font, dpi);
        for (Editor* editor : editors_) {
            editor->designer.SetPanelFont(font, dpi);
        }
        break;
    case Panel::Chat:
        chat_.SetFont(font, dpi);
        break;
    case Panel::Outline:
        outlineView_.SetFont(font, dpi);
        break;
    case Panel::Output:
        output_.SetFont(font, dpi);
        monitor_.SetFont(font, dpi);
        break;
    case Panel::References:
        referencesView_.SetFont(font, dpi);
        break;
    case Panel::Debug:
        debugView_.SetFont(font, dpi);
        break;
    case Panel::Stacks:
        stacksView_.SetFont(font, dpi);
        break;
    }
}

/// @param area  In the window that the panel is in.
void MainWindow::MovePanel(Panel panel, RECT area)
{
    switch (panel) {
    case Panel::Projects: {
        const int width  = std::max(0L, area.right - area.left);
        const int filter = filter_.Height();
        MoveWindow(filter_.Handle(), area.left, area.top, width, filter, TRUE);
        MoveWindow(tree_.Handle(), area.left, area.top + filter, width, std::max(0L, area.bottom - area.top - filter), TRUE);
        break;
    }
    case Panel::WorkingFiles:
        working_.Move(area);
        break;
    case Panel::Changes:
        changes_.Move(area);
        break;
    case Panel::Filesystem:
        explorer_.Move(area);
        break;
    case Panel::Searches:
        searches_.Move(area);
        break;
    case Panel::Properties:
        properties_.Move(area);
        for (Editor* editor : editors_) {
            editor->designer.MovePanel(area);
        }
        break;
    case Panel::Chat:
        chat_.Move(area);
        break;
    case Panel::Outline:
        outlineView_.Move(area);
        break;
    case Panel::Output: {
        const RECT splitter = MonitorVisible() ? MonitorSplitterIn(area) : RECT{};
        if (MonitorVisible()) {
            monitor_.Move({area.left, area.top, splitter.left, area.bottom});
            area.left = splitter.right;
        }
        output_.Move(area);
        if (FloatingPanel& window = floats_[static_cast<size_t>(panel)]; window.Handle()) {
            window.SetSplitter(splitter);
        }
        break;
    }
    case Panel::References:
        referencesView_.Move(area);
        break;
    case Panel::Debug:
        debugView_.Move(area);
        break;
    case Panel::Stacks:
        stacksView_.Move(area);
        break;
    }
}

void MainWindow::FocusPanel(Panel panel)
{
    SetFocus(IsPage(panel)                ? PageHandle(static_cast<Page>(panel))
             : panel == Panel::Output     ? output_.Handle()
             : panel == Panel::References ? referencesView_.Handle()
             : panel == Panel::Debug      ? debugView_.Handle()
                                          : stacksView_.Handle());
}

// --- Hiding ---

void MainWindow::ShowSide(bool right, bool show)
{
    if (show && view_.pages.On(right).empty()) { // otherwise there would be nothing to see
        if (right) {
            view_.pages.Move(Page::WorkingFiles, true);
        } else {
            view_.pages.Dock(Page::Projects);
        }
    }
    const bool focused = std::ranges::any_of(view_.pages.On(right), [this](Page page) { return PageFocused(page); });
    view_.pages.ShowSide(right, show);
    UpdatePages();
    if (focused && !show) {
        SetFocus(hwnd_);
        FocusFile();
    }
}

/// What was there when it was hidden comes back, otherwise the output.
void MainWindow::ShowBottomSide(bool show)
{
    if (show) {
        const HiddenBottom hidden = std::exchange(hiddenBottom_, {});
        if (hidden.references && !references_) {
            references_ = true;
            if (!referencesComplete_) { // the index may have read more files in the meantime
                SetTimer(hwnd_, kReferencesTimer, kReferencesInterval, nullptr);
            }
        }
        view_.output = view_.output || hidden.output;
        debug_       = debug_ || hidden.debug;
        stacks_      = stacks_ || hidden.stacks;
        bottomTop_   = hidden.top;
        view_.output = view_.output || !BottomVisible();
        ShowBottom();
        return;
    }
    const std::vector<Panel> panels = BottomPanels();
    const auto open = [&panels](Panel panel) { return std::ranges::find(panels, panel) != panels.end(); };
    const bool focused = (open(Panel::Output) && (output_.HasFocus() || GetFocus() == monitor_.Handle())) ||
                         (open(Panel::References) && referencesView_.HasFocus()) || (open(Panel::Debug) && debugView_.HasFocus()) ||
                         (open(Panel::Stacks) && stacksView_.HasFocus());
    hiddenBottom_ = {open(Panel::Output), open(Panel::References), open(Panel::Debug), open(Panel::Stacks), PanelOnTop(Zone::Bottom)};
    if (hiddenBottom_.output) {
        view_.output = false;
    }
    if (hiddenBottom_.references) {
        references_ = false;
    }
    if (hiddenBottom_.debug) {
        debug_ = false;
    }
    if (hiddenBottom_.stacks) {
        stacks_ = false;
    }
    ShowBottom();
    if (focused) {
        SetFocus(hwnd_);
        FocusFile();
    }
}

void MainWindow::ToggleZone(Zone zone)
{
    const bool show = !ZoneVisible(zone) || (maximized_ && *maximized_ != zone); // behind another one that is maximized
    RestorePanels();
    if (zone == Zone::Bottom && show && view_.outputFloats && !hiddenBottom_.references && !hiddenBottom_.debug &&
        !hiddenBottom_.stacks) {
        ShowOutput(!OutputVisible()); // nothing else could be there, so the command is for its window
    } else if (zone == Zone::Bottom) {
        ShowBottomSide(show);
    } else {
        ShowSide(zone == Zone::Right, show);
    }
    SaveView();
}

// --- Maximizing ---

/// Over everything between the toolbar and the status bar, or back to its place.
void MainWindow::ToggleMaximized(Zone zone)
{
    if (maximized_ == zone) {
        maximized_.reset();
    } else {
        maximized_ = zone;
    }
    Layout();
    if (zone == Zone::Files) {
        FocusEditor(mainEditor_);
    } else {
        FocusPanel(PanelOnTop(zone));
    }
}

/// Of the panel on top, or of the file.
std::wstring MainWindow::MaximizedTitle() const
{
    return maximized_ == Zone::Files ? mainEditor_.document.filename().wstring() : PanelCaption(PanelOnTop(*maximized_));
}

/// Back to the usual places.
void MainWindow::RestorePanels()
{
    if (maximized_) {
        maximized_.reset();
        Layout();
    }
}

/// If the active file is one that a maximized panel covers.
void MainWindow::UncoverFiles()
{
    if (maximized_ && *maximized_ != Zone::Files && editor_ == &mainEditor_) {
        RestorePanels();
    }
}

/// If a panel is to be seen that another one or the files cover.
void MainWindow::Uncover(Panel panel)
{
    if (maximized_ && !Floating(panel) && *maximized_ != ZoneOf(panel)) {
        RestorePanels();
    }
}

/// Tab and F6 must not go to what a maximized panel covers. That lies beside the window, see Layout().
void MainWindow::EnableCovered()
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    for (HWND child = GetWindow(hwnd_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        RECT area{};
        GetWindowRect(child, &area);
        MapWindowPoints(nullptr, hwnd_, reinterpret_cast<POINT*>(&area), 2);
        EnableWindow(child, !maximized_ || area.left < client.right);
    }
}

// --- Windows of their own ---

void MainWindow::FloatPanel(Panel panel)
{
    FinishEditing();
    RestorePanels(); // so that a new window gets the usual size
    RECT& bounds = view_.floatBounds[static_cast<size_t>(panel)];
    if (IsRectEmpty(&bounds)) {
        for (const HWND part : PanelWindows(panel)) {
            RECT area{};
            if (IsWindowVisible(part) && GetWindowRect(part, &area)) {
                UnionRect(&bounds, &bounds, &area);
            }
        }
        bounds.right  = std::max<LONG>(bounds.right, bounds.left + Scale(kFloatWidth));
        bounds.bottom = std::max<LONG>(bounds.bottom, bounds.top + Scale(kFloatHeight));
        OffsetRect(&bounds, Scale(kFloatShift), Scale(kFloatShift));
    }
    if (IsPage(panel)) {
        view_.pages.Float(static_cast<Page>(panel));
        UpdatePages();
    } else {
        BottomFloats(panel) = true;
        ShowBottom();
    }
    FocusPanel(panel);
    SaveView();
}

void MainWindow::DockPanel(Panel panel)
{
    FinishEditing();
    if (IsPage(panel)) {
        view_.pages.Dock(static_cast<Page>(panel));
        UpdatePages();
    } else {
        BottomFloats(panel) = false;
        bottomTop_ = panel;
        ShowBottom();
    }
    Uncover(panel);
    FocusPanel(panel);
    SaveView();
}

/// Makes and removes the windows, and moves the panels into them and back. Nothing gets visible by that.
void MainWindow::UpdateFloats()
{
    for (size_t i = 0; i < kPanels; ++i) {
        const Panel panel     = static_cast<Panel>(i);
        FloatingPanel& window = floats_[i];
        if (Floating(panel) == (window.Handle() != nullptr)) {
            continue;
        }
        const bool create = !window.Handle();
        if (create) {
            RECT bounds = view_.floatBounds[i];
            if (IsRectEmpty(&bounds)) { // only if the settings were changed by hand
                GetWindowRect(hwnd_, &bounds);
                bounds.right  = bounds.left + Scale(kFloatWidth);
                bounds.bottom = bounds.top + Scale(kFloatHeight);
            }
            if (!window.Create(hwnd_, PanelCaption(panel), Settings::OntoMonitor(bounds), *this)) {
                continue;
            }
        } else {
            view_.floatBounds[i] = window.Bounds();
        }
        for (const HWND part : PanelWindows(panel)) {
            SetParent(part, create ? window.Handle() : hwnd_);
            EnableWindow(part, TRUE); // see EnableCovered()
        }
        if (create) {
            OnFloatLayout(window);
        } else {
            SetPanelFont(panel, font_, dpi_);
            floatsShown_[i] = false;
            window.Destroy();
        }
    }
}

/// Shows those whose panel is to be seen, and hides the others.
void MainWindow::ShowFloats()
{
    if (!started_) {
        return;
    }
    for (size_t i = 0; i < kPanels; ++i) {
        FloatingPanel& window = floats_[i];
        const bool show = window.Handle() && PanelVisible(static_cast<Panel>(i));
        if (window.Handle() && show != floatsShown_[i]) {
            floatsShown_[i] = show;
            ShowWindow(window.Handle(), show ? SW_SHOWNA : SW_HIDE);
        }
    }
}

/// Of the panels and the files that have one of their own.
std::vector<FloatingPanel*> MainWindow::Windows()
{
    std::vector<FloatingPanel*> windows;
    for (FloatingPanel& window : floats_) {
        if (window.Handle()) {
            windows.push_back(&window);
        }
    }
    std::ranges::transform(fileWindows_, std::back_inserter(windows),
                           [](const std::unique_ptr<Editor>& editor) { return &editor->window; });
    return windows;
}

bool MainWindow::IsFloat(HWND window)
{
    return window &&
           std::ranges::any_of(Windows(), [window](const FloatingPanel* floating) { return floating->Handle() == window; });
}

void MainWindow::OnFloatLayout(FloatingPanel& window)
{
    if (Editor* editor = EditorIn(window)) {
        if (editor->font != window.Font()) {
            editor->font = window.Font();
            editor->file.SetFont(window.Font(), window.Dpi());
            editor->tabs.SetFont(window.Font(), window.Dpi());
            editor->designer.SetViewFont(window.Font(), window.Dpi());
        }
        RECT client{};
        GetClientRect(window.Handle(), &client);
        LayoutEditor(*editor, client);
        return;
    }
    if (!IsPanel(window)) { // of a file, and just being created or closed
        return;
    }
    const Panel panel = PanelIn(window);
    if (!window.Handle() || GetParent(PanelWindows(panel).front()) != window.Handle()) { // is just being created
        return;
    }
    if (panelFonts_[static_cast<size_t>(panel)] != window.Font()) {
        SetPanelFont(panel, window.Font(), window.Dpi());
    }
    RECT client{};
    GetClientRect(window.Handle(), &client);
    MovePanel(panel, client);
}

void MainWindow::OnFloatMoving(FloatingPanel& window)
{
    if (Editor* editor = EditorIn(window)) {
        editor->file.CloseSymbols();
    }
}

void MainWindow::OnFloatFocus(FloatingPanel& window)
{
    if (Editor* editor = EditorIn(window)) {
        FocusEditor(*editor);
    } else if (IsPanel(window)) {
        FocusPanel(PanelIn(window));
    }
}

void MainWindow::OnFloatDocked(FloatingPanel& window)
{
    if (const Editor* editor = EditorIn(window)) {
        DockDocument(documents_.Find(editor->document));
    } else if (IsPanel(window)) {
        DockPanel(PanelIn(window));
    }
}

void MainWindow::OnFloatClosed(FloatingPanel& window)
{
    if (const Editor* editor = EditorIn(window)) {
        CloseDocument(documents_.Find(editor->document));
        return;
    }
    if (!IsPanel(window)) {
        return;
    }
    const Panel panel = PanelIn(window);
    FinishEditing();
    SetActiveWindow(hwnd_); // Windows might choose another program otherwise
    if (IsPage(panel)) {
        view_.pages.CloseFloat(static_cast<Page>(panel));
        UpdatePages();
    } else if (panel == Panel::Output) {
        ShowOutput(false);
    } else if (panel == Panel::References) {
        ShowReferences(false);
    } else if (panel == Panel::Debug) {
        ShowDebug(false);
    } else {
        ShowParallelStacks(false);
    }
    SaveView();
}

/// Only the output has a splitter.
void MainWindow::OnFloatSplitter(FloatingPanel& window, int left)
{
    RECT client{};
    GetClientRect(window.Handle(), &client);
    SetMonitorShare(left, client.right);
    OnFloatLayout(window);
    // These have moved over each other, which leaves remains of one on the other.
    RedrawWindow(window.Handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

bool MainWindow::HandleDialogKeys(MSG& message)
{
    for (const FloatingPanel* window : Windows()) {
        if (message.hwnd == window->Handle() || IsChild(window->Handle(), message.hwnd)) {
            return IsDialogMessageW(window->Handle(), &message) != FALSE;
        }
    }
    return IsDialogMessageW(hwnd_, &message) != FALSE;
}
