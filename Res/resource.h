#pragma once

// The application icon needs the lowest icon ID: Explorer shows that one.
#define IDI_APP 1

#define IDR_MAIN 100

#define IDM_FILE_OPEN         40001
#define IDM_FILE_RELOAD       40002
#define IDM_FILE_CLOSE        40003
#define IDM_FILE_EXIT         40004
#define IDM_FILE_ADD          40005
#define IDM_FILE_SETTINGS     40006
#define IDM_EDIT_COPY_VALUE   40021
#define IDM_EDIT_COPY_JSON    40022
#define IDM_EDIT_FIND         40023
#define IDM_EDIT_FIND_NEXT    40024
#define IDM_EDIT_FIND_PREVIOUS 40025
#define IDM_EDIT_FIND_IN_FILES 40026
#define IDM_VIEW_EXPAND_ALL   40011
#define IDM_VIEW_COLLAPSE_ALL 40012
#define IDM_VIEW_PROPERTIES   40013
#define IDM_VIEW_WORD_WRAP    40014
#define IDM_VIEW_MINIMAP      40015
#define IDM_VIEW_PROJECTS     40016 // consecutive for CheckMenuRadioItem
#define IDM_VIEW_FILESYSTEM   40017

// View > Show Symbols
#define IDM_SHOW_SPACE_TAB     40041
#define IDM_SHOW_LINE_ENDS     40042
#define IDM_SHOW_INDENT_GUIDES 40043

// View > Tab Size, consecutive from 1 to 8 columns
#define IDM_TAB_SIZE_1        40051
#define IDM_TAB_SIZE_8        40058

// View > Theme, consecutive for CheckMenuRadioItem
#define IDM_THEME_SYSTEM      40031
#define IDM_THEME_LIGHT       40032
#define IDM_THEME_DARK        40033

// File > Recent Files: one for each entry, from the first one on
#define IDM_RECENT_CLEAR      40100
#define IDM_RECENT_FIRST      40101
