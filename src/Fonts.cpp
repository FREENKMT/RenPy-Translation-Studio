#include "Fonts.hpp"
#include <algorithm>
#include <cctype>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <limits>
#include <unordered_set>
#include <chrono>
#include <fstream>
#ifdef STUDIO_HAS_FREETYPE
#include <ft2build.h>
#include FT_FREETYPE_H
#endif

namespace studio {
namespace {
[[noreturn]] void fail(const std::string& s) {
    throw std::runtime_error(s);
}
bool space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
std::string_view trim(std::string_view s) {
    while (!s.empty() && space(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && space(s.back()))
        s.remove_suffix(1);
    return s;
}
std::string lower(std::string s) {
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool identifier(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}
bool guiName(std::string_view s) {
    return s.starts_with("gui.") && identifier(s.substr(4));
}
bool roleName(std::string_view s) {
    if (!guiName(s))
        return false;
    auto low = lower(std::string(s));
    return low.find("font") != std::string::npos;
}
bool fontExtension(const fs::path& p) {
    auto ext = lower(displayPath(p.extension()));
    return ext == ".ttf" || ext == ".otf" || ext == ".ttc" || ext == ".otc";
}
bool resourcePath(std::string_view s) {
    if (s.empty() || s.front() == '/' || s.find('\\') != s.npos || s.find(':') != s.npos ||
        s.find('"') != s.npos || s.find('\'') != s.npos)
        return false;
    for (unsigned char c : s)
        if (c < 32 || c == 127)
            return false;
    auto p = fromUtf8(s);
    if (p.is_absolute() || p.has_root_name())
        return false;
    for (const auto& c : p)
        if (c == "." || c == ".." || c.empty())
            return false;
    return fontExtension(p);
}
bool safeUnder(const fs::path& p, const fs::path& game) {
    auto relative = p.lexically_relative(game);
    if (relative.empty() || relative.is_absolute())
        return false;
    auto current = game;
    if (fs::is_symlink(game))
        return false;
    for (const auto& c : relative) {
        if (c == ".." || c == ".")
            return false;
        current /= c;
        if (fs::is_symlink(current))
            return false;
    }
    return true;
}
bool hasExactCase(const fs::path& p, const fs::path& game) {
    auto rel = p.lexically_relative(game);
    if (rel.empty())
        return false;
    auto current = game;
    for (const auto& c : rel) {
        if (!fs::is_directory(current))
            return false;
        bool found = false;
        for (const auto& e : fs::directory_iterator(current, fs::directory_options::skip_permission_denied))
            if (displayPath(e.path().filename()) == displayPath(c)) {
                found = true;
                break;
            }
        if (!found)
            return false;
        current /= c;
    }
    return true;
}
std::optional<fs::path> findCaseVariant(const fs::path& wanted, const fs::path& game) {
    auto relative = wanted.lexically_relative(game);
    if (relative.empty() || relative.is_absolute())
        return {};
    auto current = game;
    bool changed = false;
    for (const auto& c : relative) {
        if (!fs::is_directory(current) || fs::is_symlink(current))
            return {};
        std::optional<fs::path> exact;
        std::vector<fs::path> alternatives;
        auto name = displayPath(c), fold = lower(name);
        for (const auto& entry :
             fs::directory_iterator(current, fs::directory_options::skip_permission_denied)) {
            auto actual = displayPath(entry.path().filename());
            if (actual == name)
                exact = entry.path();
            else if (lower(actual) == fold)
                alternatives.push_back(entry.path());
        }
        if (exact)
            current = *exact;
        else if (alternatives.size() == 1) {
            current = alternatives.front();
            changed = true;
        } else
            return {};
        if (fs::is_symlink(current))
            return {};
    }
    if (changed && fs::is_regular_file(current))
        return current;
    return {};
}
struct Line {
    std::string_view value;
    std::size_t offset{}, num{};
};
std::vector<Line> lines(std::string_view text) {
    std::vector<Line> r;
    std::size_t start = 0, n = 1;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == text.npos)
            end = text.size();
        auto v = text.substr(start, end - start);
        if (v.ends_with('\r'))
            v.remove_suffix(1);
        auto off = start;
        if (!start && v.starts_with("\xEF\xBB\xBF")) {
            v.remove_prefix(3);
            off += 3;
        }
        r.push_back({v, off, n++});
        start = end + 1;
    }
    return r;
}
// Finds comments outside simple quoted strings; doesn't execute Python.
std::string_view uncomment(std::string_view s) {
    char q = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        char ch = s[i];
        if (q) {
            if (ch == '\\') {
                ++i;
                continue;
            }
            if (ch == q)
                q = 0;
        } else if (ch == '"' || ch == '\'')
            q = ch;
        else if (ch == '#')
            return s.substr(0, i);
    }
    return s;
}
void parseLine(FontCatalog& c,
               const std::string& file,
               Line l,
               std::string role,
               std::string_view expr,
               bool inherited) {
    expr = trim(uncomment(expr));
    if (expr.empty())
        return;
    FontBinding b{};
    b.file = file;
    b.role = std::move(role);
    b.expression = std::string(expr);
    b.inherited = inherited;
    b.line = l.num;
    if (expr.size() >= 2 && (expr.front() == '"' || expr.front() == '\'') && expr.back() == expr.front() &&
        resourcePath(expr.substr(1, expr.size() - 2))) {
        b.kind = "literal";
        b.value = std::string(expr.substr(1, expr.size() - 2));
        b.quote = expr.front();
        b.begin = l.offset + static_cast<std::size_t>(expr.data() - l.value.data());
        b.end = b.begin + expr.size();
    } else if (guiName(expr)) {
        b.kind = "alias";
        b.value = std::string(expr);
    } else {
        b.kind = "dynamic";
        b.value = std::string(expr);
    }
    c.bindings.push_back(std::move(b));
}
void parseScript(FontCatalog& c, const std::string& file, const std::string& text, bool base) {
    std::string mode, style;
    for (auto l : lines(text)) {
        auto v = l.value, t = trim(uncomment(v));
        if (t.empty())
            continue;
        if (base) {
            if (!v.starts_with("define gui."))
                continue;
            auto eq = v.find('=');
            if (eq == v.npos)
                continue;
            auto role = trim(v.substr(7, eq - 7));
            if (roleName(role))
                parseLine(c, file, l, std::string(role), v.substr(eq + 1), true);
            continue;
        }
        if (!space(v.front())) {
            mode.clear();
            style.clear();
            auto head = "translate " + c.language + " ";
            if (t.starts_with(head) && t.ends_with(':')) {
                auto clause = trim(t.substr(head.size(), t.size() - head.size() - 1));
                if (clause == "python")
                    mode = "gui";
                else if (clause.starts_with("style ")) {
                    auto name = trim(clause.substr(6));
                    if (identifier(name)) {
                        mode = "style";
                        style = std::string(name);
                    }
                }
            }
            continue;
        }
        if (mode.empty())
            continue;
        // Only direct, non-nested statements (usual Ren'Py 4-space indentation).
        auto offset = static_cast<std::size_t>(trim(v).data() - v.data());
        if (offset != 4 && !(offset == 1 && v.front() == '\t'))
            continue;
        if (mode == "gui") {
            auto eq = v.find('=');
            if (eq == v.npos)
                continue;
            auto role = trim(v.substr(0, eq));
            if (roleName(role))
                parseLine(c, file, l, std::string(role), v.substr(eq + 1), false);
        } else if (mode == "style" && (t.starts_with("font ") || t.starts_with("font\t"))) {
            auto pos = v.find("font");
            parseLine(c, file, l, "style." + style + ".font", v.substr(pos + 4), false);
        }
    }
}
const FontBinding* uniqueRole(const FontCatalog& c, std::string_view role) {
    const FontBinding* found = nullptr;
    bool localized = false;
    for (auto& b : c.bindings)
        if (b.role == role) {
            if (found) {
                if (localized && !b.inherited)
                    return nullptr;
                if (localized && b.inherited)
                    continue;
                if (!localized && b.inherited)
                    return nullptr;
            }
            found = &b;
            localized = !b.inherited;
        }
    return found;
}
FontAsset resolveRec(const FontCatalog& c, const FontBinding& b, std::set<std::string>& seen) {
    if (!seen.insert(b.role).second)
        return {{}, b.expression, "cyclic alias"};
    if (b.kind == "literal")
        return resolveFontResource(c.game, c.language, b.value);
    if (b.kind == "alias") {
        auto* next = uniqueRole(c, b.value);
        if (!next)
            return {{}, b.value, "unresolved / ambiguous alias"};
        return resolveRec(c, *next, seen);
    }
    return {{}, b.expression, "dynamic expression"};
}
std::vector<std::uint32_t> decode(std::string_view s) {
    std::vector<std::uint32_t> chars;
    for (std::size_t i = 0; i < s.size();) {
        auto c = static_cast<unsigned char>(s[i++]);
        if (c < 128) {
            chars.push_back(c);
            continue;
        }
        unsigned cp{};
        int n{};
        unsigned min{};
        if (c >= 0xc2 && c <= 0xdf) {
            cp = c & 31;
            n = 1;
            min = 0x80;
        } else if (c >= 0xe0 && c <= 0xef) {
            cp = c & 15;
            n = 2;
            min = 0x800;
        } else if (c >= 0xf0 && c <= 0xf4) {
            cp = c & 7;
            n = 3;
            min = 0x10000;
        } else
            continue;
        bool ok = true;
        while (n--) {
            if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xc0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (static_cast<unsigned char>(s[i++]) & 63);
        }
        if (ok && cp >= min && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff))
            chars.push_back(cp);
    }
    return chars;
}
bool visible(std::uint32_t cp) {
    if (cp < 0x20 || (cp >= 0x7f && cp <= 0x9f) || cp == 0x00ad || cp == 0xfeff)
        return false;
    if ((cp >= 0x200b && cp <= 0x200f) || (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2060 && cp <= 0x206f) ||
        (cp >= 0xfe00 && cp <= 0xfe0f) || (cp >= 0xe0100 && cp <= 0xe01ef))
        return false;
    return true;
}
std::string cleanText(std::string_view s) {
    std::string out;
    for (std::size_t i = 0; i < s.size();) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char ch = s[i + 1];
            if (ch == 'n' || ch == 't' || ch == 'r') {
                i += 2;
                continue;
            }
            if (ch == '\\' || ch == '"' || ch == '\'') {
                out += ch;
                i += 2;
                continue;
            }
        }
        if (s[i] == '[' || s[i] == '{') {
            char ch = s[i], end = ch == '[' ? ']' : '}';
            if (i + 1 < s.size() && s[i + 1] == ch) {
                out += ch;
                i += 2;
                continue;
            }
            auto tail = s.find(end, i + 1);
            if (tail != s.npos) {
                i = tail + 1;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}
void addUsage(GlyphUsage& out, std::string_view s) {
    for (auto cp : decode(s))
        if (visible(cp))
            ++out[cp];
}
std::string stamp() {
    return std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
}
}

std::string FontBinding::key() const {
    return file + "\n" + role + "\n" + std::to_string(line);
}
FontCatalog scanFonts(const fs::path& game, const std::string& lang) {
    if (!validLanguage(lang))
        fail("Invalid language ID.");
    FontCatalog c{};
    c.game = game;
    c.language = lang;
    auto dir = game / "tl" / fromUtf8(lang);
    if (!fs::is_directory(dir) || !safeUnder(dir, game))
        fail("No safe translation directory.");
    for (const auto& entry :
         fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied)) {
        auto p = entry.path();
        if (p.extension() != ".rpy" || !entry.is_regular_file() || !safeUnder(p, game))
            continue;
        auto text = readFile(p), file = displayPath(p.lexically_relative(game));
        // Avoid processing dialogue-only translation scripts.
        if (text.find("translate " + lang + " python") == text.npos &&
            text.find("translate " + lang + " style ") == text.npos)
            continue;
        auto n = c.bindings.size();
        parseScript(c, file, text, false);
        if (c.bindings.size() != n)
            c.files.emplace(file, std::move(text));
    }
    // Base UI defaults are read-only and assist alias resolution.
    auto base = game / "gui.rpy";
    if (fs::is_regular_file(base) && safeUnder(base, game)) {
        auto text = readFile(base);
        parseScript(c, "gui.rpy", text, true);
    }
    std::ranges::sort(c.bindings, [](auto& a, auto& b) {
        if (a.inherited != b.inherited)
            return !a.inherited;
        return a.file != b.file ? a.file < b.file : a.line < b.line;
    });
    for (auto& b : c.bindings)
        if (!b.inherited && !uniqueRole(c, b.role))
            c.notes.push_back("Ambiguous role: " + b.role + "; not automatically edited.");
    return c;
}
FontAsset resolveFontResource(const fs::path& game, const std::string& lang, std::string_view resource) {
    if (!validLanguage(lang) || !resourcePath(resource))
        return {{}, std::string(resource), "invalid path"};
    auto relative = fromUtf8(resource);
    auto local = game / "tl" / fromUtf8(lang) / relative, shared = game / relative;
    for (auto& p : {local, shared}) {
        if (!safeUnder(p, game))
            return {{}, std::string(resource), "unsafe / symlink path"};
        if (fs::is_regular_file(p)) {
            if (!hasExactCase(p, game))
                return {p, std::string(resource), "case mismatch"};
            return {p, std::string(resource), "found"};
        }
    }
    for (auto& p : {local, shared})
        if (auto variant = findCaseVariant(p, game))
            return {*variant, std::string(resource), "case mismatch"};
    return {{}, std::string(resource), "not found (loose files)"};
}
FontAsset resolveFont(const FontCatalog& c, const FontBinding& b) {
    std::set<std::string> seen;
    if (!b.inherited && !uniqueRole(c, b.role))
        return {{}, b.expression, "ambiguous role"};
    return resolveRec(c, b, seen);
}
std::vector<std::string> listFontAssets(const fs::path& game) {
    std::vector<std::string> r;
    for (const auto& e :
         fs::recursive_directory_iterator(game, fs::directory_options::skip_permission_denied)) {
        if (e.is_regular_file() && fontExtension(e.path()) && safeUnder(e.path(), game)) {
            auto s = displayPath(e.path().lexically_relative(game));
            if (resourcePath(s))
                r.push_back(std::move(s));
        }
    }
    std::ranges::sort(r);
    return r;
}
std::vector<FontChange> copyFontSettings(const FontCatalog& from, const FontCatalog& to) {
    if (from.game != to.game)
        fail("Choose languages from the same project.");
    std::vector<FontChange> changes;
    for (auto& b : to.bindings)
        if (!b.inherited && b.kind == "literal" && uniqueRole(to, b.role)) {
            auto* src = uniqueRole(from, b.role);
            if (!src)
                continue;
            auto asset = resolveFont(from, *src);
            if (!asset.available())
                continue;
            auto res = displayPath(asset.file.lexically_relative(from.game));
            auto target = resolveFontResource(to.game, to.language, res);
            if (target.available() && target.file == asset.file && res != b.value)
                changes.push_back({b.key(), res});
        }
    return changes;
}
FontResult saveFontChanges(const FontCatalog& c, const std::vector<FontChange>& changes, bool apply) {
    std::map<std::string, const FontBinding*> byKey;
    for (auto& b : c.bindings)
        byKey.emplace(b.key(), &b);
    std::set<std::string> seen;
    std::set<fs::path> validatedFonts;
    std::map<std::string, std::vector<std::pair<const FontBinding*, std::string>>> groups;
    for (auto& ch : changes) {
        if (!seen.insert(ch.key).second)
            fail("Duplicate font change.");
        auto it = byKey.find(ch.key);
        if (it == byKey.end())
            fail("Font definition no longer exists.");
        auto& b = *it->second;
        if (b.inherited || b.kind != "literal" || !uniqueRole(c, b.role))
            fail(
                "Only unambiguous local literal assignments can be edited. Edit the referenced role instead.");
        auto asset = resolveFontResource(c.game, c.language, ch.resource);
        if (!asset.available())
            fail("Font asset unavailable: " + ch.resource + " (" + asset.status + ")");
        if (validatedFonts.insert(asset.file).second)
            (void)checkFontCoverage(asset.file, {});
        if (ch.resource != b.value)
            groups[b.file].emplace_back(&b, ch.resource);
    }
    FontResult r{};
    std::map<std::string, std::string> prepared;
    std::vector<fs::path> paths;
    for (auto& [file, items] : groups) {
        auto p = c.game / fromUtf8(file);
        if (!safeUnder(p, c.game) || !fs::is_regular_file(p) || readFile(p) != c.files.at(file))
            fail(file + " changed on disk; reload.");
        auto text = c.files.at(file);
        std::size_t previous = text.size();
        std::ranges::sort(items, [](auto& a, auto& b) {
            return a.first->begin > b.first->begin;
        });
        for (auto& [b, value] : items) {
            if (b->end > previous || b->begin > b->end ||
                text.substr(b->begin, b->end - b->begin) != b->expression)
                fail("Stale font range.");
            text.replace(b->begin, b->end - b->begin, std::string(1, b->quote) + value + b->quote);
            previous = b->begin;
            ++r.bindings;
        }
        prepared.emplace(file, std::move(text));
        paths.push_back(p);
    }
    r.files = paths.size();
    if (!apply || paths.empty())
        return r;
    r.backup = backupFiles(c.game, paths);
    std::vector<std::string> written;
    try {
        for (auto& [file, text] : prepared) {
            auto p = c.game / fromUtf8(file);
            if (!safeUnder(p, c.game) || readFile(p) != c.files.at(file))
                fail("File changed during save.");
            writeFileAtomic(p, text);
            written.push_back(file);
        }
    } catch (...) {
        for (auto& file : written) {
            auto p = c.game / fromUtf8(file);
            try {
                if (readFile(p) == prepared.at(file))
                    writeFileAtomic(p, c.files.at(file));
            } catch (...) {
            }
        }
        fail("Font save stopped. Review backup: " + displayPath(r.backup));
    }
    return r;
}
fs::path createFontStyle(const FontCatalog& c, const std::string& resource) {
    auto asset = resolveFontResource(c.game, c.language, resource);
    if (!asset.available())
        fail("Select an existing project font first.");
    (void)checkFontCoverage(asset.file, {});
    // Refuse to create an overlapping config when custom language code exists.
    for (auto& b : c.bindings)
        if (!b.inherited)
            fail("This language already has font definitions. Edit them instead.");
    auto p = c.game / "tl" / fromUtf8(c.language) / "style.rpy";
    if (fs::exists(p) || !safeUnder(p, c.game))
        fail("style.rpy already exists or path is unsafe. Review it manually.");
    // Refresh so externally created script declarations cannot be missed.
    auto now = scanFonts(c.game, c.language);
    for (auto& b : now.bindings)
        if (!b.inherited)
            fail("Font definitions were added; reload.");
    std::string text =
        "# Generated by Ren'Py Translation Studio. Review for project-specific UI roles.\ntranslate " +
        c.language + " python:\n";
    for (auto* role : {"text_font", "name_text_font", "interface_text_font", "system_font", "mm_button_font"})
        text += "    gui." + std::string(role) + " = \"" + resource + "\"\n";
    text +=
        "    gui.choice_button_text_font = gui.text_font\n    gui.button_text_font = gui.interface_text_font\n";
    writeFileAtomic(p, text);
    return p;
}
GlyphUsage sampleGlyphUsage(std::string_view text) {
    GlyphUsage out;
    addUsage(out, text);
    return out;
}
GlyphUsage glyphUsage(const Catalog& c, std::string_view scope) {
    if (scope != "all" && scope != "dialogue" && scope != "string")
        fail("Invalid coverage scope.");
    GlyphUsage usage;
    for (auto& e : c.entries)
        if ((scope == "all" || scope == e.kind) && !e.target.empty())
            addUsage(usage, cleanText(e.target));
    return usage;
}
std::string glyphLabel(std::uint32_t cp) {
    std::string ch;
    if (cp <= 0x7f)
        ch += static_cast<char>(cp);
    else if (cp <= 0x7ff) {
        ch += static_cast<char>(0xc0 | (cp >> 6));
        ch += static_cast<char>(0x80 | (cp & 63));
    } else if (cp <= 0xffff) {
        ch += static_cast<char>(0xe0 | (cp >> 12));
        ch += static_cast<char>(0x80 | ((cp >> 6) & 63));
        ch += static_cast<char>(0x80 | (cp & 63));
    } else {
        ch += static_cast<char>(0xf0 | (cp >> 18));
        ch += static_cast<char>(0x80 | ((cp >> 12) & 63));
        ch += static_cast<char>(0x80 | ((cp >> 6) & 63));
        ch += static_cast<char>(0x80 | (cp & 63));
    }
    std::ostringstream s;
    s << "U+" << std::uppercase << std::hex << std::setw(cp <= 0xffff ? 4 : 6) << std::setfill('0') << cp
      << "  " << ch;
    return s.str();
}
namespace {
#ifndef STUDIO_HAS_FREETYPE
// Simple, bounds-checked Unicode cmap reader for TrueType/OpenType files. Supports the
// common Unicode formats 4, 12, 13 (and legacy 0/6). No outline rendering.
class Cmap {
    std::string bytes_;
    struct Sub {
        std::size_t offset{}, limit{};
        unsigned format{};
    };
    std::vector<Sub> maps_;
    unsigned u8(std::size_t p, std::size_t limit) const {
        if (p >= limit || p >= bytes_.size())
            fail("Truncated font table.");
        return static_cast<unsigned char>(bytes_[p]);
    }
    unsigned u16(std::size_t p, std::size_t limit) const {
        return (u8(p, limit) << 8) | u8(p + 1, limit);
    }
    std::uint32_t u32(std::size_t p, std::size_t limit) const {
        return (std::uint32_t(u16(p, limit)) << 16) | u16(p + 2, limit);
    }
    bool safe(std::size_t off, std::size_t len, std::size_t limit) const {
        return off <= limit && len <= limit - off && limit <= bytes_.size();
    }

public:
    explicit Cmap(const fs::path& path) : bytes_(readFile(path)) {
        auto n = bytes_.size();
        if (n < 12)
            fail("Font file is truncated.");
        std::size_t face = 0;
        if (bytes_.starts_with("ttcf")) {
            if (!u32(8, n) || n < 16)
                fail("Empty font collection.");
            face = u32(12, n);
            if (!safe(face, 12, n))
                fail("Invalid font collection offset.");
        }
        auto tag = bytes_.substr(face, 4);
        if (tag != std::string("\x00\x01\x00\x00", 4) && tag != "OTTO" && tag != "true" && tag != "typ1")
            fail("Unsupported font container.");
        auto count = u16(face + 4, n);
        if (!safe(face + 12, std::size_t(count) * 16, n))
            fail("Truncated font directory.");
        std::size_t offset = 0, len = 0;
        for (unsigned i = 0; i < count; ++i) {
            auto pos = face + 12 + std::size_t(i) * 16;
            if (bytes_.compare(pos, 4, "cmap") == 0) {
                offset = u32(pos + 8, n);
                len = u32(pos + 12, n);
                break;
            }
        }
        if (!safe(offset, len, n) || len < 4)
            fail("No valid Unicode cmap table.");
        auto limit = offset + len, nmaps = std::size_t(u16(offset + 2, limit));
        if (!safe(offset + 4, nmaps * 8, limit))
            fail("Truncated cmap encoding directory.");
        for (std::size_t i = 0; i < nmaps; ++i) {
            auto p = offset + 4 + i * 8;
            unsigned platform = u16(p, limit), encoding = u16(p + 2, limit);
            if (!(platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10))))
                continue;
            auto sub = offset + std::size_t(u32(p + 4, limit));
            if (!safe(sub, 4, limit))
                continue;
            auto fmt = u16(sub, limit);
            std::size_t size{};
            if (fmt == 12 || fmt == 13) {
                if (!safe(sub, 16, limit))
                    continue;
                size = u32(sub + 4, limit);
            } else if (fmt == 0 || fmt == 4 || fmt == 6)
                size = u16(sub + 2, limit);
            else
                continue;
            if (size < 4 || !safe(sub, size, limit))
                continue;
            Sub table{sub, sub + size, fmt};
            if (fmt == 4 && size < 16)
                continue;
            if ((fmt == 12 || fmt == 13) &&
                (size < 16 || !safe(sub + 16, std::size_t(u32(sub + 12, table.limit)) * 12, table.limit)))
                continue;
            if (fmt == 0 && size < 262)
                continue;
            if (fmt == 6 && size < 10)
                continue;
            maps_.push_back(table);
        }
        if (maps_.empty())
            fail("Font has no supported Unicode cmap (FreeType recommended).");
    }
    bool has(std::uint32_t cp) const {
        for (auto& m : maps_) {
            auto p = m.offset, l = m.limit;
            if (m.format == 0 && cp < 256) {
                if (u8(p + 6 + cp, l))
                    return true;
            } else if (m.format == 6) {
                auto first = u16(p + 6, l), count = u16(p + 8, l);
                if (cp >= first && cp - first < count && safe(p + 10, std::size_t(count) * 2, l) &&
                    u16(p + 10 + 2 * (cp - first), l))
                    return true;
            } else if (m.format == 12 || m.format == 13) {
                auto n = u32(p + 12, l);
                std::uint32_t lo = 0, hi = n;
                while (lo < hi) {
                    auto mid = lo + (hi - lo) / 2;
                    auto at = p + 16 + std::size_t(mid) * 12;
                    auto start = u32(at, l), end = u32(at + 4, l), glyph = u32(at + 8, l);
                    if (cp < start)
                        hi = mid;
                    else if (cp > end)
                        lo = mid + 1;
                    else {
                        std::uint64_t id = m.format == 13 ? glyph : std::uint64_t(glyph) + (cp - start);
                        if (id != 0 && id <= 0xffff)
                            return true;
                        break;
                    }
                }
            } else if (m.format == 4 && cp <= 0xffff) {
                auto segments = u16(p + 6, l) / 2;
                auto end = p + 14, start = end + 2 * segments + 2, delta = start + 2 * segments,
                     offset = delta + 2 * segments;
                if (!segments || !safe(offset, 2 * segments, l))
                    continue;
                // Segment endCodes are sorted, so locate first matching range.
                unsigned lo = 0, hi = segments;
                while (lo < hi) {
                    auto mid = lo + (hi - lo) / 2;
                    if (u16(end + 2 * mid, l) < cp)
                        lo = mid + 1;
                    else
                        hi = mid;
                }
                if (lo >= segments || cp < u16(start + 2 * lo, l))
                    continue;
                auto d = u16(delta + 2 * lo, l), ro = u16(offset + 2 * lo, l);
                if (!ro) {
                    if (((cp + d) & 0xffff) != 0)
                        return true;
                } else {
                    auto glyphPos = offset + 2 * lo + ro + std::size_t(cp - u16(start + 2 * lo, l)) * 2;
                    if (safe(glyphPos, 2, l)) {
                        auto glyph = u16(glyphPos, l);
                        if (glyph && ((glyph + d) & 0xffff) != 0)
                            return true;
                    }
                }
            }
        }
        return false;
    }
};
#else
class FtFace {
    FT_Library library_{};
    FT_Face face_{};
    std::string bytes_;

public:
    explicit FtFace(const fs::path& path) : bytes_(readFile(path)) {
        if (bytes_.empty() || bytes_.size() > static_cast<std::size_t>(std::numeric_limits<FT_Long>::max()))
            fail("Font file is empty or too large.");
        if (FT_Init_FreeType(&library_))
            fail("FreeType initialization failed.");
        if (FT_New_Memory_Face(library_,
                               reinterpret_cast<const FT_Byte*>(bytes_.data()),
                               static_cast<FT_Long>(bytes_.size()),
                               0,
                               &face_)) {
            FT_Done_FreeType(library_);
            library_ = nullptr;
            fail("FreeType cannot read this font.");
        }
        if (FT_Select_Charmap(face_, FT_ENCODING_UNICODE)) {
            FT_Done_Face(face_);
            FT_Done_FreeType(library_);
            face_ = nullptr;
            library_ = nullptr;
            fail("Font has no Unicode character map.");
        }
    }
    ~FtFace() {
        if (face_)
            FT_Done_Face(face_);
        if (library_)
            FT_Done_FreeType(library_);
    }
    FtFace(const FtFace&) = delete;
    FtFace& operator=(const FtFace&) = delete;
    [[nodiscard]] FT_Face get() const {
        return face_;
    }
    [[nodiscard]] bool has(std::uint32_t cp) const {
        return FT_Get_Char_Index(face_, cp) != 0;
    }
};
#endif
}
FontCoverage checkFontCoverage(const fs::path& path, const GlyphUsage& usage) {
    FontCoverage r{};
    r.required = usage.size();
#ifdef STUDIO_HAS_FREETYPE
    FtFace font(path);
    r.backend = "FreeType (first face)";
    auto face = font.get();
    r.name = face->family_name ? face->family_name : displayPath(path.stem());
    if (face->style_name)
        r.name += " " + std::string(face->style_name);
#else
    Cmap font(path);
    r.backend = "OpenType Unicode cmap (first face)";
    r.name = displayPath(path.stem());
#endif
    for (auto& [cp, n] : usage) {
        if (font.has(cp))
            ++r.covered;
        else
            r.missing.emplace_back(cp, n);
    }
    std::ranges::sort(r.missing, [](auto& a, auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    return r;
}
FontPreview renderFontPreview(const fs::path& path, std::string_view sample, unsigned pixels) {
#ifndef STUDIO_HAS_FREETYPE
    (void)path;
    (void)sample;
    (void)pixels;
    return {
        0, 0, {}, "FreeType is not linked in this build. Install it and reconfigure to rasterize a preview."};
#else
    FtFace font(path);
    auto face = font.get();
    pixels = std::clamp(pixels, 12u, 72u);
    if (FT_Set_Pixel_Sizes(face, 0, pixels))
        fail("Font does not support requested preview size.");
    FontPreview result{};
    result.width = 900;
    result.height = std::max(160u, pixels * 4 + 24u);
    result.rgb.assign(std::size_t(result.width) * result.height * 3, 255);
    auto lineHeight =
        std::max<int>(static_cast<int>(pixels + 8), static_cast<int>(face->size->metrics.height >> 6) + 5);
    int x = 12, baseline = static_cast<int>(pixels) + 10;
    std::uint32_t lastIndex = 0;
    for (auto cp : decode(sample)) {
        if (cp == '\r')
            continue;
        if (cp == '\n') {
            x = 12;
            baseline += lineHeight;
            lastIndex = 0;
            continue;
        }
        if (!visible(cp))
            continue;
        if (baseline >= static_cast<int>(result.height) - 5)
            break;
        auto glyph = FT_Get_Char_Index(face, cp);
        if (FT_Load_Glyph(face, glyph, FT_LOAD_RENDER))
            continue;
        auto slot = face->glyph;
        auto advance = std::max(0, static_cast<int>(slot->advance.x >> 6));
        auto bitmap = slot->bitmap;
        if (x + std::max<int>(advance, static_cast<int>(bitmap.width)) >=
            static_cast<int>(result.width) - 12) {
            x = 12;
            baseline += lineHeight;
            lastIndex = 0;
        }
        if (baseline >= static_cast<int>(result.height) - 5)
            break;
        if (lastIndex && glyph && FT_HAS_KERNING(face)) {
            FT_Vector k{};
            if (!FT_Get_Kerning(face, lastIndex, glyph, FT_KERNING_DEFAULT, &k))
                x += static_cast<int>(k.x >> 6);
        }
        auto left = x + slot->bitmap_left, top = baseline - slot->bitmap_top;
        for (unsigned row = 0; row < bitmap.rows; ++row) {
            auto pitch = bitmap.pitch;
            auto* p = pitch >= 0 ? bitmap.buffer + std::size_t(row) * pitch
                                 : bitmap.buffer + std::size_t(bitmap.rows - 1 - row) * (-pitch);
            for (unsigned col = 0; col < bitmap.width; ++col) {
                int dx = left + static_cast<int>(col), dy = top + static_cast<int>(row);
                if (dx < 0 || dy < 0 || dx >= static_cast<int>(result.width) ||
                    dy >= static_cast<int>(result.height))
                    continue;
                unsigned alpha = 0;
                if (bitmap.pixel_mode == FT_PIXEL_MODE_GRAY) {
                    alpha = p[col];
                    if (bitmap.num_grays > 1 && bitmap.num_grays != 256)
                        alpha = alpha * 255 / (bitmap.num_grays - 1);
                } else if (bitmap.pixel_mode == FT_PIXEL_MODE_MONO)
                    alpha = (p[col / 8] & (0x80 >> (col % 8))) ? 255 : 0;
                else if (bitmap.pixel_mode == FT_PIXEL_MODE_BGRA)
                    alpha = p[col * 4 + 3];
                auto at = (std::size_t(dy) * result.width + dx) * 3;
                for (int channel = 0; channel < 3; ++channel)
                    result.rgb[at + channel] =
                        static_cast<unsigned char>(result.rgb[at + channel] * (255 - alpha) / 255);
            }
        }
        x += advance;
        lastIndex = glyph;
    }
    result.note =
        "Actual font-file glyph preview; no complex-script shaping, bidi, fallback or Ren'Py layout.";
    return result;
#endif
}
std::string importFont(const fs::path& game, const fs::path& localFont) {
    if (!fs::is_regular_file(localFont) || !fontExtension(localFont))
        fail("Choose a local TTF, OTF or font collection.");
    // Refuse malformed/unreadable containers before copying.
    (void)checkFontCoverage(localFont, {});
    auto file = displayPath(localFont.filename());
    if (!resourcePath(file))
        fail("Unsupported font filename. Rename it before importing.");
    auto folder = game / "studio_fonts";
    if (!safeUnder(folder, game))
        fail("Font import directory is unsafe.");
    fs::create_directories(folder);
    auto bytes = readFile(localFont);
    auto dest = folder / fromUtf8(file);
    if (fs::exists(dest)) {
        if (safeUnder(dest, game) && fs::is_regular_file(dest) && readFile(dest) == bytes)
            return displayPath(dest.lexically_relative(game));
        dest = folder /
               fromUtf8(displayPath(localFont.stem()) + "-" + stamp() + displayPath(localFont.extension()));
    }
    if (!safeUnder(dest, game) || fs::exists(dest))
        fail("Import destination already exists or is unsafe.");
    fs::copy_file(localFont, dest, fs::copy_options::none);
    return displayPath(dest.lexically_relative(game));
}
}
