#pragma once

#include <array>
#include <cstddef>
#include <vector>

/// What can be beside the file: the project tree on the left, and the other pages on the side that the user has
/// chosen for each of them. The pages of a side lie on each other, with tabs below.
enum class Page { Projects, WorkingFiles, Filesystem, Searches, Properties };
constexpr size_t kPages = 5;

/// Which page is where, and which ones are to be seen.
class SidePages {
public:
    bool OnRight(Page page) const { return right_[Index(page)]; }
    /// The page on top, wherever its side is hidden or not.
    Page Active(bool right) const { return right ? activeRight_ : activeLeft_; }
    /// Whether the right side is to be seen; without a page it is not.
    bool RightVisible() const { return rightVisible_ && !On(true).empty(); }
    bool RightWanted() const { return rightVisible_; }
    bool Visible(Page page) const { return OnRight(page) ? RightVisible() && activeRight_ == page : activeLeft_ == page; }
    /// The pages of a side in the order of their tabs.
    std::vector<Page> On(bool right) const
    {
        std::vector<Page> pages;
        for (size_t i = 0; i < kPages; ++i) {
            if (right_[i] == right) {
                pages.push_back(static_cast<Page>(i));
            }
        }
        return pages;
    }

    /// Puts the page on top, and shows the right side for it.
    void Show(Page page)
    {
        if (OnRight(page)) {
            activeRight_  = page;
            rightVisible_ = true;
        } else {
            activeLeft_ = page;
        }
    }
    void ShowRight(bool show) { rightVisible_ = show; }
    /// To the other side, where it is on top then. The projects stay on the left.
    void Move(Page page, bool right)
    {
        if (page == Page::Projects || OnRight(page) == right) {
            return;
        }
        right_[Index(page)] = right;
        if (!right && activeRight_ == page) {
            if (const std::vector<Page> rest = On(true); !rest.empty()) {
                activeRight_ = rest.front();
            }
        } else if (right && activeLeft_ == page) {
            activeLeft_ = Page::Projects;
        }
        Show(page);
    }

private:
    static size_t Index(Page page) { return static_cast<size_t>(page); }

    std::array<bool, kPages> right_{false, true, false, false, true};
    Page activeLeft_   = Page::Projects;
    Page activeRight_  = Page::Properties;
    bool rightVisible_ = true;
};
