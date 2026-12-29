#include "Studio.hpp"
#include "FontDialog.hpp"
#include <wx/wx.h>
#include <wx/listctrl.h>
#include <wx/splitter.h>
#include <wx/filedlg.h>
#include <wx/dirdlg.h>
#include <wx/choicdlg.h>
#include <wx/textdlg.h>
#include <wx/statline.h>
#include <algorithm>
#include <functional>
#include <thread>
#include <sstream>
#include <cctype>
#include <fstream>
#include <memory>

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
wxString uiPath(const fs::path& p) {
    return ui(displayPath(p));
}
std::string lower(std::string s) {
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string compact(std::string s) {
    if (s.size() <= 160)
        return s;
    std::size_t end = 160;
    while (end > 0 && (static_cast<unsigned char>(s[end]) & 0xc0) == 0x80)
        --end;
    return s.substr(0, end) + "...";
}
wxString report(const Counts& n) {
    std::ostringstream s;
    s << n.entries << " fields   •   " << n.empty << " empty   •   " << n.identical << " identical   •   "
      << n.invalid << " tag issues   •   " << n.notes << " review notes";
    return ui(s.str());
}

class EntryList final : public wxListCtrl {
public:
    using Getter = std::function<wxString(long, long)>;
    EntryList(wxWindow* parent, Getter get)
        : wxListCtrl(parent,
                     wxID_ANY,
                     wxDefaultPosition,
                     wxDefaultSize,
                     wxLC_REPORT | wxLC_VIRTUAL | wxLC_SINGLE_SEL),
          getter_(std::move(get)) {
        InsertColumn(0, "State", wxLIST_FORMAT_LEFT, 108);
        InsertColumn(1, "Original", wxLIST_FORMAT_LEFT, 260);
        InsertColumn(2, "Translation", wxLIST_FORMAT_LEFT, 260);
        InsertColumn(3, "File", wxLIST_FORMAT_LEFT, 190);
    }

protected:
    wxString OnGetItemText(long item, long col) const override {
        return getter_(item, col);
    }

private:
    Getter getter_;
};

class StudioFrame final : public wxFrame {
public:
    StudioFrame()
        : wxFrame(nullptr, wxID_ANY, "Ren'Py Translation Studio", wxDefaultPosition, wxSize(1330, 820)) {
        SetMinSize(wxSize(1080, 650));
        auto* panel = new wxPanel(this);
        panel_ = panel;
        auto* root = new wxBoxSizer(wxVERTICAL);
        panel->SetSizer(root);
        auto* title = new wxStaticText(panel, wxID_ANY, "Ren'Py Translation Studio");
        auto font = title->GetFont();
        font.SetPointSize(font.GetPointSize() + 7);
        font.SetWeight(wxFONTWEIGHT_BOLD);
        title->SetFont(font);
        auto* top = new wxBoxSizer(wxHORIZONTAL);
        top->Add(title, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 14);
        projectLabel_ = new wxStaticText(
            panel, wxID_ANY, "No project open", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
        top->Add(projectLabel_, 1, wxALIGN_CENTER_VERTICAL);
        button(panel, top, "Open project…", [this] {
            openProject();
        });
        button(panel, top, "Select SDK…", [this] {
            chooseSdk();
        });
        button(panel, top, "Fonts…", [this] {
            ensure();
            openFontManager(this, game_, catalog_->language);
        });
        root->Add(top, 0, wxEXPAND | wxALL, 12);
        auto* controls = new wxBoxSizer(wxHORIZONTAL);
        controls->Add(new wxStaticText(panel, wxID_ANY, "Language"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 7);
        lang_ = new wxChoice(panel, wxID_ANY);
        controls->Add(lang_, 0, wxRIGHT, 9);
        lang_->SetMinSize(wxSize(125, -1));
        lang_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
            auto requested = utf(lang_->GetStringSelection());
            try {
                if (discard())
                    load(requested);
                else
                    selectLang();
            } catch (const std::exception& e) {
                msg(e.what());
                selectLang();
            }
        });
        button(panel, controls, "Reload", [this] {
            ensure();
            if (discard())
                load(catalog_->language);
        });
        button(panel, controls, "Audit all", [this] {
            auditAll();
        });
        button(panel, controls, "Review notes", [this] {
            showNotes();
        });
        button(panel, controls, "Save baseline", [this] {
            baseline();
        });
        button(panel, controls, "Changes", [this] {
            showDelta();
        });
        controls->AddStretchSpacer();
        root->Add(controls, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);
        auto* sdkbar = new wxBoxSizer(wxHORIZONTAL);
        sdkLabel_ = new wxStaticText(panel, wxID_ANY, "SDK not selected");
        sdkbar->Add(sdkLabel_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
        button(panel, sdkbar, "Count missing", [this] {
            sdkRun(0);
        });
        button(panel, sdkbar, "Sync + delta", [this] {
            sdkRun(1);
        });
        button(panel, sdkbar, "Sync all + delta", [this] {
            sdkRun(2);
        });
        button(panel, sdkbar, "New language…", [this] {
            sdkRun(3);
        });
        root->Add(sdkbar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);
        auto* divider = new wxStaticLine(panel);
        root->Add(divider, 0, wxEXPAND);
        auto* split = new wxSplitterWindow(
            panel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3D);
        auto* left = new wxPanel(split);
        auto* leftSizer = new wxBoxSizer(wxVERTICAL);
        left->SetSizer(leftSizer);
        auto* filters = new wxBoxSizer(wxHORIZONTAL);
        search_ = new wxTextCtrl(left, wxID_ANY);
        search_->SetHint("Search original, translation, file or ID");
        filters->Add(search_, 1, wxEXPAND | wxRIGHT, 7);
        filter_ = new wxChoice(left, wxID_ANY);
        for (auto* s : {"All fields",
                        "Empty + identical",
                        "Empty only",
                        "Tag issues",
                        "New / changed",
                        "Pending edits",
                        "Reviewed"})
            filter_->Append(s);
        filter_->SetSelection(0);
        filters->Add(filter_, 0, wxEXPAND);
        leftSizer->Add(filters, 0, wxEXPAND | wxALL, 8);
        list_ = new EntryList(left, [this](long n, long c) {
            return cell(n, c);
        });
        leftSizer->Add(list_, 1, wxEXPAND | wxLEFT | wxRIGHT, 8);
        auto* listBottom = new wxBoxSizer(wxHORIZONTAL);
        button(left, listBottom, "Export CSV…", [this] {
            exportRows(false);
        });
        button(left, listBottom, "Detailed CSV…", [this] {
            exportRows(true);
        });
        button(left, listBottom, "Import CSV…", [this] {
            importRows();
        });
        listBottom->AddStretchSpacer();
        viewLabel_ = new wxStaticText(left, wxID_ANY, "0 fields");
        listBottom->Add(viewLabel_, 0, wxALIGN_CENTER_VERTICAL);
        leftSizer->Add(listBottom, 0, wxEXPAND | wxALL, 8);
        auto* right = new wxPanel(split);
        auto* editor = new wxBoxSizer(wxVERTICAL);
        right->SetSizer(editor);
        auto* h = new wxStaticText(right, wxID_ANY, "Translation editor");
        auto hf = h->GetFont();
        hf.SetPointSize(hf.GetPointSize() + 3);
        hf.SetWeight(wxFONTWEIGHT_BOLD);
        h->SetFont(hf);
        editor->Add(h, 0, wxTOP | wxLEFT | wxRIGHT, 10);
        entryLabel_ = new wxStaticText(right,
                                       wxID_ANY,
                                       "Select an entry from the list.",
                                       wxDefaultPosition,
                                       wxDefaultSize,
                                       wxST_ELLIPSIZE_MIDDLE);
        editor->Add(entryLabel_, 0, wxEXPAND | wxALL, 10);
        source_ = editorBox(right, editor, "Original (English)", true);
        current_ = editorBox(right, editor, "Current translation", true);
        edit_ = editorBox(right, editor, "Edit translation", false);
        auto* memoryLine = new wxBoxSizer(wxHORIZONTAL);
        suggestions_ = new wxChoice(right, wxID_ANY);
        memoryLine->Add(suggestions_, 1, wxEXPAND | wxRIGHT, 8);
        button(right, memoryLine, "Use suggestion", [this] {
            if (suggestions_->GetSelection() != wxNOT_FOUND)
                edit_->ChangeValue(ui(suggested_.at(static_cast<std::size_t>(suggestions_->GetSelection()))));
            validateEditor();
        });
        editor->Add(new wxStaticText(right, wxID_ANY, "Translation memory (exact matches)"),
                    0,
                    wxLEFT | wxRIGHT | wxTOP,
                    10);
        editor->Add(memoryLine, 0, wxEXPAND | wxALL, 10);
        validation_ = new wxStaticText(right, wxID_ANY, "");
        editor->Add(validation_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
        auto* editButtons = new wxBoxSizer(wxHORIZONTAL);
        button(right, editButtons, "Stage edit", [this] {
            stage();
        });
        button(right, editButtons, "Revert", [this] {
            revert();
        });
        button(right, editButtons, "Save pending", [this] {
            saveStaged();
        });
        editor->Add(editButtons, 0, wxEXPAND | wxALL, 10);
        auto* reviewButtons = new wxBoxSizer(wxHORIZONTAL);
        button(right, reviewButtons, "Mark reviewed", [this] {
            review(true);
        });
        button(right, reviewButtons, "Remove review", [this] {
            review(false);
        });
        editor->Add(reviewButtons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
        split->SetMinimumPaneSize(300);
        split->SplitVertically(left, right, 800);
        root->Add(split, 1, wxEXPAND);
        status_ = CreateStatusBar(2);
        int widths[] = {-1, 190};
        status_->SetStatusWidths(2, widths);
        status_->SetStatusText("Open the original Ren'Py project or an extracted copy.");
        search_->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            refresh();
        });
        filter_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
            refresh();
        });
        list_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent& e) {
            selectEntry(e.GetIndex());
        });
        edit_->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            validateEditor();
        });
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& e) {
            if (running_) {
                if (e.CanVeto())
                    e.Veto();
                msg("Wait for the Ren'Py SDK operation to finish.");
                return;
            }
            if (e.CanVeto() && !discard()) {
                e.Veto();
                return;
            }
            e.Skip();
        });
        Centre();
        updateStatus();
    }

private:
    fs::path game_, sdk_;
    std::optional<Catalog> catalog_;
    Counts cachedCounts_{};
    wxPanel* panel_{};
    std::optional<Comparison> changes_;
    std::map<std::string, std::vector<std::string>> memory_;
    Reviews reviews_;
    std::map<std::string, std::string> staged_;
    std::vector<std::size_t> visible_;
    std::vector<std::string> suggested_;
    std::optional<std::size_t> selected_;
    wxStaticText *projectLabel_{}, *sdkLabel_{}, *viewLabel_{}, *entryLabel_{}, *validation_{};
    wxChoice *lang_{}, *filter_{}, *suggestions_{};
    wxTextCtrl *search_{}, *source_{}, *current_{}, *edit_{};
    EntryList* list_{};
    wxStatusBar* status_{};
    bool running_{false};
    std::thread worker_;

    void msg(const std::string& s) {
        wxMessageBox(ui(s), "Translation Studio", wxOK | wxICON_INFORMATION, this);
    }
    void button(wxWindow* parent, wxSizer* bar, const wxString& label, std::function<void()> action) {
        auto* b = new wxButton(parent, wxID_ANY, label);
        bar->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        b->Bind(wxEVT_BUTTON, [this, a = std::move(action)](wxCommandEvent&) {
            if (running_) {
                msg("SDK operation is still running.");
                return;
            }
            try {
                a();
            } catch (const std::exception& ex) {
                msg(ex.what());
            }
        });
    }
    wxTextCtrl* editorBox(wxWindow* parent, wxSizer* s, const wxString& label, bool readOnly) {
        s->Add(new wxStaticText(parent, wxID_ANY, label), 0, wxTOP | wxLEFT | wxRIGHT, 10);
        long style = wxTE_MULTILINE | (readOnly ? wxTE_READONLY : 0);
        auto* t = new wxTextCtrl(parent, wxID_ANY, "", wxDefaultPosition, wxSize(-1, 74), style);
        s->Add(t, 1, wxEXPAND | wxALL, 10);
        return t;
    }
    void ensure() {
        if (!catalog_)
            throw std::runtime_error("Open a project and select a language first.");
    }
    bool discard() {
        if (staged_.empty() && !dirty())
            return true;
        return wxMessageBox("Discard unsaved translation edits?",
                            "Unsaved edits",
                            wxYES_NO | wxNO_DEFAULT | wxICON_WARNING,
                            this) == wxYES;
    }
    bool dirty() const {
        if (!catalog_ || !selected_ || !edit_)
            return false;
        auto& e = catalog_->entries.at(*selected_);
        auto it = staged_.find(e.key());
        auto value = it == staged_.end() ? e.target : it->second;
        return utf(edit_->GetValue()) != value;
    }
    void chooseSdk() {
        wxDirDialog d(this, "Select Ren'Py SDK folder");
        if (d.ShowModal() != wxID_OK)
            return;
        sdk_ = path(d.GetPath());
        sdkLabel_->SetLabel("SDK: " + uiPath(sdk_.filename()));
        Layout();
    }
    void openProject() {
        if (!discard())
            return;
        wxDirDialog d(this, "Select Ren'Py project or game folder");
        if (d.ShowModal() != wxID_OK)
            return;
        auto next = findGame(path(d.GetPath()));
        auto options = languages(next);
        catalog_.reset();
        selected_.reset();
        staged_.clear();
        changes_.reset();
        memory_.clear();
        reviews_.clear();
        game_ = next;
        projectLabel_->SetLabel(uiPath(game_.parent_path().filename()));
        projectLabel_->SetToolTip(uiPath(game_));
        lang_->Clear();
        for (auto& l : options)
            lang_->Append(ui(l));
        if (!options.empty()) {
            lang_->SetSelection(0);
            load(options.front());
        } else {
            refresh();
            msg("No language folders found. If this is the original project, SDK can generate a new language.");
        }
    }
    void selectLang() {
        if (catalog_)
            lang_->SetStringSelection(ui(catalog_->language));
    }
    void load(const std::string& l) {
        wxBusyCursor busy;
        auto next = scan(game_, l);
        auto mem = memory(next);
        auto reviews = loadReviews(next);
        std::optional<Comparison> cmp;
        if (fs::is_regular_file(snapshotPath(next)))
            cmp = compare(next);
        cachedCounts_ = counts(next);
        catalog_ = std::move(next);
        memory_ = std::move(mem);
        reviews_ = std::move(reviews);
        changes_ = std::move(cmp);
        selected_.reset();
        staged_.clear();
        selectLang();
        refresh();
    }
    void updateStatus() {
        if (status_) {
            status_->SetStatusText(catalog_ ? report(cachedCounts_) : ui("No language loaded."), 0);
            status_->SetStatusText(ui(std::to_string(staged_.size()) + " pending edits"), 1);
        }
    }
    wxString cell(long row, long col) const {
        if (!catalog_ || row < 0 || static_cast<std::size_t>(row) >= visible_.size())
            return "";
        auto& e = catalog_->entries.at(visible_[static_cast<std::size_t>(row)]);
        auto key = e.key();
        auto it = staged_.find(key);
        if (col == 0) {
            if (it != staged_.end())
                return "Pending";
            if (isReviewed(e, reviews_))
                return "Reviewed";
            if (changes_ && changes_->added.contains(key))
                return "New";
            if (changes_ && changes_->changed.contains(key))
                return "Source changed";
            if (e.status() == "translated" && validate(e, e.target))
                return "Tag issue";
            return ui(e.status());
        }
        if (col == 1)
            return ui(compact(e.source));
        if (col == 2)
            return ui(compact(it == staged_.end() ? e.target : it->second));
        return ui(e.file);
    }
    void clearEditor() {
        selected_.reset();
        entryLabel_->SetLabel("Select an entry from the list.");
        source_->ChangeValue("");
        current_->ChangeValue("");
        edit_->ChangeValue("");
        suggestions_->Clear();
        suggested_.clear();
        validation_->SetLabel("");
    }
    void refresh() {
        if (!list_)
            return;
        // Don't silently discard text: stage it explicitly before changing filters.
        if (dirty() && catalog_ && selected_) {
            auto& e = catalog_->entries[*selected_];
            auto v = utf(edit_->GetValue());
            if (validate(e, v)) {
                status_->SetStatusText("Fix or revert the invalid edit before changing filters.");
                return;
            }
            if (v == e.target)
                staged_.erase(e.key());
            else
                staged_[e.key()] = v;
        }
        visible_.clear();
        if (catalog_) {
            auto query = lower(utf(search_->GetValue()));
            auto f = filter_->GetSelection();
            for (std::size_t i = 0; i < catalog_->entries.size(); ++i) {
                auto& e = catalog_->entries[i];
                auto key = e.key();
                auto state = e.status();
                if (f == 1 && ((state != "empty" && state != "identical") || isReviewed(e, reviews_)))
                    continue;
                if (f == 2 && state != "empty")
                    continue;
                if (f == 3 && !(state == "translated" && validate(e, e.target)))
                    continue;
                if (f == 4 &&
                    (!changes_ || (!changes_->added.contains(key) && !changes_->changed.contains(key))))
                    continue;
                if (f == 5 && !staged_.contains(key))
                    continue;
                if (f == 6 && !isReviewed(e, reviews_))
                    continue;
                auto it = staged_.find(key);
                auto& v = it == staged_.end() ? e.target : it->second;
                if (!query.empty() &&
                    lower(e.source + " " + v + " " + e.file + " " + e.id).find(query) == std::string::npos)
                    continue;
                visible_.push_back(i);
            }
        }
        auto old = selected_;
        list_->SetItemCount(static_cast<long>(visible_.size()));
        list_->Refresh();
        viewLabel_->SetLabel(ui(std::to_string(visible_.size()) + " fields"));
        if (old) {
            auto it = std::ranges::find(visible_, *old);
            if (it != visible_.end()) {
                auto pos = static_cast<long>(it - visible_.begin());
                list_->SetItemState(pos, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
                selectEntry(pos);
                updateStatus();
                return;
            }
        }
        clearEditor();
        updateStatus();
    }
    void selectEntry(long index) {
        if (!catalog_ || index < 0 || static_cast<std::size_t>(index) >= visible_.size())
            return;
        auto next = visible_[static_cast<std::size_t>(index)];
        if (selected_ && next == *selected_ && dirty())
            return;
        if (selected_ && next != *selected_ && dirty()) {
            auto& prev = catalog_->entries[*selected_];
            auto value = utf(edit_->GetValue());
            if (auto issue = validate(prev, value)) {
                if (wxMessageBox("The current edit has a validation issue. Discard it?",
                                 "Invalid edit",
                                 wxYES_NO | wxNO_DEFAULT | wxICON_WARNING,
                                 this) != wxYES) {
                    auto old = std::ranges::find(visible_, *selected_);
                    if (old != visible_.end())
                        list_->SetItemState(static_cast<long>(old - visible_.begin()),
                                            wxLIST_STATE_SELECTED,
                                            wxLIST_STATE_SELECTED);
                    return;
                }
            } else if (value != prev.target)
                staged_[prev.key()] = value;
            else
                staged_.erase(prev.key());
        }
        selected_ = next;
        auto& e = catalog_->entries[next];
        auto it = staged_.find(e.key());
        entryLabel_->SetLabel(ui(e.file + "  ·  " + compact(e.id) + "  ·  part " + std::to_string(e.part)));
        source_->ChangeValue(ui(e.source));
        current_->ChangeValue(ui(e.target));
        edit_->ChangeValue(ui(it == staged_.end() ? e.target : it->second));
        suggested_ = suggest(e, memory_);
        suggestions_->Clear();
        for (auto& v : suggested_)
            suggestions_->Append(ui(compact(v)));
        if (!suggested_.empty())
            suggestions_->SetSelection(0);
        validateEditor();
        updateStatus();
    }
    void validateEditor() {
        if (!selected_ || !catalog_)
            return;
        auto issue = validate(catalog_->entries[*selected_], utf(edit_->GetValue()));
        validation_->SetLabel(issue ? ui(*issue) : ui("Validation passed."));
        validation_->SetForegroundColour(issue ? wxColour(200, 58, 66) : wxColour(30, 143, 85));
        validation_->Wrap(410);
    }
    void stage() {
        ensure();
        if (!selected_)
            throw std::runtime_error("Select a translation entry.");
        auto& e = catalog_->entries[*selected_];
        auto value = utf(edit_->GetValue());
        if (auto issue = validate(e, value))
            throw std::runtime_error(*issue);
        if (value == e.target)
            staged_.erase(e.key());
        else
            staged_[e.key()] = value;
        list_->Refresh();
        updateStatus();
    }
    void revert() {
        if (!selected_ || !catalog_)
            return;
        auto& e = catalog_->entries[*selected_];
        staged_.erase(e.key());
        edit_->ChangeValue(ui(e.target));
        validateEditor();
        list_->Refresh();
        updateStatus();
    }
    void review(bool enabled) {
        ensure();
        if (!selected_)
            throw std::runtime_error("Select an entry.");
        auto& e = catalog_->entries[*selected_];
        if (dirty() || staged_.contains(e.key()))
            throw std::runtime_error("Save the translation before marking reviewed.");
        setReviewed(*catalog_, e, enabled);
        reviews_ = loadReviews(*catalog_);
        refresh();
    }
    void saveStaged() {
        ensure();
        if (dirty())
            stage();
        if (staged_.empty()) {
            msg("No pending edits.");
            return;
        }
        std::vector<Change> edit;
        for (auto& [key, value] : staged_)
            edit.push_back({key, value});
        auto preview = apply(*catalog_, edit, false);
        if (wxMessageBox(ui("Write " + std::to_string(preview.entries) + " changes in " +
                            std::to_string(preview.files) + " files? A backup will be created."),
                         "Save",
                         wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION,
                         this) != wxYES)
            return;
        auto result = apply(*catalog_, edit, true);
        auto lang = catalog_->language;
        staged_.clear();
        selected_.reset();
        load(lang);
        msg("Saved. Backup: " + displayPath(result.backup));
    }
    void exportRows(bool detailed) {
        ensure();
        if (dirty())
            stage();
        if (!staged_.empty())
            throw std::runtime_error("Save or revert pending edits before exporting.");
        wxFileDialog d(this,
                       detailed ? "Save detailed CSV" : "Save translator CSV",
                       "",
                       ui(catalog_->language + (detailed ? "_detailed.csv" : "_translations.csv")),
                       "CSV files (*.csv)|*.csv",
                       wxFD_SAVE);
        if (d.ShowModal() != wxID_OK)
            return;
        std::set<std::string> keys;
        for (auto i : visible_)
            keys.insert(catalog_->entries[i].key());
        auto n = detailed ? exportCsv(*catalog_, path(d.GetPath()), "all", &keys)
                          : exportTranslatorCsv(*catalog_, path(d.GetPath()), "all", &keys);
        msg("Exported " + std::to_string(n) + " visible entries." +
            std::string(
                detailed
                    ? ""
                    : "\nShare only the CSV. Keep .renpy-studio/exports private and available for importing. Translators edit the Translation column."));
    }
    void importRows() {
        ensure();
        if (!staged_.empty() || dirty())
            throw std::runtime_error("Save or revert pending edits before importing.");
        wxFileDialog d(
            this, "Open edited CSV", "", "", "CSV files (*.csv)|*.csv", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (d.ShowModal() != wxID_OK)
            return;
        auto changes = readChanges(*catalog_, path(d.GetPath()));
        auto preview = apply(*catalog_, changes, false);
        if (!preview.entries) {
            msg("No changes to import.");
            return;
        }
        if (wxMessageBox(ui("Validation passed: " + std::to_string(preview.entries) + " changes in " +
                            std::to_string(preview.files) + " files. Apply with backup?"),
                         "Import preview",
                         wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION,
                         this) != wxYES)
            return;
        auto result = apply(*catalog_, changes, true);
        auto l = catalog_->language;
        selected_.reset();
        load(l);
        msg("Applied. Backup: " + displayPath(result.backup));
    }
    void baseline() {
        ensure();
        if (wxMessageBox(
                "Save the current source IDs and text as the comparison baseline? This does not change the game.",
                "Baseline",
                wxYES_NO | wxNO_DEFAULT,
                this) != wxYES)
            return;
        saveSnapshot(*catalog_);
        changes_ = compare(*catalog_);
        refresh();
        msg("Baseline saved: " + displayPath(snapshotPath(*catalog_)));
    }
    void showDelta() {
        ensure();
        changes_ = compare(*catalog_);
        filter_->SetSelection(4);
        refresh();
        msg(std::to_string(changes_->added.size()) + " new, " + std::to_string(changes_->changed.size()) +
            " source-changed, " + std::to_string(changes_->removed.size()) +
            " removed fields since baseline. Export CSV to share the visible changes.");
    }
    void textDialog(const wxString& title, const std::string& body) {
        wxDialog dialog(this,
                        wxID_ANY,
                        title,
                        wxDefaultPosition,
                        wxSize(850, 600),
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
    void showNotes() {
        ensure();
        std::string text;
        for (auto& n : catalog_->notes)
            text += n + "\n";
        textDialog("Review notes", text.empty() ? "No parser notes." : text);
    }
    void auditAll() {
        if (game_.empty())
            throw std::runtime_error("Open a project first.");
        wxBusyCursor busy;
        std::string text;
        for (auto& l : languages(game_)) {
            auto c = scan(game_, l);
            text += l + "  |  " + utf(report(counts(c))) + "\n";
        }
        textDialog("Language audit", text);
    }
    void sdkRun(int mode) {
        if (game_.empty() || sdk_.empty())
            throw std::runtime_error("Select project and matching SDK first.");
        if (!staged_.empty() || dirty())
            throw std::runtime_error("Save or revert pending edits first.");
        std::vector<std::string> targets;
        std::optional<fs::path> delta;
        if (mode == 3) {
            wxTextEntryDialog d(this, "Enter new internal language ID (e.g. swedish)", "Generate language");
            if (d.ShowModal() != wxID_OK)
                return;
            auto l = utf(d.GetValue());
            if (!validLanguage(l) || fs::exists(game_ / "tl" / fromUtf8(l)))
                throw std::runtime_error("Invalid or already existing language ID.");
            targets = {l};
        } else if (mode == 2)
            targets = languages(game_);
        else {
            ensure();
            targets = {catalog_->language};
        }
        if (targets.empty())
            throw std::runtime_error("No languages found.");
        if (mode == 1 || mode == 2) {
            wxDirDialog d(this, "Select folder for delta CSVs");
            if (d.ShowModal() != wxID_OK)
                return;
            delta = path(d.GetPath());
        }
        if (wxMessageBox(
                "Run the matching SDK on a trusted original development project? Ren'Py can load game code and write cache files.",
                "Ren'Py SDK",
                wxYES_NO | wxNO_DEFAULT | wxICON_WARNING,
                this) != wxYES)
            return;
        auto game = game_, sdk = sdk_;
        running_ = true;
        panel_->Enable(false);
        status_->SetStatusText("Running Ren'Py SDK…");
        worker_ = std::thread([this, game, sdk, targets, delta, mode] {
            std::string log;
            bool success = true;
            try {
                for (auto& lang : targets) {
                    auto r = runSdk(game, sdk, lang, mode == 0, delta);
                    log += "\n--- " + lang + " ---\n" + r.log + "\n";
                    if (!r.backup.empty())
                        log += "Backup: " + displayPath(r.backup) + "\n";
                    if (r.delta)
                        log += "Delta fields: " + std::to_string(*r.delta) + "\n";
                    if (r.exitCode) {
                        success = false;
                        log += "Exit code: " + std::to_string(r.exitCode);
                        break;
                    }
                }
            } catch (const std::exception& ex) {
                log += ex.what();
                success = false;
            }
            CallAfter([this, log = std::move(log), success] {
                if (worker_.joinable())
                    worker_.join();
                running_ = false;
                panel_->Enable(true);
                try {
                    auto old = catalog_ ? catalog_->language : std::string{};
                    auto langs = languages(game_);
                    lang_->Clear();
                    for (auto& l : langs)
                        lang_->Append(ui(l));
                    if (!langs.empty()) {
                        if (std::ranges::find(langs, old) == langs.end())
                            old = langs.front();
                        load(old);
                    }
                } catch (const std::exception& e) {
                    msg(e.what());
                }
                textDialog(success ? "SDK complete" : "SDK stopped", log);
            });
        });
    }
};
class StudioApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new StudioFrame;
        frame->Show();
        return true;
    }
};
}
wxIMPLEMENT_APP(StudioApp);
