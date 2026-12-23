#include "core/settings.h"

#include "core/fileio.h"
#include "core/json.h"
#include "core/paths.h"

namespace ds {
namespace {

bool readInt(const JsonValue& root, const wchar_t* key, int minimum, int maximum, int& out) {
    const JsonValue* value = root.get(key);
    if (!value || !value->isNumber() || !value->integral) return false;
    if (value->integer < minimum || value->integer > maximum) return false;
    out = static_cast<int>(value->integer);
    return true;
}

bool readBool(const JsonValue& root, const wchar_t* key, bool& out) {
    const JsonValue* value = root.get(key);
    if (!value || value->type != JsonValue::Type::Bool) return false;
    out = value->boolean;
    return true;
}

void appendKey(std::string& out, const wchar_t* key) {
    if (out.size() > 1) out.push_back(',');
    appendJsonString(out, key);
    out.push_back(':');
}

}  // namespace

std::wstring Settings::defaultFile() { return joinPath(dataFolder(), L"settings.json"); }

Settings Settings::loadFrom(const std::wstring& file) {
    std::string text;
    if (!readFile(file, text)) return Settings{};
    return fromText(text);
}

Settings Settings::fromText(const std::string& text) {
    Settings settings;
    JsonValue root;
    if (!parseJson(text, root) || root.type != JsonValue::Type::Object) return settings;
    readBool(root, L"autoCalculate", settings.autoCalculate);
    readInt(root, L"depth", 1, kMaxDepth, settings.depth);
    if (const JsonValue* last = root.get(L"lastPath")) {
        if (last->type == JsonValue::Type::String) settings.lastPath = last->string;
    }
    int sort = static_cast<int>(settings.sortColumn);
    if (readInt(root, L"sortColumn", 0, 3, sort)) settings.sortColumn = static_cast<SortColumn>(sort);
    readBool(root, L"sortAscending", settings.sortAscending);
    readInt(root, L"sidebarWidth", 120, 600, settings.sidebarWidth);
    if (const JsonValue* window = root.get(L"window")) {
        int left, top, width, height;
        if (window->type == JsonValue::Type::Object && readInt(*window, L"left", -100000, 100000, left) &&
            readInt(*window, L"top", -100000, 100000, top) && readInt(*window, L"width", 100, 100000, width) &&
            readInt(*window, L"height", 100, 100000, height)) {
            settings.hasWindow = true;
            settings.windowLeft = left;
            settings.windowTop = top;
            settings.windowWidth = width;
            settings.windowHeight = height;
            readBool(*window, L"maximized", settings.maximized);
        }
    }
    return settings;
}

std::string Settings::toText() const {
    std::string out = "{";
    appendKey(out, L"autoCalculate");
    out += autoCalculate ? "true" : "false";
    appendKey(out, L"depth");
    appendJsonNumber(out, static_cast<int64_t>(depth));
    appendKey(out, L"lastPath");
    if (lastPath.empty()) out += "null";
    else appendJsonString(out, lastPath);
    appendKey(out, L"sortColumn");
    appendJsonNumber(out, static_cast<int64_t>(sortColumn));
    appendKey(out, L"sortAscending");
    out += sortAscending ? "true" : "false";
    appendKey(out, L"sidebarWidth");
    appendJsonNumber(out, static_cast<int64_t>(sidebarWidth));
    if (hasWindow) {
        appendKey(out, L"window");
        std::string window = "{";
        appendKey(window, L"left");
        appendJsonNumber(window, static_cast<int64_t>(windowLeft));
        appendKey(window, L"top");
        appendJsonNumber(window, static_cast<int64_t>(windowTop));
        appendKey(window, L"width");
        appendJsonNumber(window, static_cast<int64_t>(windowWidth));
        appendKey(window, L"height");
        appendJsonNumber(window, static_cast<int64_t>(windowHeight));
        appendKey(window, L"maximized");
        window += maximized ? "true" : "false";
        window.push_back('}');
        out += window;
    }
    out.push_back('}');
    return out;
}

bool Settings::saveTo(const std::wstring& file) const {
    std::wstring folder = directoryName(file);
    if (!folder.empty()) CreateDirectoryW(extendedPath(folder).c_str(), nullptr);
    return writeFileAtomically(file, toText());
}

bool Settings::operator==(const Settings& o) const {
    return autoCalculate == o.autoCalculate && depth == o.depth && lastPath == o.lastPath &&
           sortColumn == o.sortColumn && sortAscending == o.sortAscending && sidebarWidth == o.sidebarWidth &&
           hasWindow == o.hasWindow && windowLeft == o.windowLeft && windowTop == o.windowTop &&
           windowWidth == o.windowWidth && windowHeight == o.windowHeight && maximized == o.maximized;
}

}  // namespace ds
