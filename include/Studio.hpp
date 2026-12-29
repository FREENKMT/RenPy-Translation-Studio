#pragma once
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <string_view>
#include <cstddef>

namespace studio {
namespace fs = std::filesystem;
struct Entry {
    std::string file, kind, id, source, target;
    unsigned part{};
    std::size_t begin{}, end{}; // entire literal, byte offsets
    char quote{'"'};
    [[nodiscard]] std::string key() const;
    [[nodiscard]] std::string status() const;
};
struct Catalog {
    fs::path game, folder;
    std::string language;
    std::vector<Entry> entries;
    std::map<std::string, std::string> files;
    std::vector<std::string> notes;
};
struct Counts {
    std::size_t entries{}, empty{}, identical{}, translated{}, emptySource{}, invalid{}, notes{};
};
struct Change {
    std::string key, value;
};
struct ApplyResult {
    std::size_t entries{}, files{};
    fs::path backup;
};
using Table = std::vector<std::vector<std::string>>;
struct Comparison {
    std::set<std::string> added, changed, removed;
};
using Reviews = std::map<std::string, std::pair<std::string, std::string>>;
[[nodiscard]] Reviews loadReviews(const Catalog&);
[[nodiscard]] bool isReviewed(const Entry&, const Reviews&);
void setReviewed(const Catalog&, const Entry&, bool);

[[nodiscard]] fs::path findGame(const fs::path&);
[[nodiscard]] std::vector<std::string> languages(const fs::path&);
[[nodiscard]] bool validLanguage(std::string_view);
[[nodiscard]] Catalog scan(const fs::path&, const std::string&);
[[nodiscard]] Counts counts(const Catalog&);
[[nodiscard]] std::optional<std::string> validate(const Entry&, std::string_view value);
[[nodiscard]] std::map<std::string, std::vector<std::string>> memory(const Catalog&);
[[nodiscard]] std::vector<std::string> suggest(const Entry&,
                                               const std::map<std::string, std::vector<std::string>>&);
[[nodiscard]] Table readCsv(const fs::path&);
void writeCsv(const fs::path&, const Table&, bool overwrite = false);
[[nodiscard]] std::size_t exportCsv(const Catalog&,
                                    const fs::path&,
                                    const std::string& filter = "missing",
                                    const std::set<std::string>* keys = nullptr);
[[nodiscard]] std::size_t exportTranslatorCsv(const Catalog&,
                                              const fs::path&,
                                              const std::string& filter = "missing",
                                              const std::set<std::string>* keys = nullptr);
[[nodiscard]] std::vector<Change> readChanges(const Catalog&, const fs::path&);
[[nodiscard]] ApplyResult apply(const Catalog&, const std::vector<Change>&, bool write);
[[nodiscard]] fs::path snapshotPath(const Catalog&);
void saveSnapshot(const Catalog&);
[[nodiscard]] Comparison compare(const Catalog&);
[[nodiscard]] fs::path backupFiles(const fs::path& game, const std::vector<fs::path>&);
struct SdkResult {
    int exitCode{};
    fs::path backup;
    std::string log;
    std::optional<std::size_t> delta;
};
[[nodiscard]] SdkResult runSdk(const fs::path& game,
                               const fs::path& sdk,
                               const std::string& language,
                               bool count,
                               const std::optional<fs::path>& deltaDir = {});
[[nodiscard]] std::string readFile(const fs::path&);
void writeFile(const fs::path&, std::string_view);
void writeFileAtomic(const fs::path&, std::string_view);
std::string displayPath(const fs::path&);
fs::path fromUtf8(std::string_view);
}
