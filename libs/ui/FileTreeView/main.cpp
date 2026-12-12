#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/wx.h>

#include <vector>

#include "FileTreeViewPanel.h"

namespace {

class FileTreeViewDemoFrame final : public wxFrame {
   public:
    FileTreeViewDemoFrame() : wxFrame(nullptr, wxID_ANY, "Test: FileTreeView", wxDefaultPosition, wxSize(640, 520)) {
        auto* rootSizer = new wxBoxSizer(wxVERTICAL);

        auto* barSizer = new wxBoxSizer(wxHORIZONTAL);
        auto* treeBtn = new wxButton(this, wxID_ANY, "Tree Mode");
        auto* listBtn = new wxButton(this, wxID_ANY, "List Mode");
        auto* expandBtn = new wxButton(this, wxID_ANY, "Expand All");
        auto* collapseBtn = new wxButton(this, wxID_ANY, "Collapse All");
        m_statusLabel = new wxStaticText(this, wxID_ANY, "Select an item...");

        barSizer->Add(treeBtn, 0, wxRIGHT, 4);
        barSizer->Add(listBtn, 0, wxRIGHT, 4);
        barSizer->Add(expandBtn, 0, wxRIGHT, 4);
        barSizer->Add(collapseBtn, 0, wxRIGHT, 8);
        barSizer->Add(m_statusLabel, 1, wxALIGN_CENTER_VERTICAL);
        rootSizer->Add(barSizer, 0, wxEXPAND | wxALL, 6);

        m_tree = new FileTreeViewPanel(
            this,
            {.layout = FileTreeViewPanel::LayoutMode::Tree,
             .showHeader = true,
             .compactFolders = true,
             .autoExpandAll = true,
             .nameColumnTitle = "File",
             .nameColumnWidth = 280,
             .extraColumns =
                 {
                     {.title = "Status", .width = 70, .alignment = wxALIGN_CENTER},
                     {.title = "Size", .width = 90, .alignment = wxALIGN_RIGHT},
                     {.title = "Modified", .width = 140, .alignment = wxALIGN_RIGHT},
                 }},
            {.onSelectionChanged = [this](const wxString& id) { m_statusLabel->SetLabel("Selected: " + id); },
             .onItemActivated = [this](const wxString& id) { m_statusLabel->SetLabel("Activated: " + id); }});

        std::vector<FileTreeViewPanel::Item> sampleItems = {
            {.id = "apps/rotdiff/MainFrame.cpp",
             .relativePath = "apps/rotdiff/MainFrame.cpp",
             .label = "MainFrame.cpp",
             .extraColumns = {"M", "18.4 KB", "2026-12-11 17:45"},
             .extraColumnStyles = {{.colour = wxColour(180, 110, 0), .bold = true}}},
            {.id = "apps/rotdiff/DiffEngine.cpp",
             .relativePath = "apps/rotdiff/DiffEngine.cpp",
             .label = "DiffEngine.cpp",
             .extraColumns = {"A", "12.1 KB", "2026-12-11 16:20"},
             .extraColumnStyles = {{.colour = wxColour(26, 127, 55), .bold = true}}},
            {.id = "README.md",
             .relativePath = "README.md",
             .label = "README.md",
             .icon = FileTreeViewPanel::ItemIcon::MarkdownFile,
             .extraColumns = {"M", "3.2 KB", "2026-12-10 09:12"},
             .extraColumnStyles = {{.colour = wxColour(180, 110, 0), .bold = true}}},
            {.id = "libs/ui/FileTreeView/FileTreeViewPanel.cpp",
             .relativePath = "libs/ui/FileTreeView/FileTreeViewPanel.cpp",
             .label = "FileTreeViewPanel.cpp",
             .extraColumns = {"A", "14.6 KB", "2026-12-11 17:58"},
             .extraColumnStyles = {{.colour = wxColour(26, 127, 55), .bold = true}}},
        };
        m_tree->SetItems(std::move(sampleItems), wxString("apps/rotdiff/MainFrame.cpp"));

        rootSizer->Add(m_tree, 1, wxEXPAND);
        SetSizer(rootSizer);

        treeBtn->Bind(wxEVT_BUTTON,
                      [this](wxCommandEvent&) { m_tree->SetLayoutMode(FileTreeViewPanel::LayoutMode::Tree); });
        listBtn->Bind(wxEVT_BUTTON,
                      [this](wxCommandEvent&) { m_tree->SetLayoutMode(FileTreeViewPanel::LayoutMode::FlatList); });
        expandBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { m_tree->ExpandAll(); });
        collapseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { m_tree->CollapseAll(); });
    }

   private:
    FileTreeViewPanel* m_tree = nullptr;
    wxStaticText* m_statusLabel = nullptr;
};

class FileTreeViewApp final : public wxApp {
   public:
    bool OnInit() override {
        auto* frame = new FileTreeViewDemoFrame();
        frame->Show(true);
        return true;
    }
};

}  // namespace

wxIMPLEMENT_APP(FileTreeViewApp);
