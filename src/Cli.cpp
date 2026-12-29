#include "Studio.hpp"
#include "Fonts.hpp"
#include <iostream>
#include <iomanip>
#include <stdexcept>
using namespace studio;
namespace {
void audit(const Catalog& c) {
    auto n = counts(c);
    std::cout << std::left << std::setw(15) << c.language << " entries " << std::setw(7) << n.entries
              << " empty " << std::setw(6) << n.empty << " identical " << std::setw(6) << n.identical
              << " token issues " << std::setw(6) << n.invalid << " notes " << n.notes << '\n';
}
void usage() {
    std::cout << "Ren'Py Translation Studio CLI\n"
                 "  audit PROJECT [LANGUAGE]\n"
                 "  details PROJECT LANGUAGE\n"
                 "  export PROJECT LANGUAGE FILE.csv [missing|all|empty|issues]\n"
                 "  export-detailed PROJECT LANGUAGE FILE.csv [missing|all|empty|issues]\n"
                 "  import PROJECT LANGUAGE FILE.csv [--apply]\n"
                 "  snapshot PROJECT LANGUAGE\n"
                 "  delta PROJECT LANGUAGE FILE.csv\n"
                 "  sdk PROJECT SDK_DIRECTORY LANGUAGE [--count | --delta DIRECTORY]\n"
                 "  fonts PROJECT [LANGUAGE]\n"
                 "  font-coverage PROJECT LANGUAGE RESOURCE [all|dialogue|string]\n"
                 "  font-import PROJECT LOCAL_FONT\n";
}
}
int main(int argc, char** argv) {
    try {
        if (argc < 3) {
            usage();
            return argc < 2 ? 0 : 1;
        }
        std::string command = argv[1];
        auto game = findGame(fromUtf8(argv[2]));
        if (command == "audit" && argc == 3) {
            for (auto& l : languages(game))
                audit(scan(game, l));
            return 0;
        }
        if (command == "fonts") {
            auto langs = argc >= 4 ? std::vector<std::string>{argv[3]} : languages(game);
            for (auto& l : langs) {
                auto c = scanFonts(game, l);
                std::size_t local = 0, found = 0;
                for (auto& f : c.bindings)
                    if (!f.inherited) {
                        ++local;
                        if (resolveFont(c, f).available())
                            ++found;
                    }
                std::cout << l << ": " << found << "/" << local << " local definitions resolved.\n";
                if (argc >= 4)
                    for (auto& f : c.bindings) {
                        auto a = resolveFont(c, f);
                        std::cout << "  " << f.role << " = " << f.expression << " | " << a.status << " | "
                                  << a.resource << (f.inherited ? " (base)" : "") << '\n';
                    }
            }
            return 0;
        }
        if (command == "font-import" && argc == 4) {
            std::cout << importFont(game, fromUtf8(argv[3])) << '\n';
            return 0;
        }
        if (command == "font-coverage" && argc >= 5 && argc <= 6) {
            std::string l = argv[3];
            auto asset = resolveFontResource(game, l, argv[4]);
            if (!asset.available())
                throw std::runtime_error(asset.status);
            auto result =
                checkFontCoverage(asset.file, glyphUsage(scan(game, l), argc == 6 ? argv[5] : "all"));
            std::cout << result.name << " (" << result.backend << "): " << result.covered << "/"
                      << result.required << " covered.\n";
            for (auto& [cp, n] : result.missing)
                std::cout << glyphLabel(cp) << " x " << n << '\n';
            return 0;
        }
        if (command == "sdk") {
            if (argc < 5 || argc > 7)
                throw std::runtime_error("Specify SDK directory and language.");
            bool count = argc == 6 && std::string(argv[5]) == "--count";
            std::optional<fs::path> delta;
            if (argc == 7 && std::string(argv[5]) == "--delta")
                delta = fromUtf8(argv[6]);
            if (argc > 5 && !count && !delta)
                throw std::runtime_error("Invalid SDK argument.");
            auto r = runSdk(game, fromUtf8(argv[3]), argv[4], count, delta);
            if (!r.backup.empty())
                std::cout << "Backup: " << displayPath(r.backup) << '\n';
            std::cout << r.log;
            if (r.delta)
                std::cout << "New or source-changed fields exported: " << *r.delta << '\n';
            return r.exitCode;
        }
        if (argc < 4)
            throw std::runtime_error("Specify a language.");
        auto c = scan(game, argv[3]);
        if (command == "audit") {
            audit(c);
        } else if (command == "details") {
            audit(c);
            for (auto& n : c.notes)
                std::cout << n << '\n';
        } else if ((command == "export" || command == "export-detailed") && argc >= 5 && argc <= 6) {
            auto n = command == "export"
                         ? exportTranslatorCsv(c, fromUtf8(argv[4]), argc == 6 ? argv[5] : "missing")
                         : exportCsv(c, fromUtf8(argv[4]), argc == 6 ? argv[5] : "missing");
            std::cout << n << " exported fields.\n";
        } else if (command == "import" && argc >= 5 && argc <= 6) {
            bool write = argc == 6 && std::string(argv[5]) == "--apply";
            if (argc == 6 && !write)
                throw std::runtime_error("Unknown flag.");
            auto r = apply(c, readChanges(c, fromUtf8(argv[4])), write);
            std::cout << (write ? "Applied " : "Validated ") << r.entries << " changes in " << r.files
                      << " files.\n";
            if (!r.backup.empty())
                std::cout << "Backup: " << displayPath(r.backup) << '\n';
        } else if (command == "snapshot") {
            saveSnapshot(c);
            std::cout << "Baseline saved: " << displayPath(snapshotPath(c)) << '\n';
        } else if (command == "delta" && argc == 5) {
            auto diff = compare(c);
            auto keys = diff.added;
            keys.insert(diff.changed.begin(), diff.changed.end());
            auto n = exportTranslatorCsv(c, fromUtf8(argv[4]), "all", &keys);
            std::cout << n << " new or source-changed fields; " << diff.removed.size()
                      << " removed fields.\n";
        } else {
            usage();
            return 1;
        }
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
