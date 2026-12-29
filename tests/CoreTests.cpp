#include "Studio.hpp"
#include <iostream>
#include <stdexcept>
#include <chrono>
#include <algorithm>
#include <filesystem>
using namespace studio;
namespace {
void require(bool v, const char* s) {
    if (!v)
        throw std::runtime_error(s);
}
template <class F> void reject(F&& op) {
    try {
        op();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("Expected rejection.");
}
const std::string original = "\xEF\xBB\xBF# Example\r\n"
                             "translate german example_id:\r\n"
                             "    # e \"Hello [name]!\"\r\n"
                             "    e \"Hello [name]!\"\r\n"
                             "\r\ntranslate german second_id:\r\n"
                             "    # \"Speaker\" \"Welcome!\"\r\n"
                             "    \"Sprecher\" \"Willkommen!\"\r\n"
                             "\r\ntranslate german third_id:\r\n"
                             "    # e \"Hello [name]!\"\r\n"
                             "    e \"Hallo [name]!\"\r\n"
                             "\r\ntranslate german ignored_id:\r\n"
                             "    # e \"Skip me\"\r\n"
                             "    e \"Skip me\" #ignore\r\n"
                             "\r\ntranslate german strings:\r\n"
                             "    old \"Settings\"\r\n"
                             "    new \"\"\r\n"
                             "    old \"Exit\"\r\n"
                             "    new \"Beenden\"\r\n"
                             "\r\ntranslate german python:\r\n"
                             "    gui.text_font = \"SomeFont.ttf\"\r\n";
struct Fixture {
    fs::path root, game, file;
    Fixture() {
        root = fs::temp_directory_path() /
               ("studio-unit-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        game = root / "game";
        file = game / "tl" / "german" / "dialog.rpy";
        fs::create_directories(file.parent_path());
        writeFile(file, original);
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};
void replaceOnce(std::string& s, const std::string& a, const std::string& b) {
    auto pos = s.find(a);
    require(pos != s.npos, "Replacement input not found");
    s.replace(pos, a.size(), b);
}
const Entry& bySource(const Catalog& c, std::string_view source) {
    for (auto& e : c.entries)
        if (e.source == source)
            return e;
    throw std::runtime_error("Missing test source");
}
void scanTest() {
    Fixture f;
    auto c = scan(findGame(f.root), "german");
    auto n = counts(c);
    require(c.entries.size() == 6, "scan count");
    require(n.empty == 1 && n.identical == 1 && n.notes == 1, "status counts");
    require(languages(f.game) == std::vector<std::string>{"german"}, "languages");
    require(suggest(bySource(c, "Hello [name]!"), memory(c)) == std::vector<std::string>{"Hallo [name]!"},
            "memory suggestion");
    require(validate(bySource(c, "Hello [name]!"), "Hallo!").has_value(), "placeholder rejected");
    require(validate(bySource(c, "Settings"), "Unescaped \" quote").has_value(), "quote rejected");
    require(!validate(bySource(c, "Settings"), "Einstellungen"), "valid target");
}
void editTest() {
    Fixture f;
    auto c = scan(f.game, "german");
    std::vector<Change> updates = {{bySource(c, "Hello [name]!").key(), "Hallo [name]!"},
                                   {bySource(c, "Settings").key(), "Einstellungen"},
                                   {bySource(c, "Speaker").key(), "Erzähler"},
                                   {bySource(c, "Welcome!").key(), "Willkommen zurück!"}};
    auto preview = apply(c, updates, false);
    require(preview.entries == 4 && preview.files == 1, "preview counts");
    require(readFile(f.file) == original, "preview unchanged");
    auto result = apply(c, updates, true);
    require(result.entries == 4 && readFile(result.backup / "tl/german/dialog.rpy") == original,
            "backup original");
    auto expected = original;
    replaceOnce(expected, "    e \"Hello [name]!\"\r\n", "    e \"Hallo [name]!\"\r\n");
    replaceOnce(expected, "    new \"\"", "    new \"Einstellungen\"");
    replaceOnce(expected, "    \"Sprecher\" \"Willkommen!\"", "    \"Erzähler\" \"Willkommen zurück!\"");
    require(readFile(f.file) == expected, "file byte preservation");
    reject([&] {
        (void)apply(c, updates, true);
    });
}
void csvTest() {
    Fixture f;
    auto c = scan(f.game, "german");
    auto csv = f.root / "translation.csv";
    require(exportCsv(c, csv) == 2, "missing export");
    auto t = readCsv(csv);
    require(t.size() == 3, "csv rows");
    for (std::size_t i = 1; i < t.size(); ++i)
        if (t[i][5] == "Settings")
            t[i][8] = "Einstellungen, \\"; // trailing escaped backslash invalid
    writeCsv(csv, t, true);
    reject([&] {
        (void)readChanges(c, csv);
    });
    for (std::size_t i = 1; i < t.size(); ++i)
        if (t[i][5] == "Settings")
            t[i][8] = "Einstellungen";
    writeCsv(csv, t, true);
    auto changes = readChanges(c, csv);
    require(changes.size() == 1, "valid csv");
    require(apply(c, changes, true).entries == 1, "applied csv");
    reject([&] {
        (void)readChanges(scan(f.game, "german"), csv);
    });
    reject([&] {
        (void)exportCsv(c, csv);
    });
    auto r = f.root / "roundtrip.csv";
    Table test = {{"a,b", "quote \" here", "multiline\ntext", "日本語", ""}};
    writeCsv(r, test);
    require(readCsv(r) == test, "CSV quoting");
}
void translatorCsvTest() {
    Fixture f;
    auto c = scan(f.game, "german");
    auto csv = f.root / "translator.csv";
    require(exportTranslatorCsv(c, csv, "all") == 6, "clean export count");
    auto t = readCsv(csv);
    require(t.front() == std::vector<std::string>{"ID", "Original", "Translation"},
            "only translator columns");
    require(t.size() == 7 && t[0].size() == 3, "clean rows");
    auto metadata = f.root / ".renpy-studio" / "exports";
    require(std::distance(fs::directory_iterator(metadata), fs::directory_iterator{}) == 1,
            "private mapping stored");
    auto manifest = fs::directory_iterator(metadata)->path();
    require(manifest.extension() == ".rtsmap", "metadata extension");
    require(readChanges(c, csv).empty(), "prefilled columns unchanged");
    auto existing = std::ranges::find_if(t, [](auto& row) {
        return row.size() == 3 && row[1] == "Welcome!";
    });
    require(existing != t.end() && (*existing)[2] == "Willkommen!", "prefilled existing translation");
    (*existing)[2] = "Herzlich willkommen!";
    auto blank = std::ranges::find_if(t, [](auto& row) {
        return row.size() == 3 && row[1] == "Settings";
    });
    require(blank != t.end() && (*blank)[2].empty(), "empty target visible");
    (*blank)[2] = "Einstellungen";
    std::reverse(t.begin() + 1, t.end()); // sorting does not alter identity
    writeCsv(csv, t, true);
    auto changes = readChanges(c, csv);
    require(changes.size() == 2, "sorted import maps exact rows");
    require(apply(c, changes, true).entries == 2, "clean edit applied");
    auto updated = scan(f.game, "german");
    require(readChanges(updated, csv).empty(), "idempotent translator retry");
    require(bySource(updated, "Settings").target == "Einstellungen", "settings imported");
    require(bySource(updated, "Welcome!").target == "Herzlich willkommen!", "existing edited");
    auto edited = readCsv(csv);
    edited[1][1] += " tampered";
    writeCsv(csv, edited, true);
    reject([&] {
        (void)readChanges(updated, csv);
    });
    writeCsv(csv, t, true);
    fs::remove(manifest);
    reject([&] {
        (void)readChanges(updated, csv);
    });
}
void translatorConflictsTest() {
    Fixture f;
    auto c = scan(f.game, "german");
    auto csv = f.root / "simple.csv";
    require(exportTranslatorCsv(c, csv, "all") == 6, "package created");
    auto t = readCsv(csv);
    // Another developer fixes an unrelated translation after export. An untouched
    // prefilled row must not cause a stale conflict or overwrite that work.
    auto concurrent = apply(c, {{bySource(c, "Exit").key(), "Verlassen"}}, true);
    require(concurrent.entries == 1, "concurrent edit");
    auto row = std::ranges::find_if(t, [](auto& r) {
        return r.size() == 3 && r[1] == "Settings";
    });
    (*row)[2] = "Einstellungen";
    writeCsv(csv, t, true);
    auto updated = scan(f.game, "german");
    auto changes = readChanges(updated, csv);
    require(changes.size() == 1, "unrelated concurrent edit ignored");
    (void)apply(updated, {{bySource(updated, "Settings").key(), "Optionen"}}, true);
    reject([&] {
        (void)readChanges(scan(f.game, "german"), csv);
    });
    // The Original value and opaque row token must not be changed.
    auto wrong = t;
    wrong[1][0] = "T000000000000-99999";
    writeCsv(csv, wrong, true);
    reject([&] {
        (void)readChanges(c, csv);
    });
}
void localeCsvTest() {
    Fixture f;
    auto p = f.root / "locale.csv";
    writeFile(p, "ID;Original;Translation\r\nT000000000000-00001;\"Hello, friend; yes\";\"L'ami\"\r\n");
    auto t = readCsv(p);
    require(t.size() == 2 && t[0] == std::vector<std::string>{"ID", "Original", "Translation"},
            "semicolon header");
    require(t[1][1] == "Hello, friend; yes" && t[1][2] == "L'ami", "semicolon quoted values");
}
void deltaTest() {
    Fixture f;
    auto c = scan(f.game, "german");
    saveSnapshot(c);
    auto initial = compare(c);
    require(initial.added.empty() && initial.changed.empty() && initial.removed.empty(), "empty delta");
    auto text = original;
    replaceOnce(text, "# e \"Hello [name]!\"", "# e \"Good morning [name]!\"");
    text += "\r\ntranslate german new_id:\r\n    # e \"New line\"\r\n    e \"New line\"\r\n";
    writeFile(f.file, text);
    auto updated = scan(f.game, "german");
    auto diff = compare(updated);
    require(diff.added.size() == 1 && diff.changed.size() == 1 && diff.removed.empty(), "delta");
    auto keys = diff.added;
    keys.insert(diff.changed.begin(), diff.changed.end());
    require(exportCsv(updated, f.root / "delta.csv", "all", &keys) == 2, "delta CSV");
}
void reviewTest() {
    Fixture f;
    auto c = scan(f.game, "german");
    auto e = bySource(c, "Hello [name]!");
    setReviewed(c, e, true);
    require(isReviewed(e, loadReviews(c)), "review persisted");
    require(exportCsv(c, f.root / "reviewed.csv") == 1, "reviewed identical excluded");
    auto text = original;
    replaceOnce(text, "# e \"Hello [name]!\"", "# e \"Good morning [name]!\"");
    writeFile(f.file, text);
    auto updated = scan(f.game, "german");
    require(!isReviewed(bySource(updated, "Good morning [name]!"), loadReviews(updated)),
            "changed source invalidates review");
}
void structuralTest() {
    Fixture f;
    auto text = original + "\r\ntranslate german extra_id:\r\n    # e \"Test\"\r\n    other \"Andere\"\r\n";
    writeFile(f.file, text);
    auto c = scan(f.game, "german");
    require(c.entries.size() == 6 && c.notes.size() == 2, "structural rejection");
    auto dup =
        text + "\r\ntranslate german example_id:\r\n    # e \"Hello [name]!\"\r\n    e \"Hallo [name]!\"\r\n";
    writeFile(f.file, dup);
    auto d = scan(f.game, "german");
    require(d.entries.size() == 5, "duplicate identities excluded");
}
#ifndef _WIN32
void sdkTest() {
    Fixture f;
    auto sdk = f.root / "sdk with spaces";
    auto delta = f.root / "delta";
    fs::create_directories(sdk);
    fs::create_directories(delta);
    writeFile(
        sdk / "renpy.sh",
        "#!/bin/bash\n"
        "if [ \"$2\" != translate ] || [ \"$3\" != german ]; then exit 3; fi\n"
        "if [ \"$4\" = --count ]; then echo '1 missing'; exit 0; fi\n"
        "printf '\\ntranslate german generated_id:\\n    # e \"New entry\"\\n    e \"New entry\"\\n' >> \"$1/game/tl/german/dialog.rpy\"\n");
    auto count = runSdk(f.game, sdk, "german", true);
    require(!count.exitCode && count.log.find("1 missing") != std::string::npos, "SDK count");
    require(readFile(f.file) == original, "count unchanged");
    auto r = runSdk(f.game, sdk, "german", false, delta);
    require(!r.exitCode && r.delta && *r.delta == 1, "SDK delta");
    require(readFile(r.backup / "tl/german/dialog.rpy") == original, "SDK backup");
    require(std::distance(fs::directory_iterator(delta), fs::directory_iterator{}) == 1,
            "SDK export created");
    auto exported = readCsv(fs::directory_iterator(delta)->path());
    require(exported.front() == std::vector<std::string>{"ID", "Original", "Translation"},
            "SDK delta clean format");
}
#endif
}
int main() {
    try {
        scanTest();
        std::cout << "PASS scan & memory\n";
        editTest();
        std::cout << "PASS transactional edits & backup\n";
        csvTest();
        std::cout << "PASS detailed CSV and stale rejection\n";
        translatorCsvTest();
        std::cout << "PASS clean translator CSV, sorting, prefill, retry and private mapping\n";
        translatorConflictsTest();
        std::cout << "PASS translator CSV concurrent edit and conflict checks\n";
        localeCsvTest();
        std::cout << "PASS localized semicolon CSV parsing\n";
        deltaTest();
        std::cout << "PASS baseline & delta\n";
        structuralTest();
        std::cout << "PASS structural and duplicate safety\n";
        reviewTest();
        std::cout << "PASS revision-aware review status\n";
#ifndef _WIN32
        sdkTest();
        std::cout << "PASS SDK process and delta (mock SDK)\n";
#endif
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
