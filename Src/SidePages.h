#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

/// What can be beside the file: the project tree on the left, and the other pages on the side that the user has
/// chosen for each of them. The pages of a side lie on each other, with tabs below.
enum class Page { Projects, WorkingFiles, Changes, Filesystem, Searches, Properties, Chat, Outline };
constexpr size_t kPages = 8;

/// All that can be around the file, or in a window of its own: the pages, in their order, and what is below the file.
enum class Panel { Projects, WorkingFiles, Changes, Filesystem, Searches, Properties, Chat, Outline, Output, References,
                   Debug, Stacks };
constexpr size_t kPanels = 12;

constexpr Panel PanelOf(Page page) { return static_cast<Panel>(page); }
constexpr bool IsPage(Panel panel) { return static_cast<size_t>(panel) < kPages; }

/// Where the panels are that are not in a window of their own, and the files with their tabs.
enum class Zone { Left, Bottom, Right, Files };

/// Which page is where, and which ones are to be seen.
class SidePages {
public:
    /// The side that the page belongs to, also while it is in a window of its own.
    bool OnRight(Page page) const { return right_[Index(page)]; }
    /// Whether the page is in a window of its own, or gets one when it is shown.
    bool Floating(Page page) const { return floating_[Index(page)]; }
    /// Whether that window is open.
    bool FloatOpen(Page page) const { return Floating(page) && open_[Index(page)]; }
    /// The page on top, whether its side is hidden or not.
    Page Active(bool right) const { return right ? activeRight_ : activeLeft_; }
    /// Whether a side is to be seen; without a page it is not.
    bool SideVisible(bool right) const { return SideWanted(right) && !On(right).empty(); }
    bool LeftVisible() const { return SideVisible(false); }
    bool RightVisible() const { return SideVisible(true); }
    bool SideWanted(bool right) const { return right ? rightVisible_ : leftVisible_; }
    bool Visible(Page page) const
    {
        return Floating(page) ? FloatOpen(page) : SideVisible(OnRight(page)) && Active(OnRight(page)) == page;
    }
    /// The pages of a side in the order of their tabs, without those in windows of their own.
    std::vector<Page> On(bool right) const
    {
        std::vector<Page> pages;
        for (size_t i = 0; i < kPages; ++i) {
            if (right_[i] == right && !floating_[i]) {
                pages.push_back(static_cast<Page>(i));
            }
        }
        return pages;
    }

    /// Puts the page on top, and shows its side or its window.
    void Show(Page page)
    {
        SetActive(page);
        if (Floating(page)) {
            open_[Index(page)] = true;
        } else {
            ShowSide(OnRight(page), true);
        }
    }
    /// Only puts the page on top, for when its side is shown again.
    void SetActive(Page page)
    {
        if (!Floating(page)) {
            (OnRight(page) ? activeRight_ : activeLeft_) = page;
        }
    }
    void ShowSide(bool right, bool show) { (right ? rightVisible_ : leftVisible_) = show; }
    /// To the other side, where it is on top then, also out of a window. The projects stay on the left.
    void Move(Page page, bool right)
    {
        if (page == Page::Projects || (OnRight(page) == right && !Floating(page))) {
            return;
        }
        right_[Index(page)] = right;
        Dock(page);
    }
    /// Into a window of its own.
    void Float(Page page, bool open = true)
    {
        floating_[Index(page)] = true;
        open_[Index(page)]     = open;
        FindActive();
    }
    void CloseFloat(Page page) { open_[Index(page)] = false; }
    /// Back to its side, where it is on top then.
    void Dock(Page page)
    {
        floating_[Index(page)] = false;
        Show(page);
        FindActive();
    }

private:
    static size_t Index(Page page) { return static_cast<size_t>(page); }
    /// Another one if the page on top has gone from its side.
    void FindActive()
    {
        for (const bool right : {false, true}) {
            const std::vector<Page> pages = On(right);
            if (!pages.empty() && std::ranges::find(pages, Active(right)) == pages.end()) {
                (right ? activeRight_ : activeLeft_) = pages.front();
            }
        }
    }

    std::array<bool, kPages> right_{false, true, true, false, false, true, true, true};
    std::array<bool, kPages> floating_{};
    std::array<bool, kPages> open_{}; ///< The windows.
    Page activeLeft_   = Page::Projects;
    Page activeRight_  = Page::Properties;
    bool leftVisible_  = true;
    bool rightVisible_ = true;
};
