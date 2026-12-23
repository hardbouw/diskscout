// The choices the app remembers, in %LOCALAPPDATA%\DiskScout\settings.json.
#pragma once

#include <string>

#include "core/scan.h"

namespace ds {

enum class SortColumn { Name = 0, Size = 1, Percent = 2, Modified = 3 };

struct Settings {
    bool autoCalculate = true;
    int depth = kDefaultDepth;
    std::wstring lastPath;
    SortColumn sortColumn = SortColumn::Size;
    bool sortAscending = false;
    int sidebarWidth = 220;  // at 96 DPI

    // Window placement (normal position, in screen pixels), when remembered.
    bool hasWindow = false;
    int windowLeft = 0, windowTop = 0, windowWidth = 0, windowHeight = 0;
    bool maximized = false;

    static std::wstring defaultFile();
    // Missing or wrong values fall back to the defaults one by one.
    static Settings loadFrom(const std::wstring& file);
    static Settings fromText(const std::string& text);
    std::string toText() const;
    bool saveTo(const std::wstring& file) const;

    bool operator==(const Settings& other) const;
};

}  // namespace ds
