#pragma once

#include <windows.h>
#include <commctrl.h>

#include <initializer_list>
#include <string_view>

/// A part of the text of a tree item.
struct TextRun {
    std::wstring_view text;
    COLORREF color = CLR_NONE; ///< CLR_NONE leaves this part as the tree has drawn it.
    bool marked = false;       ///< On the color of a search match.
};

/// For CDDS_ITEMPOSTPAINT of a tree: draws the parts over the text of the item, one after the other.
void DrawTreeText(const NMTVCUSTOMDRAW& draw, std::initializer_list<TextRun> runs);
