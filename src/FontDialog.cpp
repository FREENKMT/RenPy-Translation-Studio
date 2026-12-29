#include "FontDialog.hpp"
#include "Fonts.hpp"
#include <wx/wx.h>
#include <wx/listctrl.h>
#include <wx/choicdlg.h>
#include <wx/filedlg.h>
#include <wx/statbmp.h>
#include <wx/statline.h>
#include <wx/image.h>
#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <sstream>

namespace {
using namespace studio;
wxString ui(std::string_view s) {
    return wxString::FromUTF8(s.data(), s.size());
}
std::string utf(const wxString& s) {
    auto b = s.utf8_str();
    return b.data() ? std::string(b.data(), b.length()) : std::string{};
}
fs::path path(const wxString& s) {
    return fromUtf8(utf(s));
}
std::string sampleFor(const std::string& l) {
    if (l == "japanese")
        return "こんにちは、世界！ 日本語のフォントプレビュー";
    if (l == "chinese")
        return "你好，世界！ 中文字体预览";
    if (l == "russian")
        return "Привет, мир! Пример шрифта";
    if (l == "thai")
        return "สวัสดี ตัวอย่างแบบอักษร";
    if (l == "german")
        return "Guten Morgen! Ä Ö Ü ä ö ü ß 123";
    if (l == "french")
        return "Bonjour ! é è ê ç œ 123";
    if (l == "polish")
        return "Dzień dobry! ąćęłńóśźż 123";
    if (l == "czech")
        return "Dobrý den! č ď ě ř š ž 123";
    if (l == "vietnamese")
        return "Xin chào! Tiếng Việt 123";
    return "Hello, world! ABC abc 0123456789";
}
class FontDialog final : public wxDialog {
public:
    FontDialog(wxWindow* parent, const fs::path& game, const std::string& language)
        : wxDialog(parent,
                   wxID_ANY,
                   "Font Manager",
                   wxDefaultPosition,
                   wxSize(1180, 850),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          game_(game), language_(language) {
        SetMinSize(wxSize(930, 740));
        auto* root = new wxBoxSizer(wxVERTICAL);
        SetSizer(root);
        auto* head = new wxBoxSizer(wxHORIZONTAL);
        auto* title = new wxStaticText(this, wxID_ANY, "Font Manager");
        auto f = title->GetFont();
        f.SetPointSize(f.GetPointSize() + 6);
        f.SetWeight(wxFONTWEIGHT_BOLD);
        title->SetFont(f);
        head->Add(title, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 14);
        head->Add(new wxStaticText(this, wxID_ANY, "Language"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
        langs_ = new wxChoice(this, wxID_ANY);
        for (auto& l : languages(game_))
            langs_->Append(ui(l));
        langs_->SetStringSelection(ui(language_));
        head->Add(langs_, 0, wxRIGHT, 10);
        head->AddStretchSpacer();
        button(head, "Audit all fonts", [this] {
            auditAll();
        });
        button(head, "Copy language settings…", [this] {
            copySettings();
        });
        button(head, "Create style.rpy…", [this] {
            createStyle();
        });
        root->Add(head, 0, wxEXPAND | wxALL, 10);
        summary_ = new wxStaticText(this, wxID_ANY, "");
        root->Add(summary_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
        list_ =
            new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 245), wxLC_REPORT | wxLC_SINGLE_SEL);
        list_->InsertColumn(0, "Role", wxLIST_FORMAT_LEFT, 215);
        list_->InsertColumn(1, "Configured value", wxLIST_FORMAT_LEFT, 290);
        list_->InsertColumn(2, "Resolved font", wxLIST_FORMAT_LEFT, 260);
        list_->InsertColumn(3, "Status", wxLIST_FORMAT_LEFT, 150);
        list_->InsertColumn(4, "Source", wxLIST_FORMAT_LEFT, 170);
        root->Add(list_, 2, wxEXPAND | wxLEFT | wxRIGHT, 10);
        auto* info = new wxStaticText(
            this,
            wxID_ANY,
            "Aliases and default GUI settings are read-only. Edit their language-specific literal definition instead.");
        root->Add(info, 0, wxEXPAND | wxALL, 10);
        auto* assign = new wxBoxSizer(wxHORIZONTAL);
        assign->Add(
            new wxStaticText(this, wxID_ANY, "Font resource"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
        resource_ = new wxTextCtrl(this, wxID_ANY);
        assign->Add(resource_, 1, wxEXPAND | wxRIGHT, 7);
        button(assign, "Choose project font…", [this] {
            if (auto p = chooseAsset())
                resource_->ChangeValue(ui(*p));
        });
        button(assign, "Import font…", [this] {
            importAsset();
        });
        button(assign, "Stage", [this] {
            stage();
        });
        button(assign, "Revert", [this] {
            revert();
        });
        root->Add(assign, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
        auto* saveRow = new wxBoxSizer(wxHORIZONTAL);
        message_ = new wxStaticText(this, wxID_ANY, "Select a font definition.");
        saveRow->Add(message_, 1, wxALIGN_CENTER_VERTICAL);
        button(saveRow, "Save staged changes", [this] {
            save();
        });
        root->Add(saveRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
        auto* divider = new wxStaticLine(this);
        root->Add(divider, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);
        auto* previewRow = new wxBoxSizer(wxHORIZONTAL);
        sample_ = new wxTextCtrl(this, wxID_ANY, ui(sampleFor(language_)), wxDefaultPosition, wxDefaultSize);
        previewRow->Add(sample_, 1, wxEXPAND | wxRIGHT, 8);
        button(previewRow, "Render preview", [this] {
            preview();
        });
        root->Add(new wxStaticText(this, wxID_ANY, "Font-file preview (sample text)"),
                  0,
                  wxLEFT | wxRIGHT | wxTOP,
                  10);
        root->Add(previewRow, 0, wxEXPAND | wxALL, 10);
        bitmap_ = new wxStaticBitmap(this, wxID_ANY, wxBitmap(1, 1));
        bitmap_->SetMinSize(wxSize(600, 150));
        root->Add(bitmap_, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT, 10);
        previewNote_ = new wxStaticText(
            this, wxID_ANY, "Preview uses FreeType when available; not a Ren'Py layout preview.");
        root->Add(previewNote_, 0, wxEXPAND | wxALL, 10);
        auto* cover = new wxBoxSizer(wxHORIZONTAL);
        cover->Add(
            new wxStaticText(this, wxID_ANY, "Coverage scope"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 7);
        coverageScope_ = new wxChoice(this, wxID_ANY);
        for (auto* s : {"All translated fields", "Dialogues only", "String/UI fields", "Sample text only"})
            coverageScope_->Append(s);
        coverageScope_->SetSelection(0);
        cover->Add(coverageScope_, 0, wxRIGHT, 8);
        button(cover, "Check glyph coverage", [this] {
            coverage();
        });
        cover->AddStretchSpacer();
        button(cover, "Close", [this] {
            if (confirmDiscard())
                EndModal(wxID_CLOSE);
        });
        root->Add(cover, 0, wxEXPAND | wxALL, 10);
        langs_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
            auto next = utf(langs_->GetStringSelection());
            try {
                if (confirmDiscard()) {
                    load(next);
                    sample_->ChangeValue(ui(sampleFor(next)));
                } else
                    langs_->SetStringSelection(ui(language_));
            } catch (const std::exception& e) {
                showError(e.what());
                langs_->SetStringSelection(ui(language_));
            }
        });
        list_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent& e) {
            select(e.GetIndex());
        });
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& e) {
            if (e.CanVeto() && !confirmDiscard()) {
                e.Veto();
                return;
            }
            EndModal(wxID_CLOSE);
        });
        load(language_);
        CentreOnParent();
    }

private:
    fs::path game_;
    std::string language_;
    FontCatalog catalog_;
    std::map<std::string, std::string> pending_;
    std::optional<std::size_t> selected_;
    wxChoice *langs_{}, *coverageScope_{};
    wxListCtrl* list_{};
    wxTextCtrl *resource_{}, *sample_{};
    wxStaticText *summary_{}, *message_{}, *previewNote_{};
    wxStaticBitmap* bitmap_{};
    void button(wxSizer* row, const wxString& caption, std::function<void()> fn) {
        auto* b = new wxButton(this, wxID_ANY, caption);
        row->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        b->Bind(wxEVT_BUTTON, [this, fn = std::move(fn)](wxCommandEvent&) {
            try {
                fn();
            } catch (const std::exception& e) {
                showError(e.what());
            }
        });
    }
    void showError(const std::string& s) {
        wxMessageBox(ui(s), "Font Manager", wxOK | wxICON_WARNING, this);
    }
    void message(const std::string& s) {
        wxMessageBox(ui(s), "Font Manager", wxOK | wxICON_INFORMATION, this);
    }
    bool confirmDiscard() {
        if (pending_.empty())
            return true;
        return wxMessageBox("Discard unsaved font assignments?",
                            "Unsaved font assignments",
                            wxYES_NO | wxNO_DEFAULT | wxICON_WARNING,
                            this) == wxYES;
    }
    void load(const std::string& language) {
        wxBusyCursor busy;
        auto next = scanFonts(game_, language);
        catalog_ = std::move(next);
        language_ = language;
        pending_.clear();
        selected_.reset();
        resource_->ChangeValue("");
        refresh();
    }
    FontAsset effective(const FontBinding& b) const {
        auto p = pending_.find(b.key());
        if (p != pending_.end())
            return resolveFontResource(game_, language_, p->second);
        return resolveFont(catalog_, b);
    }
    void refresh() {
        list_->DeleteAllItems();
        std::size_t missing = 0, local = 0;
        for (std::size_t i = 0; i < catalog_.bindings.size(); ++i) {
            auto& b = catalog_.bindings[i];
            auto asset = effective(b);
            auto pending = pending_.find(b.key());
            if (!b.inherited) {
                ++local;
                if (!asset.available())
                    ++missing;
            }
            std::string configured = pending == pending_.end() ? b.expression : pending->second;
            auto n = list_->InsertItem(static_cast<long>(i), ui(b.role));
            list_->SetItem(n, 1, ui(configured));
            list_->SetItem(
                n,
                2,
                ui(asset.available() ? displayPath(asset.file.lexically_relative(game_)) : asset.resource));
            auto state = pending != pending_.end() ? "Pending"
                         : b.inherited             ? "Base / read-only"
                                                   : asset.status;
            list_->SetItem(n, 3, ui(state));
            list_->SetItem(n, 4, ui(b.file + ":" + std::to_string(b.line)));
        }
        summary_->SetLabel(ui(std::to_string(local) + " language-specific definitions • " +
                              std::to_string(missing) + " unresolved / missing • " +
                              std::to_string(pending_.size()) + " pending"));
        if (selected_ && *selected_ < catalog_.bindings.size()) {
            list_->SetItemState(static_cast<long>(*selected_), wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
            select(static_cast<long>(*selected_));
        } else {
            resource_->ChangeValue("");
            message_->SetLabel("Select a font definition.");
        }
        Layout();
    }
    const FontBinding& selected() const {
        if (!selected_ || *selected_ >= catalog_.bindings.size())
            throw std::runtime_error("Select a font definition.");
        return catalog_.bindings[*selected_];
    }
    void select(long index) {
        if (index < 0 || static_cast<std::size_t>(index) >= catalog_.bindings.size())
            return;
        selected_ = static_cast<std::size_t>(index);
        auto& b = selected();
        auto asset = effective(b);
        auto it = pending_.find(b.key());
        resource_->ChangeValue(ui(it != pending_.end()  ? it->second
                                  : b.kind == "literal" ? b.value
                                  : asset.available()   ? displayPath(asset.file.lexically_relative(game_))
                                                        : ""));
        std::string text = b.inherited           ? "Base GUI definition: read-only."
                           : b.kind == "alias"   ? "Alias: change " + b.value + " instead."
                           : b.kind == "dynamic" ? "Dynamic value: review manually."
                                                 : "Font assignment: " + asset.status + ".";
        message_->SetLabel(ui(text));
    }
    std::optional<std::string> chooseAsset() {
        auto files = listFontAssets(game_);
        if (files.empty()) {
            message("There are no loose project font files. Import a local font first.");
            return {};
        }
        wxArrayString choices;
        for (auto& f : files)
            choices.Add(ui(f));
        wxSingleChoiceDialog dialog(this, "Choose a font asset from game/", "Project fonts", choices);
        if (dialog.ShowModal() != wxID_OK)
            return {};
        return utf(dialog.GetStringSelection());
    }
    void importAsset() {
        wxFileDialog d(this,
                       "Choose local font",
                       "",
                       "",
                       "Font files (*.ttf;*.otf;*.ttc;*.otc)|*.ttf;*.otf;*.ttc;*.otc",
                       wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (d.ShowModal() != wxID_OK)
            return;
        if (wxMessageBox(
                "Copy this font into game/studio_fonts/? Ensure you have permission to use and distribute it with the game. Existing files are not overwritten.",
                "Import font",
                wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION,
                this) != wxYES)
            return;
        auto value = importFont(game_, path(d.GetPath()));
        resource_->ChangeValue(ui(value));
        message("Font copied: " + value + "\nStage a supported language-specific assignment to use it.");
    }
    void stage() {
        auto& b = selected();
        auto value = utf(resource_->GetValue());
        if (b.inherited || b.kind != "literal")
            throw std::runtime_error(
                "Edit a language-specific literal definition, not an alias or base setting.");
        // Validate through core including ambiguity, replacement path and stale bytes.
        auto proposed = std::vector<FontChange>{{b.key(), value}};
        (void)saveFontChanges(catalog_, proposed, false);
        if (value == b.value)
            pending_.erase(b.key());
        else
            pending_[b.key()] = value;
        refresh();
    }
    void revert() {
        auto& b = selected();
        pending_.erase(b.key());
        refresh();
    }
    void save() {
        if (pending_.empty()) {
            message("No staged changes.");
            return;
        }
        std::vector<FontChange> changes;
        for (auto& [key, value] : pending_)
            changes.push_back({key, value});
        auto r = saveFontChanges(catalog_, changes, false);
        if (wxMessageBox(ui("Write " + std::to_string(r.bindings) + " font definitions in " +
                            std::to_string(r.files) + " files? Backup will be created."),
                         "Save fonts",
                         wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION,
                         this) != wxYES)
            return;
        auto done = saveFontChanges(catalog_, changes, true);
        load(language_);
        message("Saved. Backup: " + displayPath(done.backup));
    }
    void copySettings() {
        auto available = languages(game_);
        wxArrayString choices;
        for (auto& l : available)
            if (l != language_)
                choices.Add(ui(l));
        if (choices.empty())
            throw std::runtime_error("No other languages available.");
        wxSingleChoiceDialog d(this,
                               "Select source language; matched existing literal roles only.",
                               "Copy font definitions",
                               choices);
        if (d.ShowModal() != wxID_OK)
            return;
        auto source = scanFonts(game_, utf(d.GetStringSelection()));
        auto changes = copyFontSettings(source, catalog_);
        if (changes.empty()) {
            message("No matching concrete font definitions with accessible assets.");
            return;
        }
        if (wxMessageBox(ui("Stage " + std::to_string(changes.size()) +
                            " matched font assignments? Aliases and dynamic settings will be preserved."),
                         "Copy font settings",
                         wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION,
                         this) != wxYES)
            return;
        for (auto& c : changes)
            pending_[c.key] = c.resource;
        refresh();
    }
    void createStyle() {
        if (!pending_.empty())
            throw std::runtime_error("Save or revert staged changes first.");
        auto file = chooseAsset();
        if (!file)
            return;
        if (wxMessageBox(
                "Create a default language-specific style.rpy using this font for standard text roles? Existing translation style files will not be overwritten. Project-specific roles may still need review.",
                "New font style",
                wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION,
                this) != wxYES)
            return;
        auto p = createFontStyle(catalog_, *file);
        load(language_);
        message("Created: " + displayPath(p));
    }
    FontAsset currentAsset() {
        // A manually chosen or imported resource can be previewed even before assignment.
        auto value = utf(resource_->GetValue());
        auto r = resolveFontResource(game_, language_, value);
        if (r.available())
            return r;
        if (value.empty() && selected_) {
            auto e = effective(selected());
            if (e.available())
                return e;
        }
        throw std::runtime_error("Choose an existing, readable font resource. " + r.status);
    }
    void preview() {
        auto asset = currentAsset();
        auto result = renderFontPreview(asset.file, utf(sample_->GetValue()), 30);
        previewNote_->SetLabel(ui(result.note));
        if (!result.rgb.empty()) {
            wxImage image(static_cast<int>(result.width), static_cast<int>(result.height));
            std::copy(result.rgb.begin(), result.rgb.end(), image.GetData());
            bitmap_->SetBitmap(wxBitmap(image));
        } else
            bitmap_->SetBitmap(wxBitmap(1, 1));
        Layout();
    }
    void report(const wxString& title, const std::string& body) {
        wxDialog dialog(this,
                        wxID_ANY,
                        title,
                        wxDefaultPosition,
                        wxSize(850, 580),
                        wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
        auto* s = new wxBoxSizer(wxVERTICAL);
        auto* text = new wxTextCtrl(&dialog,
                                    wxID_ANY,
                                    ui(body),
                                    wxDefaultPosition,
                                    wxDefaultSize,
                                    wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP);
        s->Add(text, 1, wxEXPAND | wxALL, 10);
        s->Add(dialog.CreateButtonSizer(wxOK), 0, wxEXPAND | wxALL, 10);
        dialog.SetSizer(s);
        dialog.CentreOnParent();
        dialog.ShowModal();
    }
    void coverage() {
        auto asset = currentAsset();
        wxBusyCursor busy;
        auto scope = coverageScope_->GetSelection();
        GlyphUsage usage;
        if (scope == 3)
            usage = sampleGlyphUsage(utf(sample_->GetValue()));
        else
            usage = glyphUsage(scan(game_, language_),
                               scope == 1   ? "dialogue"
                               : scope == 2 ? "string"
                                            : "all");
        auto r = checkFontCoverage(asset.file, usage);
        std::ostringstream s;
        s << r.name << "\n"
          << r.backend << "\n"
          << displayPath(asset.file.lexically_relative(game_)) << "\n\n"
          << r.covered << " / " << r.required << " distinct Unicode characters covered. " << r.missing.size()
          << " missing.\n"
          << "Coverage is a single-font check, not a guarantee of correct shaping, fallback, inline fonts or game layout.\n\n";
        if (r.required == 0)
            s << "No supported translated text was available for the selected scope.\n";
        for (auto& [cp, n] : r.missing)
            s << glyphLabel(cp) << "  × " << n << "\n";
        report("Glyph coverage", s.str());
    }
    void auditAll() {
        wxBusyCursor busy;
        std::ostringstream s;
        for (auto& lang : languages(game_)) {
            auto c = scanFonts(game_, lang);
            std::size_t local = 0, found = 0;
            for (auto& b : c.bindings)
                if (!b.inherited) {
                    ++local;
                    if (resolveFont(c, b).available())
                        ++found;
                }
            s << lang << ": " << found << " / " << local
              << " explicit definitions resolve to loose font files.\n";
            for (auto& b : c.bindings)
                if (!b.inherited) {
                    auto a = resolveFont(c, b);
                    if (!a.available())
                        s << "    " << b.role << ": " << a.status << " (" << a.resource << ")\n";
                }
            for (auto& n : c.notes)
                s << "    " << n << "\n";
        }
        s << "\nFiles inside Ren'Py archives or loaded via custom resource paths may not be visible to Studio.";
        report("Font audit", s.str());
    }
};
}
void openFontManager(wxWindow* parent, const studio::fs::path& game, const std::string& language) {
    FontDialog dialog(parent, game, language);
    dialog.ShowModal();
}
