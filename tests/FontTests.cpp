#include "Fonts.hpp"
#include <iostream>
#include <stdexcept>
#include <chrono>
#include <algorithm>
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
#ifndef STUDIO_TEST_FONT_PATH
#define STUDIO_TEST_FONT_PATH "tests/assets/StudioCoverageTest.ttf"
#endif
const std::string styles = "\xEF\xBB\xBFtranslate japanese python:\r\n"
                           "    gui.text_font = \"Fonts/test.ttf\" # preserve\r\n"
                           "    gui.button_text_font = gui.text_font\r\n"
                           "    gui.autographFont = choose_font()\r\n"
                           "    gui.text_size = 30\r\n"
                           "\r\ntranslate japanese style transcriptStyle:\r\n"
                           "    font gui.text_font\r\n"
                           "\r\ntranslate japanese style credits_names:\r\n"
                           "    font 'Fonts/test.ttf'\r\n"
                           "    color \"#abcdef\"\r\n";
struct Fixture {
    fs::path root, game, style, font;
    Fixture() {
        root = fs::temp_directory_path() /
               ("studio-font-unit-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        game = root / "game";
        style = game / "tl/japanese/style.rpy";
        font = game / "Fonts/test.ttf";
        fs::create_directories(style.parent_path());
        fs::create_directories(font.parent_path());
        fs::copy_file(fromUtf8(STUDIO_TEST_FONT_PATH), font);
        fs::copy_file(font, game / "Fonts/second.ttf");
        writeFile(style, styles);
        writeFile(game / "gui.rpy",
                  "define gui.text_font = \"Fonts/second.ttf\"\ndefine gui.name_text_font = gui.text_font\n");
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};
const FontBinding& role(const FontCatalog& c, std::string_view name) {
    for (auto& b : c.bindings)
        if (!b.inherited && b.role == name)
            return b;
    throw std::runtime_error("Missing test role");
}
void scanTest() {
    Fixture f;
    auto c = scanFonts(f.game, "japanese");
    require(c.bindings.size() == 7, "font roles");
    auto& a = role(c, "gui.text_font");
    require(a.kind == "literal" && resolveFont(c, a).available(), "literal resolved");
    require(resolveFont(c, role(c, "gui.button_text_font")).file == f.font, "gui alias resolved");
    require(resolveFont(c, role(c, "style.transcriptStyle.font")).file == f.font, "style alias resolved");
    require(role(c, "gui.autographFont").kind == "dynamic", "dynamic read-only");
    auto overlay = f.game / "tl/japanese/Fonts/test.ttf";
    fs::create_directories(overlay.parent_path());
    fs::copy_file(f.font, overlay);
    require(resolveFont(c, a).file == overlay, "translated file first");
    require(!resolveFontResource(f.game, "japanese", "../outside.ttf").available(),
            "path traversal rejected");
    require(listFontAssets(f.game).size() == 3, "font files enumeration");
    require(resolveFontResource(f.game, "japanese", "fonts/TEST.ttf").status == "case mismatch",
            "case mismatch reported");
}
void editTest() {
    Fixture f;
    auto c = scanFonts(f.game, "japanese");
    std::vector<FontChange> changes = {{role(c, "gui.text_font").key(), "Fonts/second.ttf"},
                                       {role(c, "style.credits_names.font").key(), "Fonts/second.ttf"}};
    auto r = saveFontChanges(c, changes, false);
    require(r.bindings == 2 && r.files == 1, "preview changes");
    require(readFile(f.style) == styles, "preview unchanged");
    auto done = saveFontChanges(c, changes, true);
    require(readFile(done.backup / "tl/japanese/style.rpy") == styles, "backup exact");
    auto expected = styles;
    auto pos = expected.find("\"Fonts/test.ttf\"");
    expected.replace(pos, std::string("\"Fonts/test.ttf\"").size(), "\"Fonts/second.ttf\"");
    pos = expected.find("'Fonts/test.ttf'");
    expected.replace(pos, std::string("'Fonts/test.ttf'").size(), "'Fonts/second.ttf'");
    require(readFile(f.style) == expected, "nonfont bytes preserved");
    reject([&] {
        (void)saveFontChanges(c, changes, true);
    });
    auto fresh = scanFonts(f.game, "japanese");
    reject([&] {
        (void)saveFontChanges(fresh, {{role(fresh, "gui.button_text_font").key(), "Fonts/test.ttf"}}, true);
    });
    reject([&] {
        (void)saveFontChanges(fresh, {{role(fresh, "gui.text_font").key(), "Fonts/no.ttf"}}, true);
    });
}
void coverageTest() {
    Fixture f;
    auto r = checkFontCoverage(f.font, sampleGlyphUsage("A日😀Z"));
    require(r.required == 4 && r.covered == 3 && r.missing.size() == 1 && r.missing[0].first == 90,
            "Unicode coverage, supplementary glyph");
    writeFile(f.game / "tl/japanese/words.rpy",
              "translate japanese sample_id:\n    # e \"A\"\n    e \"A [player_name] {b}日{/b} [[ {{\\n\"\n");
    auto usage = glyphUsage(scan(f.game, "japanese"), "dialogue");
    require(usage.contains(0x41) && usage.contains(0x65e5) && usage.contains('[') && usage.contains('{') &&
                !usage.contains('p') && !usage.contains('b'),
            "exclude markup and preserve escapes");
    auto p = renderFontPreview(f.font, "A日😀", 30);
#ifdef STUDIO_HAS_FREETYPE
    require(p.width > 0 && p.height > 0 && p.rgb.size() == std::size_t(p.width) * p.height * 3,
            "FreeType preview");
    require(std::ranges::any_of(p.rgb,
                                [](auto x) {
                                    return x < 250;
                                }),
            "preview has nonwhite pixels");
#else
    require(p.rgb.empty() && !p.note.empty(), "honest preview fallback");
#endif
    auto broken = f.game / "bad.ttf";
    writeFile(broken, "not a font");
    reject([&] {
        (void)checkFontCoverage(broken, {});
    });
}
void importCreateCopyTest() {
    Fixture f;
    auto ext = fromUtf8(STUDIO_TEST_FONT_PATH);
    auto imported = importFont(f.game, ext);
    require(imported.starts_with("studio_fonts/"), "imported resource");
    require(resolveFontResource(f.game, "japanese", imported).available(), "import resolved");
    require(importFont(f.game, ext) == imported, "identical import reuses file");
    auto dir = f.game / "tl/german";
    fs::create_directories(dir);
    writeFile(
        dir / "style.rpy",
        "translate german python:\n    gui.text_font = \"Fonts/second.ttf\"\n    gui.button_text_font = gui.text_font\n");
    auto copy = copyFontSettings(scanFonts(f.game, "german"), scanFonts(f.game, "japanese"));
    require(copy.size() == 1 && copy[0].resource == "Fonts/second.ttf", "matched concrete role copy");
    fs::create_directories(f.game / "tl/italian");
    auto fresh = scanFonts(f.game, "italian");
    auto created = createFontStyle(fresh, imported);
    require(fs::is_regular_file(created), "new style file");
    auto it = scanFonts(f.game, "italian");
    require(role(it, "gui.text_font").value == imported && role(it, "gui.button_text_font").kind == "alias",
            "generated standard roles");
    reject([&] {
        (void)createFontStyle(it, imported);
    });
}
}
int main() {
    try {
        scanTest();
        std::cout << "PASS font definitions, alias and localized resources\n";
        editTest();
        std::cout << "PASS font patch, backup and stale rejection\n";
        coverageTest();
        std::cout << "PASS Unicode coverage, supplementary glyphs, markup and preview mode\n";
        importCreateCopyTest();
        std::cout << "PASS font import, matched copy and safe style template\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
