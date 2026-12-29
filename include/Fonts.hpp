#pragma once
#include "Studio.hpp"
#include <cstdint>
namespace studio {
struct FontBinding {
    std::string file, role, expression, value;
    std::size_t line{}, begin{}, end{};
    char quote{};
    bool inherited{};
    std::string kind; // literal, alias, dynamic
    [[nodiscard]] std::string key() const;
};
struct FontCatalog {
    fs::path game;
    std::string language;
    std::vector<FontBinding> bindings;
    std::map<std::string, std::string> files;
    std::vector<std::string> notes;
};
struct FontAsset {
    fs::path file;
    std::string resource, status;
    [[nodiscard]] bool available() const {
        return status == "found";
    }
};
struct FontChange {
    std::string key, resource;
};
struct FontResult {
    std::size_t bindings{}, files{};
    fs::path backup;
};
using GlyphUsage = std::map<std::uint32_t, std::size_t>;
struct FontCoverage {
    std::string backend, name;
    std::size_t required{}, covered{};
    std::vector<std::pair<std::uint32_t, std::size_t>> missing;
};
struct FontPreview {
    unsigned width{}, height{};
    std::vector<unsigned char> rgb;
    std::string note;
};
[[nodiscard]] FontCatalog scanFonts(const fs::path&, const std::string&);
[[nodiscard]] FontAsset resolveFont(const FontCatalog&, const FontBinding&);
[[nodiscard]] FontAsset
resolveFontResource(const fs::path& game, const std::string& lang, std::string_view resource);
[[nodiscard]] std::vector<std::string> listFontAssets(const fs::path& game);
[[nodiscard]] std::vector<FontChange> copyFontSettings(const FontCatalog& from, const FontCatalog& to);
[[nodiscard]] FontResult saveFontChanges(const FontCatalog&, const std::vector<FontChange>&, bool apply);
[[nodiscard]] std::string importFont(const fs::path& game, const fs::path& localFont);
[[nodiscard]] fs::path createFontStyle(const FontCatalog&, const std::string& resource);
[[nodiscard]] GlyphUsage glyphUsage(const Catalog&, std::string_view scope = "all");
[[nodiscard]] GlyphUsage sampleGlyphUsage(std::string_view);
[[nodiscard]] FontCoverage checkFontCoverage(const fs::path&, const GlyphUsage&);
[[nodiscard]] FontPreview
renderFontPreview(const fs::path&, std::string_view sample, unsigned pixelSize = 30);
[[nodiscard]] std::string glyphLabel(std::uint32_t cp);
}
