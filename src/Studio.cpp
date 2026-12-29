#include "Studio.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <system_error>
#include <limits>
#include <cstdint>
#include <utility>
#include <random>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
extern char** environ;
#endif

namespace studio {
namespace {
[[noreturn]] void fail(const std::string& s) {
    throw std::runtime_error(s);
}
bool blank(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}
std::string_view trim(std::string_view s) {
    while (!s.empty() && blank(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && blank(s.back()))
        s.remove_suffix(1);
    return s;
}
bool starts(std::string_view s, std::string_view p) {
    return s.starts_with(p);
}
bool word(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}
std::string stamp() {
    auto n = std::chrono::system_clock::now().time_since_epoch();
    return std::to_string(std::chrono::duration_cast<std::chrono::microseconds>(n).count());
}
std::string formulaSafe(const std::string& s) {
    auto t = trim(s);
    return !s.empty() && (s[0] == '\'' || s[0] == '\t' || s[0] == '\r' || s[0] == '\n' ||
                          (!t.empty() && std::string_view("=+-@").find(t.front()) != std::string_view::npos))
               ? "'" + s
               : s;
}
std::string keyField(std::string_view s) {
    return std::to_string(s.size()) + ":" + std::string(s);
}
bool isUtf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        auto c = static_cast<unsigned char>(s[i++]);
        if (c <= 0x7f)
            continue;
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
            return false;
        while (n--) {
            if (i >= s.size())
                return false;
            auto t = static_cast<unsigned char>(s[i++]);
            if ((t & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (t & 63);
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            return false;
    }
    return true;
}
bool safeRegular(const fs::path& p, const fs::path& root) {
    if (!fs::is_regular_file(p))
        return false;
    auto q = p;
    while (true) {
        if (fs::is_symlink(q))
            return false;
        if (q == root)
            break;
        auto parent = q.parent_path();
        if (parent == q || parent.empty())
            return false;
        q = std::move(parent);
    }
    return true;
}
std::vector<fs::path> scripts(const fs::path& root) {
    std::vector<fs::path> out;
    if (!fs::is_directory(root) || fs::is_symlink(root))
        return out;
    for (const auto& e :
         fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied)) {
        if (e.path().extension() == ".rpy" && safeRegular(e.path(), root))
            out.push_back(e.path());
    }
    std::ranges::sort(out);
    return out;
}
struct Line {
    std::string_view text;
    std::size_t pos{}, number{};
};
std::vector<Line> lines(std::string_view text) {
    std::vector<Line> out;
    std::size_t start = 0, n = 1;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        auto v = text.substr(start, end - start);
        if (v.ends_with('\r'))
            v.remove_suffix(1);
        auto off = start;
        if (start == 0 && v.starts_with("\xEF\xBB\xBF")) {
            v.remove_prefix(3);
            off += 3;
        }
        out.push_back({v, off, n++});
        start = end + 1;
    }
    return out;
}
struct Lit {
    std::size_t begin{}, end{};
    char quote{};
};
std::optional<std::vector<Lit>> literals(std::string_view s) {
    std::vector<Lit> result;
    for (std::size_t i = 0; i < s.size();) {
        if (s[i] == '#')
            break;
        if (s[i] != '\'' && s[i] != '"') {
            ++i;
            continue;
        }
        auto begin = i;
        char q = s[i++];
        bool closed = false;
        while (i < s.size()) {
            if (s[i] == '\\') {
                i += 2;
                continue;
            }
            if (s[i++] == q) {
                closed = true;
                break;
            }
        }
        if (!closed || i > s.size())
            return std::nullopt;
        result.push_back({begin, i, q});
    }
    return result;
}
std::string inner(std::string_view s, const Lit& l) {
    return std::string(s.substr(l.begin + 1, l.end - l.begin - 2));
}
std::string skeleton(std::string_view s, const std::vector<Lit>& ls) {
    std::string out;
    std::size_t pos = 0;
    for (auto& l : ls) {
        out += s.substr(pos, l.begin - pos);
        out += "\"\"";
        pos = l.end;
    }
    out += s.substr(pos);
    return std::string(trim(out));
}
bool supportedSay(std::string_view s, const std::vector<Lit>& ls) {
    if (ls.empty() || ls.size() > 2)
        return false;
    auto prefix = trim(s.substr(0, ls.front().begin));
    if (prefix.empty() || prefix == "_(" || prefix == "__(")
        return true;
    return std::ranges::all_of(prefix,
                               [](unsigned char c) {
                                   return std::isalnum(c) || c == '_' || c == '.' || c == ' ' || c == '\t';
                               }) &&
           (std::isalpha(static_cast<unsigned char>(prefix.front())) || prefix.front() == '_') &&
           prefix != "return" && prefix != "pass" && prefix != "jump" && prefix != "call" &&
           prefix != "python" && prefix != "if" && prefix != "show" && prefix != "hide" && prefix != "play";
}
std::optional<std::pair<std::string, std::string>> header(std::string_view s) {
    if (!starts(s, "translate "))
        return std::nullopt;
    s = trim(s.substr(10));
    auto space = s.find_first_of(" \t");
    if (space == s.npos)
        return std::nullopt;
    auto lang = s.substr(0, space);
    auto rest = trim(s.substr(space));
    auto colon = rest.find(':');
    if (colon == rest.npos)
        return std::nullopt;
    auto name = trim(rest.substr(0, colon)), after = trim(rest.substr(colon + 1));
    if (!after.empty() && !starts(after, "#"))
        return std::nullopt;
    return std::pair{std::string(lang), std::string(name)};
}
std::optional<std::pair<std::string, Lit>> stringStatement(std::string_view s) {
    auto t = trim(s);
    auto lead = static_cast<std::size_t>(t.data() - s.data());
    auto split = t.find_first_of(" \t");
    if (split == t.npos)
        return std::nullopt;
    auto cmd = t.substr(0, split);
    if (cmd != "old" && cmd != "new")
        return std::nullopt;
    auto ls = literals(t);
    if (!ls || ls->size() != 1)
        return std::nullopt;
    auto l = ls->front();
    if (!trim(t.substr(split, l.begin - split)).empty())
        return std::nullopt;
    auto trailing = trim(t.substr(l.end));
    if (!trailing.empty() && !starts(trailing, "#"))
        return std::nullopt;
    l.begin += lead;
    l.end += lead;
    return std::pair{std::string(cmd), l};
}
void parse(Catalog& cat, const std::string& file, const std::string& contents) {
    auto all = lines(contents);
    std::string mode;
    std::size_t blockLine{};
    std::vector<Line> source, target;
    std::optional<std::pair<Line, Lit>> old;
    auto note = [&](std::size_t line, const std::string& msg) {
        cat.notes.push_back(file + ":" + std::to_string(line) + ": " + msg);
    };
    auto append = [&](std::string kind, std::string id, unsigned part, std::string src, Line t, Lit lit) {
        cat.entries.push_back({file,
                               std::move(kind),
                               std::move(id),
                               std::move(src),
                               inner(t.text, lit),
                               part,
                               t.pos + lit.begin,
                               t.pos + lit.end,
                               lit.quote});
    };
    auto finish = [&]() {
        if (mode == "strings") {
            if (old)
                note(old->first.number, "Old string without an editable new string.");
        } else if (!mode.empty() && mode != "skip") {
            if (source.size() != target.size() || target.empty()) {
                note(blockLine, "Unsupported dialogue block " + mode + " (source/target mismatch).");
                return;
            }
            std::vector<Entry> local;
            unsigned part = 0;
            for (std::size_t i = 0; i < source.size(); ++i) {
                auto sl = literals(source[i].text), tl = literals(target[i].text);
                if (!sl || !tl || !supportedSay(source[i].text, *sl) || !supportedSay(target[i].text, *tl) ||
                    sl->size() != tl->size()) {
                    note(target[i].number, "Unsupported dialogue statement in " + mode + ".");
                    return;
                }
                auto a = skeleton(source[i].text, *sl), b = skeleton(target[i].text, *tl);
                if (a.find("#ignore") != a.npos || b.find("#ignore") != b.npos ||
                    a.find("# ignore") != a.npos || b.find("# ignore") != b.npos) {
                    note(target[i].number, "Explicit #ignore: " + mode + ".");
                    return;
                }
                if (a != b) {
                    note(target[i].number, "Dialogue structure differs: " + mode + ".");
                    return;
                }
                for (std::size_t j = 0; j < sl->size(); ++j) {
                    auto l = (*tl)[j];
                    local.push_back({file,
                                     "dialogue",
                                     mode,
                                     inner(source[i].text, (*sl)[j]),
                                     inner(target[i].text, l),
                                     ++part,
                                     target[i].pos + l.begin,
                                     target[i].pos + l.end,
                                     l.quote});
                }
            }
            cat.entries.insert(cat.entries.end(),
                               std::make_move_iterator(local.begin()),
                               std::make_move_iterator(local.end()));
        }
    };
    for (auto line : all) {
        auto v = line.text, t = trim(v);
        if (starts(v, "translate ")) {
            finish();
            mode.clear();
            old.reset();
            source.clear();
            target.clear();
            blockLine = line.number;
            auto h = header(v);
            if (!h) {
                note(line.number, "Unsupported translation header.");
                mode = "skip";
            } else if (h->first != cat.language) {
                note(line.number, "Translation language differs from folder.");
                mode = "skip";
            } else if (word(h->second) && h->second != "python" && h->second != "early")
                mode = h->second;
            else
                mode = "skip";
            continue;
        }
        if (t.empty() || mode.empty() || mode == "skip")
            continue;
        if (!blank(v.front())) {
            if (!starts(v, "#")) {
                finish();
                mode.clear();
                old.reset();
                source.clear();
                target.clear();
            }
            continue;
        }
        if (mode == "strings") {
            auto st = stringStatement(v);
            if (st) {
                if (st->first == "old") {
                    if (old)
                        note(old->first.number, "Old string without editable target.");
                    old = std::pair{line, st->second};
                } else if (old) {
                    auto src = inner(old->first.text, old->second);
                    append("string", src, 1, src, line, st->second);
                    old.reset();
                } else
                    note(line.number, "New string without editable old string.");
            } else if (starts(t, "old ") || starts(t, "new ")) {
                note(line.number, "Unsupported string statement.");
                old.reset();
            }
        } else if (starts(t, "# ")) {
            auto rest = t.substr(2);
            auto ls = literals(rest);
            if (ls && !ls->empty())
                source.push_back({rest, 0, line.number});
        } else if (!starts(t, "#"))
            target.push_back(line);
    }
    finish();
}
std::map<std::string, unsigned> tokens(std::string_view s) {
    std::map<std::string, unsigned> r;
    for (std::size_t i = 0; i < s.size();) {
        if (s[i] == '\\' && i + 1 < s.size() &&
            std::string_view("nrt").find(s[i + 1]) != std::string_view::npos) {
            ++r[std::string(s.substr(i, 2))];
            i += 2;
            continue;
        }
        if ((s[i] == '[' || s[i] == '{') && i + 1 < s.size() && s[i + 1] == s[i]) {
            ++r[std::string(s.substr(i, 2))];
            i += 2;
            continue;
        }
        if (s[i] == '[' || s[i] == '{') {
            char close = s[i] == '[' ? ']' : '}';
            auto end = s.find(close, i + 1);
            if (end != s.npos) {
                ++r[std::string(s.substr(i, end - i + 1))];
                i = end + 1;
                continue;
            }
        }
        ++i;
    }
    return r;
}
void atomicReplace(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        fail("Failed to replace " + displayPath(to));
#else
    fs::rename(from, to);
#endif
}
void writeAtomic(const fs::path& p, std::string_view data) {
    auto temp = p;
    temp += fs::path(".tmp-" + stamp());
    try {
        writeFile(temp, data);
        if (fs::exists(p))
            fs::permissions(temp, fs::status(p).permissions());
        atomicReplace(temp, p);
    } catch (...) {
        std::error_code ec;
        fs::remove(temp, ec);
        throw;
    }
}
}

std::string displayPath(const fs::path& p) {
    auto u = p.generic_u8string();
    return {reinterpret_cast<const char*>(u.data()), u.size()};
}
fs::path fromUtf8(std::string_view s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f)
        fail("Cannot read " + displayPath(p));
    std::string s((std::istreambuf_iterator<char>(f)), {});
    if (f.bad())
        fail("Failed reading " + displayPath(p));
    return s;
}
void writeFile(const fs::path& p, std::string_view s) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f)
        fail("Cannot write " + displayPath(p));
    f.write(s.data(), static_cast<std::streamsize>(s.size()));
    f.close();
    if (!f)
        fail("Writing failed: " + displayPath(p));
}
void writeFileAtomic(const fs::path& p, std::string_view text) {
    writeAtomic(p, text);
}
std::string Entry::key() const {
    return keyField(file) + keyField(kind) + keyField(id) + std::to_string(part);
}
std::string Entry::status() const {
    if (source.empty())
        return "empty-source";
    if (trim(target).empty())
        return "empty";
    if (source == target)
        return "identical";
    return "translated";
}
bool validLanguage(std::string_view l) {
    return !l.empty() && l.front() >= 'a' && l.front() <= 'z' && std::ranges::all_of(l, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    });
}
fs::path findGame(const fs::path& p) {
    auto root = fs::canonical(p);
    for (auto candidate : {root / "game", root / "Contents" / "Resources" / "autorun" / "game", root}) {
        if (fs::is_directory(candidate) &&
            (fs::is_directory(candidate / "tl") || fs::is_regular_file(candidate / "options.rpy")))
            return candidate;
    }
    fail("Choose a Ren'Py project, game folder or application bundle.");
}
std::vector<std::string> languages(const fs::path& game) {
    std::vector<std::string> out;
    auto tl = game / "tl";
    if (!fs::is_directory(tl) || fs::is_symlink(tl))
        return out;
    for (auto& e : fs::directory_iterator(tl)) {
        auto n = displayPath(e.path().filename());
        if (validLanguage(n) && e.is_directory() && !e.is_symlink() && !scripts(e.path()).empty())
            out.push_back(n);
    }
    std::ranges::sort(out);
    return out;
}
Catalog scan(const fs::path& game, const std::string& lang) {
    if (!validLanguage(lang))
        fail("Invalid language ID.");
    Catalog c{};
    c.game = game;
    c.folder = game / "tl" / fromUtf8(lang);
    c.language = lang;
    if (!fs::is_directory(c.folder) || fs::is_symlink(game / "tl") || fs::is_symlink(c.folder))
        fail("Translation folder not found or symlinked.");
    for (auto& path : scripts(c.folder)) {
        auto file = displayPath(path.lexically_relative(c.folder));
        auto text = readFile(path);
        if (!isUtf8(text)) {
            c.notes.push_back(file + ": not valid UTF-8; skipped.");
            continue;
        }
        auto [it, ok] = c.files.emplace(file, std::move(text));
        parse(c, file, it->second);
    }
    std::unordered_map<std::string, unsigned> occurrences;
    for (auto& e : c.entries)
        ++occurrences[e.key()];
    std::set<std::string> duplicates;
    std::erase_if(c.entries, [&](const Entry& e) {
        if (occurrences[e.key()] > 1) {
            duplicates.insert(e.key());
            return true;
        }
        return false;
    });
    if (!duplicates.empty())
        c.notes.push_back(std::to_string(duplicates.size()) + " duplicate keys excluded.");
    return c;
}
std::optional<std::string> validate(const Entry& e, std::string_view value) {
    if (!isUtf8(value))
        return "Translation is not valid UTF-8.";
    for (char ch : value) {
        if (ch == '\n' || ch == '\r' || ch == '\0')
            return "Use Ren'Py string escapes instead of literal line breaks.";
    }
    auto literal = std::string(1, e.quote) + std::string(value) + e.quote;
    auto ls = literals(literal);
    if (!ls || ls->size() != 1 || ls->front().begin != 0 || ls->front().end != literal.size())
        return "Unescaped quote or invalid backslash.";
    if (tokens(e.source) != tokens(value))
        return "Placeholders, text tags or escaped whitespace differ from the original.";
    return {};
}
Counts counts(const Catalog& c) {
    Counts r{};
    r.entries = c.entries.size();
    r.notes = c.notes.size();
    for (auto& e : c.entries) {
        auto s = e.status();
        if (s == "empty")
            ++r.empty;
        else if (s == "identical")
            ++r.identical;
        else if (s == "translated")
            ++r.translated;
        else
            ++r.emptySource;
        if (s == "translated" && validate(e, e.target))
            ++r.invalid;
    }
    return r;
}
std::map<std::string, std::vector<std::string>> memory(const Catalog& c) {
    std::map<std::string, std::map<std::string, unsigned>> temp;
    for (auto& e : c.entries)
        if (e.status() == "translated" && !validate(e, e.target))
            ++temp[e.source][e.target];
    std::map<std::string, std::vector<std::string>> result;
    for (auto& [src, values] : temp) {
        std::vector<std::pair<unsigned, std::string>> sorted;
        for (auto& [v, n] : values)
            sorted.emplace_back(n, v);
        std::ranges::sort(sorted, [](auto& a, auto& b) {
            return a.first != b.first ? a.first > b.first : a.second < b.second;
        });
        for (auto& [n, v] : sorted)
            result[src].push_back(v);
    }
    return result;
}
std::vector<std::string> suggest(const Entry& e, const std::map<std::string, std::vector<std::string>>& mem) {
    std::vector<std::string> out;
    if (auto it = mem.find(e.source); it != mem.end())
        for (auto& v : it->second)
            if (v != e.target && !validate(e, v))
                out.push_back(v);
    return out;
}
Table readCsv(const fs::path& path) {
    auto s = readFile(path);
    if (!isUtf8(s))
        fail("CSV is not UTF-8.");
    std::size_t i = s.starts_with("\xEF\xBB\xBF") ? 3 : 0;
    // Choose delimiter from the header only. Localized spreadsheet programs
    // sometimes save CSVs using semicolons instead of commas.
    char delimiter = ',';
    bool inHeaderQuote = false;
    unsigned comma = 0, semicolon = 0;
    for (std::size_t j = i; j < s.size(); ++j) {
        char ch = s[j];
        if (ch == '"') {
            if (inHeaderQuote && j + 1 < s.size() && s[j + 1] == '"') {
                ++j;
                continue;
            }
            inHeaderQuote = !inHeaderQuote;
        } else if (!inHeaderQuote) {
            if (ch == '\r' || ch == '\n')
                break;
            if (ch == ',')
                ++comma;
            else if (ch == ';')
                ++semicolon;
        }
    }
    if (!comma && semicolon)
        delimiter = ';';
    Table out;
    std::vector<std::string> row;
    std::string value;
    bool quoted = false, ended = false, have = false;
    for (; i < s.size(); ++i) {
        char ch = s[i];
        have = true;
        if (quoted) {
            if (ch == '"') {
                if (i + 1 < s.size() && s[i + 1] == '"') {
                    value += '"';
                    ++i;
                } else {
                    quoted = false;
                    ended = true;
                }
            } else
                value += ch;
        } else if (ch == delimiter || ch == '\r' || ch == '\n') {
            row.push_back(std::move(value));
            value.clear();
            ended = false;
            if (ch != delimiter) {
                if (ch == '\r' && i + 1 < s.size() && s[i + 1] == '\n')
                    ++i;
                out.push_back(std::move(row));
                row.clear();
                have = false;
            }
        } else if (ch == '"' && !ended && value.empty())
            quoted = true;
        else if (ch == '"' || ended)
            fail("Malformed CSV field.");
        else
            value += ch;
    }
    if (quoted)
        fail("Unclosed quotation in CSV.");
    if (have || !row.empty() || !value.empty()) {
        row.push_back(value);
        out.push_back(row);
    }
    return out;
}
void writeCsv(const fs::path& path, const Table& table, bool overwrite) {
    if (!overwrite && fs::exists(path))
        fail("Output file already exists: " + displayPath(path));
    std::string text = "\xEF\xBB\xBF";
    for (auto& row : table) {
        bool first = true;
        for (auto& field : row) {
            if (!first)
                text += ',';
            first = false;
            text += '"';
            for (char ch : field) {
                if (ch == '"')
                    text += '"';
                text += ch;
            }
            text += '"';
        }
        text += "\r\n";
    }
    writeAtomic(path, text);
}
namespace {
bool exportSelected(const Entry& e,
                    const std::string& filter,
                    const std::set<std::string>* keys,
                    const Reviews& reviews) {
    auto status = e.status();
    if (keys && !keys->contains(e.key()))
        return false;
    if (filter == "empty" && status != "empty")
        return false;
    if (filter == "missing" && ((status != "empty" && status != "identical") || isReviewed(e, reviews)))
        return false;
    if (filter == "issues" && !(status == "translated" && validate(e, e.target)))
        return false;
    return true;
}
void checkFilter(const std::string& f) {
    if (f != "all" && f != "missing" && f != "empty" && f != "issues")
        fail("Unknown export filter.");
}
fs::path exportMetadataDir(const Catalog& c) {
    auto privateRoot = c.game.parent_path() / ".renpy-studio";
    auto folder = privateRoot / "exports";
    if (fs::is_symlink(privateRoot) || fs::is_symlink(folder))
        fail("Unsafe export metadata path.");
    return folder;
}
std::string newPackageId(const fs::path& folder) {
    std::random_device random;
    for (int attempt = 0; attempt < 32; ++attempt) {
        std::ostringstream s;
        s << 'T' << std::hex << std::setw(8) << std::setfill('0') << static_cast<std::uint32_t>(random())
          << std::setw(4) << static_cast<unsigned>(random() & 0xffffu);
        auto id = s.str();
        if (!fs::exists(folder / (id + ".rtsmap")))
            return id;
    }
    fail("Could not allocate a unique export ID.");
}
std::string packageFromRow(std::string_view id) {
    auto n = id.find('-');
    if (n != 13 || id.front() != 'T' || id.size() <= n + 1 || id.size() > n + 12)
        fail("Invalid translator row ID.");
    for (auto ch : id.substr(1, n - 1))
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')))
            fail("Invalid translator package ID.");
    for (auto ch : id.substr(n + 1))
        if (ch < '0' || ch > '9')
            fail("Invalid translator row number.");
    return std::string(id.substr(0, n));
}
struct PacketRow {
    std::string key, source, target, language;
};
using Packet = std::map<std::string, PacketRow>;
Packet readPacket(const Catalog& c, const std::string& id) {
    auto folder = exportMetadataDir(c);
    auto path = folder / (id + ".rtsmap");
    if (!fs::is_regular_file(path) || fs::is_symlink(path))
        fail("Export mapping " + id +
             " is missing. Import on the original project or restore its .renpy-studio/exports folder.");
    auto table = readCsv(path);
    if (table.empty() ||
        table.front() != std::vector<std::string>{"ID", "Language", "Key", "Source", "Current"})
        fail("Invalid local export metadata.");
    Packet result;
    for (std::size_t i = 1; i < table.size(); ++i) {
        auto& row = table[i];
        if (row.size() != 5 || packageFromRow(row[0]) != id || row[1] != c.language)
            fail("Export package belongs to another language or is invalid.");
        if (!result.emplace(row[0], PacketRow{row[2], row[3], row[4], row[1]}).second)
            fail("Duplicate local export metadata row.");
    }
    return result;
}
bool sameSpreadsheetValue(const std::string& csv, const std::string& raw) {
    return csv == raw || csv == formulaSafe(raw);
}
std::string decodeEditedCell(std::string value) {
    // Accept a leading apostrophe inserted as spreadsheet formula protection.
    // Other apostrophes, escapes, tags and placeholders are left intact.
    if (value.size() > 1 && value.front() == '\'' &&
        std::string_view("=+-@").find(value[1]) != std::string_view::npos)
        value.erase(0, 1);
    return value;
}
std::vector<Change>
readTranslatorRows(const Catalog& c, const Table& t, const std::map<std::string, std::size_t>& header) {
    std::map<std::string, const Entry*> entries;
    for (auto& e : c.entries)
        entries.emplace(e.key(), &e);
    std::map<std::string, Packet> packets;
    std::set<std::string> seenRows, seenChanges;
    std::vector<Change> changes;
    std::vector<std::string> errors;
    for (std::size_t i = 1; i < t.size(); ++i) {
        auto& row = t[i];
        if (row.size() == 1 && row[0].empty())
            continue;
        auto get = [&](const std::string& name) -> const std::string& {
            return row.at(header.at(name));
        };
        try {
            if (row.size() != t.front().size())
                fail("Wrong number of CSV columns.");
            const auto& id = get("id");
            const auto package = packageFromRow(id);
            if (!seenRows.insert(id).second)
                fail("Duplicate row ID.");
            auto packet = packets.find(package);
            if (packet == packets.end())
                packet = packets.emplace(package, readPacket(c, package)).first;
            auto record = packet->second.find(id);
            if (record == packet->second.end())
                fail("Unknown row ID.");
            const auto& old = record->second;
            if (!sameSpreadsheetValue(get("original"), old.source))
                fail("Original text was changed. Edit only Translation.");
            auto value = get("translation");
            // Blank cells are intentionally left alone; prefilled, unchanged cells
            // also stay untouched, even if a different developer edited them later.
            if (value.empty() || sameSpreadsheetValue(value, old.target))
                continue;
            value = decodeEditedCell(std::move(value));
            if (!seenChanges.insert(old.key).second)
                fail("The same translation was edited in multiple packages.");
            auto it = entries.find(old.key);
            if (it == entries.end())
                fail("Original entry no longer exists; re-export.");
            auto& e = *it->second;
            if (e.source != old.source)
                fail("Original text changed since export. Re-export this entry.");
            if (value == e.target)
                continue; // idempotent retry of an already applied edit
            if (e.target != old.target)
                fail("Current translation changed since export. Resolve conflict in Studio.");
            if (auto issue = validate(e, value))
                fail(*issue);
            changes.push_back({old.key, std::move(value)});
        } catch (const std::exception& e) {
            errors.push_back("Row " + std::to_string(i + 1) + ": " + e.what());
        }
    }
    if (!errors.empty()) {
        std::string msg = std::to_string(errors.size()) + " CSV validation errors. No writes.\n";
        for (std::size_t i = 0; i < std::min<std::size_t>(20, errors.size()); ++i)
            msg += errors[i] + "\n";
        fail(msg);
    }
    return changes;
}
}
std::size_t exportCsv(const Catalog& c,
                      const fs::path& path,
                      const std::string& filter,
                      const std::set<std::string>* keys) {
    checkFilter(filter);
    Table table = {
        {"language", "file", "kind", "id", "part", "source", "current", "status", "translation", "key"}};
    const auto reviews = filter == "missing" ? loadReviews(c) : Reviews{};
    for (auto& e : c.entries) {
        if (!exportSelected(e, filter, keys, reviews))
            continue;
        table.push_back({c.language,
                         formulaSafe(e.file),
                         e.kind,
                         formulaSafe(e.id),
                         std::to_string(e.part),
                         formulaSafe(e.source),
                         formulaSafe(e.target),
                         e.status(),
                         "",
                         e.key()});
    }
    writeCsv(path, table);
    return table.size() - 1;
}
std::size_t exportTranslatorCsv(const Catalog& c,
                                const fs::path& path,
                                const std::string& filter,
                                const std::set<std::string>* keys) {
    checkFilter(filter);
    if (fs::exists(path))
        fail("Output file already exists: " + displayPath(path));
    auto folder = exportMetadataDir(c);
    fs::create_directories(folder);
    auto package = newPackageId(folder);
    Table translator = {{"ID", "Original", "Translation"}};
    Table mapping = {{"ID", "Language", "Key", "Source", "Current"}};
    const auto reviews = filter == "missing" ? loadReviews(c) : Reviews{};
    for (auto& e : c.entries) {
        if (!exportSelected(e, filter, keys, reviews))
            continue;
        // A short, non-numeric identifier survives sorting and spreadsheet imports.
        std::ostringstream id;
        id << package << '-' << std::setw(5) << std::setfill('0') << translator.size();
        auto token = id.str();
        translator.push_back({token, formulaSafe(e.source), formulaSafe(e.target)});
        mapping.push_back({token, c.language, e.key(), e.source, e.target});
    }
    if (translator.size() == 1) {
        writeCsv(path, translator);
        return 0;
    }
    auto metadata = folder / (package + ".rtsmap");
    writeCsv(metadata, mapping);
    try {
        writeCsv(path, translator);
    } catch (...) {
        std::error_code ec;
        fs::remove(metadata, ec);
        throw;
    }
    return translator.size() - 1;
}
std::vector<Change> readChanges(const Catalog& c, const fs::path& path) {
    auto t = readCsv(path);
    if (t.empty())
        fail("Empty CSV.");
    std::map<std::string, std::size_t> header;
    for (std::size_t i = 0; i < t.front().size(); ++i) {
        std::string name(trim(t.front()[i]));
        for (char& ch : name)
            if (ch >= 'A' && ch <= 'Z')
                ch = static_cast<char>(ch - 'A' + 'a');
        if (!header.emplace(name, i).second)
            fail("Duplicate CSV column.");
    }
    if (header.contains("original") && header.contains("id") && header.contains("translation") &&
        !header.contains("key"))
        return readTranslatorRows(c, t, header);
    for (auto s : {"language", "key", "source", "current", "translation"})
        if (!header.contains(s))
            fail("Missing CSV column: " + std::string(s));
    std::map<std::string, const Entry*> entries;
    for (auto& e : c.entries)
        entries.emplace(e.key(), &e);
    std::set<std::string> seen;
    std::vector<Change> changes;
    std::vector<std::string> errors;
    for (std::size_t i = 1; i < t.size(); ++i) {
        auto& row = t[i];
        if (row.size() == 1 && row[0].empty())
            continue;
        auto get = [&](const std::string& name) -> const std::string& {
            return row.at(header.at(name));
        };
        try {
            if (row.size() != t.front().size())
                fail("Wrong number of CSV columns.");
            auto value = get("translation");
            if (value.empty())
                continue;
            if (get("language") != c.language)
                fail("Wrong language.");
            auto key = get("key");
            if (!seen.insert(key).second)
                fail("Duplicate entry.");
            auto it = entries.find(key);
            if (it == entries.end())
                fail("Entry no longer exists or is unsupported.");
            auto& e = *it->second;
            if (get("source") != formulaSafe(e.source) || get("current") != formulaSafe(e.target))
                fail("Source or target changed since export. Export again.");
            if (value.size() > 1 && value.front() == '\'' &&
                std::string_view("=+-@").find(value[1]) != std::string_view::npos)
                value.erase(0, 1);
            if (auto issue = validate(e, value))
                fail(*issue);
            if (value != e.target)
                changes.push_back({key, value});
        } catch (const std::exception& e) {
            errors.push_back("Row " + std::to_string(i + 1) + ": " + e.what());
        }
    }
    if (!errors.empty()) {
        std::string msg = std::to_string(errors.size()) + " CSV validation errors. No writes.\n";
        for (std::size_t i = 0; i < std::min<std::size_t>(20, errors.size()); ++i)
            msg += errors[i] + "\n";
        fail(msg);
    }
    return changes;
}
fs::path backupFiles(const fs::path& game, const std::vector<fs::path>& paths) {
    auto folder = game.parent_path() / ".renpy-studio-backups" / stamp();
    fs::create_directories(folder);
    for (auto& p : paths) {
        if (!safeRegular(p, game))
            fail("Unsafe backup source " + displayPath(p));
        auto to = folder / p.lexically_relative(game);
        fs::create_directories(to.parent_path());
        fs::copy_file(p, to, fs::copy_options::none);
    }
    return folder;
}
ApplyResult apply(const Catalog& c, const std::vector<Change>& changes, bool write) {
    std::unordered_map<std::string, const Entry*> entries;
    for (auto& e : c.entries)
        entries.emplace(e.key(), &e);
    std::map<std::string, std::vector<std::pair<const Entry*, std::string>>> grouped;
    std::set<std::string> seen;
    for (auto& ch : changes) {
        if (!seen.insert(ch.key).second)
            fail("Duplicate change.");
        auto it = entries.find(ch.key);
        if (it == entries.end())
            fail("Entry no longer exists.");
        const auto& e = *it->second;
        if (auto issue = validate(e, ch.value))
            fail(e.file + ": " + *issue);
        if (ch.value != e.target)
            grouped[e.file].emplace_back(&e, ch.value);
    }
    ApplyResult result{};
    result.files = grouped.size();
    std::vector<fs::path> paths;
    std::map<std::string, std::string> prepared;
    for (auto& [file, items] : grouped) {
        auto path = c.folder / fromUtf8(file);
        if (!safeRegular(path, c.game) || readFile(path) != c.files.at(file))
            fail(file + " changed on disk; reload the project.");
        paths.push_back(path);
        auto text = c.files.at(file);
        std::ranges::sort(items, [](auto& a, auto& b) {
            return a.first->begin > b.first->begin;
        });
        std::size_t previous = text.size();
        for (auto& [e, value] : items) {
            auto original = std::string(1, e->quote) + e->target + e->quote;
            if (e->end > previous || e->begin > e->end ||
                text.substr(e->begin, e->end - e->begin) != original)
                fail("Overlapping or stale source range.");
            text.replace(e->begin, e->end - e->begin, std::string(1, e->quote) + value + e->quote);
            previous = e->begin;
            ++result.entries;
        }
        prepared.emplace(file, std::move(text));
    }
    if (!write || grouped.empty())
        return result;
    result.backup = backupFiles(c.game, paths);
    std::vector<std::string> written;
    try {
        for (auto& [file, text] : prepared) {
            auto path = c.folder / fromUtf8(file);
            if (!safeRegular(path, c.game) || readFile(path) != c.files.at(file))
                fail(file + " was edited during import.");
            writeAtomic(path, text);
            written.push_back(file);
        }
    } catch (...) {
        for (auto& file : written) {
            auto path = c.folder / fromUtf8(file);
            try {
                if (readFile(path) == prepared.at(file))
                    writeAtomic(path, c.files.at(file));
            } catch (...) {
            }
        }
        fail("Write cancelled or partially failed. Review backup: " + displayPath(result.backup));
    }
    return result;
}
namespace {
fs::path reviewPath(const Catalog& c) {
    return c.game.parent_path() / ".renpy-studio" / (c.language + ".review.csv");
}
}
Reviews loadReviews(const Catalog& c) {
    Reviews result;
    auto p = reviewPath(c);
    if (!fs::exists(p))
        return result;
    auto t = readCsv(p);
    if (t.empty() || t.front() != std::vector<std::string>{"key", "source", "target"})
        fail("Invalid review metadata.");
    for (std::size_t i = 1; i < t.size(); ++i) {
        if (t[i].size() != 3 || !result.emplace(t[i][0], std::pair{t[i][1], t[i][2]}).second)
            fail("Invalid review metadata row.");
    }
    return result;
}
bool isReviewed(const Entry& e, const Reviews& reviews) {
    auto it = reviews.find(e.key());
    return it != reviews.end() && it->second.first == e.source && it->second.second == e.target;
}
void setReviewed(const Catalog& c, const Entry& entry, bool enabled) {
    if (enabled && entry.status() == "empty")
        fail("A missing translation cannot be marked reviewed.");
    if (enabled && validate(entry, entry.target))
        fail("Resolve the validation warning before marking reviewed.");
    auto reviews = loadReviews(c);
    // Verify that the exact original file has not changed since opening.
    auto file = c.folder / fromUtf8(entry.file);
    if (!safeRegular(file, c.game) || readFile(file) != c.files.at(entry.file))
        fail("Entry changed on disk; reload.");
    if (enabled)
        reviews[entry.key()] = {entry.source, entry.target};
    else
        reviews.erase(entry.key());
    Table t = {{"key", "source", "target"}};
    for (auto& [key, v] : reviews)
        t.push_back({key, v.first, v.second});
    auto p = reviewPath(c);
    fs::create_directories(p.parent_path());
    writeCsv(p, t, true);
}
fs::path snapshotPath(const Catalog& c) {
    return c.game.parent_path() / ".renpy-studio" / (c.language + ".csv");
}
void saveSnapshot(const Catalog& c) {
    auto path = snapshotPath(c);
    fs::create_directories(path.parent_path());
    Table t = {{"key", "source"}};
    for (auto& e : c.entries)
        t.push_back({e.key(), e.source});
    writeCsv(path, t, true);
}
Comparison compare(const Catalog& c) {
    auto path = snapshotPath(c);
    if (!fs::is_regular_file(path))
        fail("No baseline yet. Save a snapshot first.");
    auto t = readCsv(path);
    if (t.empty() || t[0] != std::vector<std::string>{"key", "source"})
        fail("Invalid baseline.");
    std::map<std::string, std::string> before;
    for (std::size_t i = 1; i < t.size(); ++i)
        if (t[i].size() != 2 || !before.emplace(t[i][0], t[i][1]).second)
            fail("Invalid baseline row.");
    Comparison r;
    for (auto& e : c.entries) {
        auto key = e.key();
        auto it = before.find(key);
        if (it == before.end())
            r.added.insert(key);
        else {
            if (it->second != e.source)
                r.changed.insert(key);
            before.erase(it);
        }
    }
    for (auto& [k, v] : before)
        r.removed.insert(k);
    return r;
}

namespace {
#ifdef _WIN32
std::wstring quoteArg(const std::wstring& s) {
    std::wstring out = L"\"";
    unsigned back = 0;
    for (auto ch : s) {
        if (ch == L'\\') {
            ++back;
            continue;
        }
        if (ch == L'"')
            out.append(back * 2 + 1, L'\\');
        else
            out.append(back, L'\\');
        back = 0;
        out += ch;
    }
    out.append(back * 2, L'\\');
    out += L'"';
    return out;
}
int runProcess(const std::vector<fs::path>& args, const fs::path& log) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    auto handle = CreateFileW(
        log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        fail("Cannot open SDK output file.");
    auto nullIn = CreateFileW(L"NUL",
                              GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE,
                              &sa,
                              OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (nullIn == INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
        fail("Cannot open NUL.");
    }
    std::wstring cmd;
    for (auto& a : args) {
        if (!cmd.empty())
            cmd += L' ';
        cmd += quoteArg(a.native());
    }
    STARTUPINFOW info{};
    info.cb = sizeof(info);
    info.dwFlags = STARTF_USESTDHANDLES;
    info.hStdOutput = handle;
    info.hStdError = handle;
    info.hStdInput = nullIn;
    PROCESS_INFORMATION pi{};
    BOOL created = CreateProcessW(args.front().c_str(),
                                  cmd.data(),
                                  nullptr,
                                  nullptr,
                                  TRUE,
                                  CREATE_NO_WINDOW,
                                  nullptr,
                                  nullptr,
                                  &info,
                                  &pi);
    CloseHandle(handle);
    CloseHandle(nullIn);
    if (!created)
        fail("Could not start Ren'Py SDK.");
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return static_cast<int>(code);
}
#else
int runProcess(const std::vector<fs::path>& args, const fs::path& log) {
    std::vector<std::string> strings;
    for (auto& a : args)
        strings.push_back(a.string());
    std::vector<char*> argv;
    for (auto& a : strings)
        argv.push_back(a.data());
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions))
        fail("Failed to prepare SDK process.");
    auto err = posix_spawn_file_actions_addopen(
        &actions, STDOUT_FILENO, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (!err)
        err = posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
    if (!err)
        err = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    pid_t pid{};
    if (!err)
        err = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (err)
        fail("Failed starting SDK: " + std::to_string(err));
    int status{};
    pid_t wait;
    do {
        wait = waitpid(pid, &status, 0);
    } while (wait < 0 && errno == EINTR);
    if (wait < 0)
        fail("Failed waiting for SDK.");
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
#endif
}
SdkResult runSdk(const fs::path& game,
                 const fs::path& sdk,
                 const std::string& lang,
                 bool count,
                 const std::optional<fs::path>& deltaDir) {
    if (!validLanguage(lang))
        fail("Invalid language ID.");
    if (game.filename() != "game")
        fail("Use the original development project with game/.");
    if (count && deltaDir)
        fail("Delta generation requires write mode.");
    if (deltaDir && !fs::is_directory(*deltaDir))
        fail("Select an existing delta output folder.");
    std::vector<fs::path> args;
#ifdef _WIN32
    auto python = sdk / "lib" / "py3-windows-x86_64" / "python.exe";
    auto renpy = sdk / "renpy.py";
    if (!fs::is_regular_file(python) || !fs::is_regular_file(renpy))
        fail("Select matching SDK with renpy.py and Windows Python runtime.");
    args = {python, renpy};
#else
    auto sh = sdk / "renpy.sh";
    if (!fs::is_regular_file(sh))
        fail("Select matching SDK containing renpy.sh.");
    args = {"bash", sh};
#endif
    args.insert(args.end(), {game.parent_path(), "translate", fromUtf8(lang)});
    if (count)
        args.emplace_back("--count");
    auto folder = game / "tl" / fromUtf8(lang);
    if (fs::is_symlink(game / "tl") || fs::is_symlink(folder))
        fail("Symlinked translation directory not supported.");
    SdkResult result{};
    std::map<std::string, std::string> before;
    if (deltaDir && fs::is_directory(folder))
        for (auto& e : scan(game, lang).entries)
            before.emplace(e.key(), e.source);
    if (!count) {
        auto files = scripts(folder);
        if (!files.empty())
            result.backup = backupFiles(game, files);
    }
    auto log = fs::temp_directory_path() / ("renpy-studio-" + stamp() + ".log");
    try {
        result.exitCode = runProcess(args, log);
        result.log = readFile(log);
        fs::remove(log);
    } catch (...) {
        std::error_code ec;
        fs::remove(log, ec);
        throw;
    }
    if (!result.exitCode && deltaDir) {
        auto after = scan(game, lang);
        std::set<std::string> updated;
        for (auto& e : after.entries) {
            auto it = before.find(e.key());
            if (!e.source.empty() && (it == before.end() || it->second != e.source))
                updated.insert(e.key());
        }
        result.delta = updated.empty()
                           ? 0
                           : exportTranslatorCsv(
                                 after, *deltaDir / (lang + "_delta_" + stamp() + ".csv"), "all", &updated);
    }
    return result;
}
}
