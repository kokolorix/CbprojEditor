#include "TreeText.h"

#include <algorithm>

#include "Theme.h"

void DrawTreeText(const NMTVCUSTOMDRAW& draw, std::initializer_list<TextRun> runs)
{
    RECT area{};
    const HWND tree = draw.nmcd.hdr.hwndFrom;
    if (!TreeView_GetItemRect(tree, reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec), &area, TRUE)) {
        return;
    }
    HDC dc = draw.nmcd.hdc;
    const int state = SaveDC(dc);
    SetBkMode(dc, TRANSPARENT);
    LONG x = area.left + 2; // the space that the tree leaves before the text
    for (const TextRun& run : runs) {
        SIZE size{};
        GetTextExtentPoint32W(dc, run.text.data(), static_cast<int>(run.text.size()), &size);
        RECT part{x, area.top, std::min(area.right, x + size.cx), area.bottom};
        if (run.color != CLR_NONE && part.left < part.right) {
            if (run.marked) {
                RECT mark = part; // no higher than the text, so that there is a gap to the next line
                InflateRect(&mark, 0, -std::max(0L, (part.bottom - part.top - size.cy) / 2));
                FillRect(dc, &mark, Theme::Brush(Theme::Colors().findMatch));
            }
            SetTextColor(dc, run.color);
            DrawTextW(dc, run.text.data(), static_cast<int>(run.text.size()), &part,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        x += size.cx;
    }
    RestoreDC(dc, state);
}
