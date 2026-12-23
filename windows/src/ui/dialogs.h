// About (the page shared by all of the author's apps, opened in the browser) and Keyboard
// Shortcuts, shown with the Windows task dialog (Vista and later).
#pragma once

#include <windows.h>

namespace ds {

// Writes the About page to the data folder and opens it in the default browser. When that
// isn't possible, a short dialog with the version is shown instead.
void showAbout(HWND owner);
void showShortcutsDialog(HWND owner);

}  // namespace ds
