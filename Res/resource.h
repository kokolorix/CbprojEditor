#pragma once

// The application icon needs the lowest icon ID: Explorer shows that one.
#define IDI_APP 1

#define IDR_MAIN 100
#define IDR_VCL_CATALOG 110 // see Tools/VclCatalog.cpp
#define IDR_VCL_PALETTE 111 // see Tools/VclPalette.cpp
#define IDR_VCL_UNITS   116 // see Tools/VclCatalog.cpp

#ifndef IDC_STATIC
#define IDC_STATIC (-1)
#endif

#define IDD_PROPERTY       101
#define IDC_PROPERTY_LEVEL 1001
#define IDC_PROPERTY_NAME  1002
#define IDC_PROPERTY_VALUE 1003
#define IDC_PROPERTY_NOTE  1004

#define IDD_CLONE          102
#define IDC_CLONE_UNIT     1011
#define IDC_CLONE_CLASS    1012
#define IDC_CLONE_NOTE     1013

#define IDD_ABOUT           103
#define IDC_ABOUT_VERSION   1021
#define IDC_ABOUT_BUILT     1022
#define IDC_ABOUT_COMMIT    1023
#define IDC_ABOUT_COPY      1024
#define IDC_ABOUT_DIRTY     1025
#define IDC_ABOUT_SHORTCUTS 1026
#define IDC_ABOUT_UPDATES   1027
#define IDC_ABOUT_LINE      1028

#define IDD_UPDATE           104
#define IDC_UPDATE_RUNNING   1031
#define IDC_UPDATE_STATUS    1032
#define IDC_UPDATE_AUTOMATIC 1033
#define IDC_UPDATE_PAGE      1034
#define IDC_UPDATE_CHECK     1035
#define IDC_UPDATE_INSTALL   1036
#define IDC_UPDATE_AUTOMATIC_TEXT 1037

#define IDD_NEW_FILE        105
#define IDD_NEW_ITEMS       106
#define IDC_NEW_LIST        1041
#define IDC_NEW_NAME        1042
#define IDC_NEW_CLASS       1043
#define IDC_NEW_NOTE        1044

#define IDD_FOLDER          107
#define IDC_FOLDER_NAME     1051
#define IDC_FOLDER_NOTE     1052

#define IDD_STRINGS         108
#define IDC_STRINGS_TEXT    1061
#define IDC_STRINGS_NOTE    1062

#define IDD_ALIGN           109
#define IDC_ALIGN_X         1071 // consecutive, in the order of form::Along
#define IDC_ALIGN_X_LAST    1076
#define IDC_ALIGN_Y         1081
#define IDC_ALIGN_Y_LAST    1086

#define IDD_SIZE            112
#define IDC_SIZE_X          1091 // consecutive, in the order of form::Resize
#define IDC_SIZE_X_LAST     1094
#define IDC_SIZE_Y          1095
#define IDC_SIZE_Y_LAST     1098
#define IDC_SIZE_WIDTH      1099
#define IDC_SIZE_HEIGHT     1100

#define IDD_SCALE           113
#define IDC_SCALE_FACTOR    1101

#define IDD_ORDER           114
#define IDC_ORDER_LABEL     1111
#define IDC_ORDER_LIST      1112
#define IDC_ORDER_UP        1113
#define IDC_ORDER_DOWN      1114

#define IDD_HISTORY         115
#define IDC_HISTORY_FILTER  1121
#define IDC_HISTORY_LIST    1122
#define IDC_HISTORY_REMOVE  1123
#define IDC_HISTORY_CLEAR   1124

#define IDD_IMAGES          116
#define IDC_IMAGES_PREVIEW  1131
#define IDC_IMAGES_TRANSPARENT 1132
#define IDC_IMAGES_FILL     1133
#define IDC_IMAGES_FIT      1134 // consecutive, in the order of images::Fit
#define IDC_IMAGES_FIT_LAST 1136
#define IDC_IMAGES_LIST     1137
#define IDC_IMAGES_ADD      1138
#define IDC_IMAGES_REPLACE  1139
#define IDC_IMAGES_DELETE   1140
#define IDC_IMAGES_CLEAR    1141
#define IDC_IMAGES_EXPORT   1142
#define IDC_IMAGES_APPLY    1143
#define IDC_IMAGES_COUNT    1144

#define IDD_NEW_PROJECT     117 // the list and the note are those of IDD_NEW_ITEMS
#define IDC_NEWPROJECT_NAME   1151
#define IDC_NEWPROJECT_FOLDER 1152
#define IDC_NEWPROJECT_BROWSE 1153

#define IDD_TOOLS           120
#define IDC_TOOLS_LIST      1201
#define IDC_TOOLS_ADD       1202
#define IDC_TOOLS_REMOVE    1203
#define IDC_TOOLS_UP        1204
#define IDC_TOOLS_DOWN      1205
#define IDC_TOOLS_NAME      1206
#define IDC_TOOLS_KIND      1207
#define IDC_TOOLS_COMMAND   1208
#define IDC_TOOLS_ARGUMENTS 1209
#define IDC_TOOLS_FOLDER    1210
#define IDC_TOOLS_WINDOW    1211
#define IDC_TOOLS_SAVE      1212
#define IDC_TOOLS_SAVE_TEXT 1213
#define IDC_TOOLS_NOTE      1214
#define IDC_TOOLS_BROWSE_COMMAND   1215
#define IDC_TOOLS_BROWSE_FOLDER    1216
#define IDC_TOOLS_INSERT_COMMAND   1217
#define IDC_TOOLS_INSERT_ARGUMENTS 1218
#define IDC_TOOLS_INSERT_FOLDER    1219
#define IDC_TOOLS_SCRIPT           1220
#define IDC_TOOLS_OWNER            1221
#define IDC_TOOLS_ICON             1222
#define IDC_TOOLS_BROWSE_ICON      1223
#define IDC_TOOLS_INSERT_ICON      1224
#define IDC_TOOLS_PICTURE          1225

#define IDD_SCRIPT                 121
#define IDC_SCRIPT_TEXT            1251
#define IDC_SCRIPT_RESULT          1252
#define IDC_SCRIPT_STATE           1253
#define IDC_SCRIPT_NOTE            1254
#define IDC_SCRIPT_INSERT          1255
#define IDC_SCRIPT_RESOLVE         1256
#define IDC_SCRIPT_RUN             1257
#define IDC_SCRIPT_STOP            1258

#define IDD_OPTIONS                130
#define IDC_OPTIONS_PAGES          1301
#define IDC_OPTIONS_CONFIGURATION  1302
#define IDC_OPTIONS_PLATFORM       1303
#define IDC_OPTIONS_NOTE           1304
#define IDC_OPTIONS_RESET          1305
// One for each build event, in the order of options::kEvents
#define IDC_OPTIONS_EVENT_LABEL    1310
#define IDC_OPTIONS_INHERITED      1313
#define IDC_OPTIONS_COMMANDS       1316
#define IDC_OPTIONS_CANCEL         1319
#define IDC_OPTIONS_CANCEL_TEXT    1322
#define IDC_OPTIONS_MERGE          1325
#define IDC_OPTIONS_MERGE_TEXT     1328
#define IDC_OPTIONS_WHEN_LABEL     1331
#define IDC_OPTIONS_WHEN           1332
#define IDC_OPTIONS_SCRIPT         1333 // three
// One for the icon and for each logo
#define IDC_OPTIONS_ICON_LABEL     1340
#define IDC_OPTIONS_ICON_PICTURE   1343
#define IDC_OPTIONS_ICON_PATH      1346
#define IDC_OPTIONS_ICON_LOAD      1349
#define IDC_OPTIONS_ICON_DEFAULT   1352
#define IDC_OPTIONS_ICON_INFO      1355
#define IDC_OPTIONS_INCLUDE        1360
#define IDC_OPTIONS_INCLUDE_TEXT   1361
#define IDC_OPTIONS_NUMBER_LABEL   1362 // four each
#define IDC_OPTIONS_NUMBER         1366
#define IDC_OPTIONS_SPIN           1370
#define IDC_OPTIONS_BUILD_LABEL    1374
#define IDC_OPTIONS_BUILD          1375
#define IDC_OPTIONS_FLAG           1376 // five each
#define IDC_OPTIONS_FLAG_TEXT      1381
#define IDC_OPTIONS_LOCALE_LABEL   1386
#define IDC_OPTIONS_LOCALE         1387
#define IDC_OPTIONS_KEYS_LABEL     1388
#define IDC_OPTIONS_KEYS           1389
#define IDC_OPTIONS_KEY_ADD        1390
#define IDC_OPTIONS_KEY_DELETE     1391
#define IDC_OPTIONS_MANIFEST_LABEL 1400
#define IDC_OPTIONS_MANIFEST       1401
#define IDC_OPTIONS_CUSTOM_LABEL   1402
#define IDC_OPTIONS_CUSTOM         1403
#define IDC_OPTIONS_CUSTOM_LOAD    1404
#define IDC_OPTIONS_CUSTOM_INFO    1405
#define IDC_OPTIONS_THEMES         1406
#define IDC_OPTIONS_THEMES_TEXT    1407
#define IDC_OPTIONS_DPI_LABEL      1408
#define IDC_OPTIONS_DPI            1409
#define IDC_OPTIONS_LEVEL_LABEL    1410
#define IDC_OPTIONS_LEVEL          1411
#define IDC_OPTIONS_ACCESS         1412
#define IDC_OPTIONS_ACCESS_TEXT    1413
#define IDC_OPTIONS_TITLE_LABEL    1415
#define IDC_OPTIONS_TITLE          1416
#define IDC_OPTIONS_HELP_LABEL     1417
#define IDC_OPTIONS_HELP           1418
#define IDC_OPTIONS_HELP_LOAD      1419
#define IDC_OPTIONS_STYLES_LABEL   1420
#define IDC_OPTIONS_STYLES         1421
#define IDC_OPTIONS_STYLE_LABEL    1422
#define IDC_OPTIONS_STYLE          1423
#define IDC_OPTIONS_MAIN_LABEL     1430
#define IDC_OPTIONS_MAIN           1431
#define IDC_OPTIONS_CREATED_LABEL  1432
#define IDC_OPTIONS_CREATED        1433
#define IDC_OPTIONS_OTHERS_LABEL   1434
#define IDC_OPTIONS_OTHERS         1435
#define IDC_OPTIONS_FORM_REMOVE    1436
#define IDC_OPTIONS_FORM_NONE      1437
#define IDC_OPTIONS_FORM_ADD       1438
#define IDC_OPTIONS_FORM_ALL       1439
#define IDC_OPTIONS_FORM_UP        1440
#define IDC_OPTIONS_FORM_DOWN      1441
// Host application, parameters, working directory, source path and launcher
#define IDC_OPTIONS_DEBUG_LABEL    1445
#define IDC_OPTIONS_DEBUG_TEXT     1450
#define IDC_OPTIONS_DEBUG_LOAD     1455
#define IDC_OPTIONS_LAUNCHER       1460
#define IDC_OPTIONS_LAUNCHER_TEXT  1461
#define IDC_OPTIONS_SYMPATH_LABEL  1465
#define IDC_OPTIONS_SYMPATH        1466
#define IDC_OPTIONS_SYMPATH_LOAD   1467
#define IDC_OPTIONS_LOADALL        1468
#define IDC_OPTIONS_LOADALL_TEXT   1469
#define IDC_OPTIONS_LOADOTHER      1470
#define IDC_OPTIONS_LOADOTHER_TEXT 1471
#define IDC_OPTIONS_SYMTABS_LABEL  1472
#define IDC_OPTIONS_SYMTABS        1473
#define IDC_OPTIONS_SYMTAB_ADD     1474
#define IDC_OPTIONS_SYMTAB_DELETE  1475
#define IDC_OPTIONS_SYMTAB_UP      1476
#define IDC_OPTIONS_SYMTAB_DOWN    1477
#define IDC_OPTIONS_ENV_LABEL      1480
#define IDC_OPTIONS_ENV            1481
#define IDC_OPTIONS_ENV_ADD        1482
#define IDC_OPTIONS_ENV_DELETE     1483
#define IDC_OPTIONS_SYSVARS        1484
#define IDC_OPTIONS_SYSVARS_TEXT   1485
#define IDC_OPTIONS_PACKAGES       1490
#define IDC_OPTIONS_PACKAGES_TEXT  1491
#define IDC_OPTIONS_IMPORTS_LABEL  1492
#define IDC_OPTIONS_IMPORTS        1493

#define IDD_WORKING_FOLDER         136
#define IDC_WORKING_FOLDER         1701
#define IDC_WORKING_BROWSE         1702
#define IDC_WORKING_AUTOMATIC      1703
#define IDC_WORKING_NOTE           1704

#define IDD_OUTPUT_COLORS          131
#define IDC_COLORS_LIST            1501
#define IDC_COLORS_ADD             1502
#define IDC_COLORS_REMOVE          1503
#define IDC_COLORS_UP              1504
#define IDC_COLORS_DOWN            1505
#define IDC_COLORS_PATTERN         1506
#define IDC_COLORS_KIND            1507
#define IDC_COLORS_CASE            1508
#define IDC_COLORS_CASE_TEXT       1509
#define IDC_COLORS_NOTE            1510
#define IDC_COLORS_DEFAULTS        1511
// One for each kind, in the order of OutputKind
#define IDC_COLORS_LIGHT           1520
#define IDC_COLORS_DARK            1530

#define IDD_START                  133
#define IDC_START_LIST             1601
#define IDC_START_REMOVE           1602
#define IDC_START_NOTE             1603
// One for each field: parameters, host application, working directory
#define IDC_START_LABEL            1610
#define IDC_START_VALUE            1620

#define IDD_CLAUDE_KEY             137
#define IDC_CLAUDE_KEY             1811
#define IDC_CLAUDE_KEY_NOTE        1812
#define IDC_CLAUDE_KEY_PAGE        1813
#define IDC_CLAUDE_KEY_TEST        1814
#define IDC_CLAUDE_KEY_REMOVE      1815

#define IDD_RENAME                 138
#define IDC_RENAME_LABEL           1821
#define IDC_RENAME_NAME            1822
#define IDC_RENAME_PLACES          1823
#define IDC_RENAME_NOTE            1824
#define IDC_RENAME_ASK             1825

#define IDD_CLAUDE                 139
#define IDC_CLAUDE_LABEL           1831
#define IDC_CLAUDE_INPUT           1832
#define IDC_CLAUDE_STATE           1833
#define IDC_CLAUDE_PREVIEW         1834
#define IDC_CLAUDE_ASK             1835

#define IDD_PLATFORM               140
#define IDC_PLATFORM_LIST          1841
#define IDC_PLATFORM_ACTIVE        1842

#define IDD_OPTION_SET             141
#define IDC_OPTION_SET_FILE        1851
#define IDC_OPTION_SET_BROWSE      1852
#define IDC_OPTION_SET_REFERENCE   1853
#define IDC_OPTION_SET_REPLACE     1854
#define IDC_OPTION_SET_KEEP        1855
#define IDC_OPTION_SET_NOTE        1856

#define IDD_UNITS                  134
#define IDC_UNITS_NAME             1701
#define IDC_UNITS_LIST             1702
#define IDC_UNITS_GROUP            1703
#define IDC_UNITS_GROUP_TEXT       1704

#define IDD_SYMBOLS                135
#define IDC_SYMBOLS_NAME           1801
#define IDC_SYMBOLS_LIST           1802
#define IDC_SYMBOLS_PROJECTS       1803
#define IDC_SYMBOLS_FUZZY          1804
#define IDC_SYMBOLS_CLASSES        1805
#define IDC_SYMBOLS_REFERENCES     1806

#define IDM_FILE_OPEN         40001
#define IDM_FILE_RELOAD       40002
#define IDM_FILE_CLOSE        40003
#define IDM_FILE_EXIT         40004
#define IDM_FILE_ADD          40005
#define IDM_FILE_SETTINGS     40006
#define IDM_FILE_SAVE         40007
#define IDM_FILE_NEW_PROJECT  40008
#define IDM_EDIT_COPY_VALUE   40021
#define IDM_EDIT_COPY_JSON    40022
#define IDM_EDIT_FIND         40023
#define IDM_EDIT_FIND_NEXT    40024
#define IDM_EDIT_FIND_PREVIOUS 40025
#define IDM_EDIT_FIND_IN_FILES 40026
#define IDM_EDIT_COMMENT_LINES 41501
#define IDM_EDIT_COMMENT_BLOCK 41502
#define IDM_EDIT_UNCOMMENT_BLOCK 41503
#define IDM_EDIT_UNDO         40027
#define IDM_EDIT_REDO         40028
#define IDM_EDIT_SAVE_SEARCH  40029
#define IDM_SEARCH_UNITS      40030

// Edit, for the form designer: consecutive, in the order of FormDesigner::Command
#define IDM_FORM_ALIGN_GRID     41001
#define IDM_FORM_FRONT          41002
#define IDM_FORM_BACK           41003
#define IDM_FORM_ALIGN          41004
#define IDM_FORM_SIZE           41005
#define IDM_FORM_SCALE          41006
#define IDM_FORM_TAB_ORDER      41007
#define IDM_FORM_CREATION_ORDER 41008
#define IDM_FORM_FLIP_ALL       41009
#define IDM_FORM_FLIP_SELECTED  41010
#define IDM_FORM_LOCK           41011
#define IDM_FORM_HIDE           41012
#define IDM_PROJECT_ADD_FILES 40061
#define IDM_PROJECT_REMOVE    40062
#define IDM_PROPERTY_ADD      40063
#define IDM_PROPERTY_REMOVE   40064
#define IDM_PROJECT_CLONE     40065
#define IDM_FOLDER_RENAME     40066
#define IDM_GENERATE_SOLUTION 40067
#define IDM_GENERATE_PROJECT  40068
#define IDM_PROJECT_ACTIVATE  41101
#define IDM_BUILD_SOONER      41102
#define IDM_BUILD_LATER       41103
#define IDM_BUILD_ORDER       41104
#define IDM_SHOW_IN_EXPLORER  41105
#define IDM_COPY_NAME         41106
#define IDM_COPY_RELATIVE     41107
#define IDM_COPY_FULL         41108
#define IDM_REFERENCE_ADD     41109
#define IDM_RUNTIME_PACKAGES  41110
#define IDM_CONFIGURATION_NEW 41111
#define IDM_OPTION_SET_NEW    41112
#define IDM_OPTION_SET_APPLY  41113
#define IDM_PLATFORM_ADD      41114
#define IDM_PLATFORM_DELETE   41115
#define IDM_PROJECT_OPTIONS   41201
#define IDM_PROJECT_RUN       41202
#define IDM_BUILD_GROUP       41203
#define IDM_BUILD_PROJECT     41204
#define IDM_BUILD_STOP        41205
#define IDM_VIEW_OUTPUT       41206
#define IDM_REBUILD_GROUP     41207
#define IDM_REBUILD_PROJECT   41208
#define IDM_CLEAN_GROUP       41209
#define IDM_CLEAN_PROJECT     41210
#define IDM_OUTPUT_COLORS     41211
#define IDM_VIEW_MONITOR      41212
#define IDM_PROJECT_START     41213
#define IDM_LIST_PROJECT      41214 // the lists in the toolbar
#define IDM_LIST_CONFIGURATION 41215
#define IDM_LIST_PLATFORM     41216
#define IDM_LIST_START        41217
#define IDM_TOOLBAR_BUTTONS   41218 // in the toolbar only
#define IDM_PROGRAMS_END      41219
#define IDM_TOOLBAR_FIRST     41221 // shows or hides a toolbar, in the order of MainWindowToolbar.cpp
#define IDM_TOOLBAR_LAST      41227
#define IDM_TOOLBAR_ALL       41228
#define IDM_TOOLBAR_RESET     41229
#define IDM_SETTINGS_BACKUP   41230
#define IDM_SETTINGS_COMPARE  41231
#define IDM_SETTINGS_BACKUP_FOLDER 41232
#define IDM_GO_TO_SYMBOL      41601
#define IDM_GO_TO_OTHER_FILE  41602
#define IDM_GO_TO_FORM        41620
#define IDM_FIND_SYMBOL       41603
#define IDM_LIST_SYMBOLS      41604
#define IDM_FIND_REFERENCES   41605
#define IDM_VIEW_REFERENCES   41606
#define IDM_REFERENCE_NEXT    41607
#define IDM_REFERENCE_PREVIOUS 41608
#define IDM_EDIT_SUGGEST      41610 // the keys of this and the next one are in FileViewCompletion.cpp
#define IDM_EDIT_PARAMETERS   41611
#define IDM_DOCUMENT_CLOSE    41301
#define IDM_DOCUMENT_CLOSE_OTHERS 41302
#define IDM_DOCUMENT_CLOSE_ALL 41303
#define IDM_DOCUMENT_NEXT     41304
#define IDM_DOCUMENT_PREVIOUS 41305
#define IDM_DOCUMENT_KEEP     41306
#define IDM_DOCUMENT_COPY_PATH 41307 // this and the next one only in the context menu of a document
#define IDM_DOCUMENT_SHOW_FOLDER 41308
#define IDM_PANE_NEXT         41309
#define IDM_PANE_PREVIOUS     41310
#define IDM_VIEW_WORKING_FILES 41311
#define IDM_VIEW_RIGHT        41312
#define IDM_RIGHT_WORKING_FILES 41313
#define IDM_RIGHT_FILESYSTEM  41314
#define IDM_RIGHT_SEARCHES    41315
#define IDM_RIGHT_PROPERTIES  41316
#define IDM_VIEW_LEFT         41317
#define IDM_VIEW_BOTTOM       41318
#define IDM_VIEW_CHANGES      41319
#define IDM_RIGHT_CHANGES     41320
#define IDM_VIEW_CHAT         41321
#define IDM_RIGHT_CHAT        41322
#define IDM_VIEW_OUTLINE      41326
#define IDM_RIGHT_OUTLINE     41327
#define IDM_CHAT_SELECTION    41323 // this and the next two put code into the message for Claude
#define IDM_CHAT_FUNCTION     41324
#define IDM_CHAT_FILE         41325
#define IDM_DEBUG_START       41901 // the debugger, see MainWindowDebug.cpp
#define IDM_DEBUG_CONTINUE    41902
#define IDM_DEBUG_PAUSE       41903
#define IDM_DEBUG_STOP        41904
#define IDM_DEBUG_OVER        41905
#define IDM_DEBUG_INTO        41906
#define IDM_DEBUG_OUT         41907
#define IDM_DEBUG_RUN_TO      41908
#define IDM_DEBUG_BREAKPOINT  41909
#define IDM_DEBUG_REMOVE_ALL  41910
#define IDM_DEBUG_WATCH       41911
#define IDM_DEBUG_EXCEPTIONS  41912
#define IDM_VIEW_DEBUG        41913
#define IDM_DEBUG_EXTERNAL    41914
#define IDM_VIEW_STACKS       41915
#define IDM_CLAUDE_KEY        41801
#define IDM_CLAUDE_MODEL_FIRST 41802 // consecutive in the order of claude::kModels
#define IDM_CLAUDE_MODEL_LAST 41804
#define IDM_REFACTOR_RENAME   41805 // this and the next ones change the code at the caret, see MainWindow::ChangeCode()
#define IDM_REFACTOR_SIGNATURE 41806
#define IDM_REFACTOR_EXTRACT  41807
#define IDM_DOCUMENT_SYMBOL   41808
#define IDM_DOCUMENT_FILE     41809
#define IDM_DOCUMENT_CODE     41810
#define IDM_SVN_REFRESH       41701 // this and the next ones up to IDM_SVN_CLEANUP are for the working copy
#define IDM_SVN_COMMIT        41702
#define IDM_SVN_UPDATE        41703
#define IDM_SVN_CHECK         41704
#define IDM_SVN_BROWSE        41705
#define IDM_SVN_CLEANUP       41706
#define IDM_SVN_ITEM_COMMIT   41711 // the others are for what is selected
#define IDM_SVN_ITEM_UPDATE   41712
#define IDM_SVN_ITEM_DIFF     41713
#define IDM_SVN_ITEM_LOG      41714
#define IDM_SVN_ITEM_BLAME    41715
#define IDM_SVN_ITEM_ADD      41716
#define IDM_SVN_ITEM_RESOLVE  41717
#define IDM_SVN_ITEM_REVERT   41718
#define IDM_SVN_ITEM_DELETE   41719
#define IDM_SVN_IGNORE_NAME   41720 // the last two are for the folders below as well
#define IDM_SVN_IGNORE_TYPE   41721
#define IDM_SVN_IGNORE_NAMES  41722
#define IDM_SVN_IGNORE_TYPES  41723
#define IDM_SVN_UNVERSIONED   41731 // these are options
#define IDM_SVN_IGNORED       41732
#define IDM_SVN_ROOT          41733
#define IDM_CHANGE_NEXT       41734
#define IDM_SVN_ITEM_EXPLORE  41741 // these are for what is selected, too, mostly for folders
#define IDM_SVN_ITEM_BROWSE   41742
#define IDM_SVN_CONFIGURATOR  41743
#define IDM_SVN_ITEM_BRANCH   41744
#define IDM_SVN_ITEM_SWITCH   41745
#define IDM_SVN_ITEM_MERGE    41746
#define IDM_SVN_REVERT_PROPS  41747
#define IDM_SVN_ITEM_REVISION 41748
#define IDM_SVN_ITEM_PROPS    41749
#define IDM_CHANGE_PREVIOUS   41735
#define IDM_NEW_FORM          40071
#define IDM_NEW_FRAME         40072
#define IDM_NEW_DATA_MODULE   40073
#define IDM_NEW_UNIT          40074
#define IDM_NEW_OTHER         40075
#define IDM_NEW_FOLDER        40076
#define IDM_HELP_UPDATES      40081
#define IDM_HELP_UPDATES_AUTO 40082
#define IDM_HELP_ABOUT        40083
#define IDM_HELP_TOPIC        40089
#define IDM_SORT_BUILD_ORDER  40084 // consecutive for CheckMenuRadioItem
#define IDM_SORT_NAME         40085
#define IDM_VIEW_EXPAND_ALL   40011
#define IDM_VIEW_COLLAPSE_ALL 40012
#define IDM_VIEW_PROPERTIES   40013
#define IDM_VIEW_WORD_WRAP    40014
#define IDM_VIEW_MINIMAP      40015
#define IDM_VIEW_PROJECTS     40086
#define IDM_VIEW_FILESYSTEM   40087
#define IDM_VIEW_SEARCHES     40088
#define IDM_VIEW_DESIGNER     40018
#define IDM_VIEW_FORM_GRID    40019
#define IDM_VIEW_FORM_GUIDES  40020
#define IDM_VIEW_SUGGESTIONS  41612
#define IDM_VIEW_QUICK_INFO   41613
#define IDM_VIEW_CLOSE_BRACKETS 41630
#define IDM_CLAUDE_CONTINUE   41614 // its key is in FileViewCompletion.cpp
#define IDM_CLAUDE_CONTINUE_AUTO 41615
#define IDM_CLAUDE_EDIT       41616 // likewise
#define IDM_CLAUDE_EDIT_AUTO  41617

#define IDM_VIEW_BACK         40091
#define IDM_VIEW_FORWARD      40092
#define IDM_VIEW_HISTORY      40093

// View > History Length, consecutive in the order of kHistoryLengths
#define IDM_HISTORY_LENGTH_FIRST 40094
#define IDM_HISTORY_LENGTH_LAST  40098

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

// Project > Move to Folder: out of all folders, then one for each folder
#define IDM_MOVE_OUT          40200
#define IDM_MOVE_FIRST        40201
#define IDM_MOVE_LAST         40999

// Tools: one for each tool, from the first one on
#define IDM_LEVEL_ACTIVATE      42200 // only in the context menu of the project tree
#define IDM_CONFIGURATION_FIRST 42201
#define IDM_PLATFORM_FIRST      42301
#define IDM_PLATFORM_LAST       42399
#define IDM_TOOLS_CONFIGURE   42000
#define IDM_TOOL_FIRST        42001
