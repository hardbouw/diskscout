// Resource IDs, shared by DiskScout.rc and the C++ sources.
#pragma once

#define DS_VERSION_MAJOR 0
#define DS_VERSION_MINOR 1
#define DS_VERSION_PATCH 0
#define DS_VERSION_STRING "0.1.0"
#ifndef RC_INVOKED
#define DS_WIDEN_(text) L##text
#define DS_WIDEN(text) DS_WIDEN_(text)
#define DS_VERSION_STRING_W DS_WIDEN(DS_VERSION_STRING)
#endif

#define IDI_APP 1
#define IDR_MAINMENU 100
#define IDR_ACCELERATORS 101
#define IDR_ABOUT_PAGE 102

// File
#define IDM_OPEN 1001
#define IDM_SHOW_IN_EXPLORER 1002
#define IDM_COPY_PATH 1003
#define IDM_EXIT 1004

// Go
#define IDM_BACK 1101
#define IDM_FORWARD 1102
#define IDM_ENCLOSING_FOLDER 1103
#define IDM_HOME 1104
#define IDM_CHOOSE_FOLDER 1105
#define IDM_TYPE_PATH 1106
#define IDM_REFRESH 1107

// Sizes
#define IDM_CALCULATE 1201
#define IDM_RECALCULATE_ALL 1202
#define IDM_AUTO_CALCULATE 1203
#define IDM_DEPTH_1 1211
#define IDM_DEPTH_2 1212
#define IDM_DEPTH_3 1213
#define IDM_DEPTH_4 1214
#define IDM_DEPTH_5 1215
#define IDM_DEPTH_6 1216
#define IDM_FORGET_SIZES 1220

// Help
#define IDM_SHORTCUTS 1301
#define IDM_ABOUT 1302

// Context menu and other commands without a menu-bar item
#define IDM_CALCULATE_ITEM 1401
#define IDM_SELECT_ALL 1402
#define IDM_COPY_PATH_IN_LIST 1403

// Go menu: one item per drive
#define IDM_DRIVE_FIRST 1500
#define IDM_DRIVE_LAST 1531

// Controls
#define IDC_NAV_TOOLBAR 2001
#define IDC_PATH_BAR 2002
#define IDC_CALCULATE_BUTTON 2003
#define IDC_AUTO_CHECK 2004
#define IDC_AUTO_LABEL 2005
#define IDC_DEPTH_LABEL 2006
#define IDC_DEPTH_COMBO 2007
#define IDC_SIDEBAR_TREE 2008
#define IDC_VOLUME_BAR 2009
#define IDC_VOLUME_LABEL 2010
#define IDC_FILE_LIST 2011
#define IDC_INFO_BAR 2012
