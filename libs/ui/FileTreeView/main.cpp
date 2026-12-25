#include <wx/menu.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/wx.h>

#include <functional>
#include <optional>
#include <vector>

#include "FileTreeViewPanel.h"
#include "Icons.h"

namespace {

void RenameNodeRecursive(std::vector<FileTreeViewNode>& nodes, const wxString& id, const wxString& newName) {
    for (FileTreeViewNode& node : nodes) {
        if (node.id == id) {
            node.label = newName;
            return;
        }
        RenameNodeRecursive(node.children, id, newName);
    }
}

bool PopulateLazyNodeRecursive(std::vector<FileTreeViewNode>& nodes, const wxString& id,
                               std::vector<FileTreeViewNode>& children) {
    for (FileTreeViewNode& node : nodes) {
        if (node.id == id) {
            node.hasLazyChildren = false;
            node.children = std::move(children);
            return true;
        }
        if (PopulateLazyNodeRecursive(node.children, id, children)) {
            return true;
        }
    }
    return false;
}

class FileTreeViewDemoFrame final : public wxFrame {
   public:
    FileTreeViewDemoFrame() : wxFrame(nullptr, wxID_ANY, "Test: FileTreeView", wxDefaultPosition, wxSize(660, 520)) {
        auto* rootSizer = new wxBoxSizer(wxVERTICAL);

        auto* barSizer = new wxBoxSizer(wxHORIZONTAL);
        auto* expandBtn = new wxButton(this, wxID_ANY, "Expand All");
        auto* collapseBtn = new wxButton(this, wxID_ANY, "Collapse All");
        auto* renameBtn = new wxButton(this, wxID_ANY, "Rename Selected");
        m_statusLabel = new wxStaticText(this, wxID_ANY, "Select an item or expand 'plugins' (lazy)...");

        barSizer->Add(expandBtn, 0, wxRIGHT, 4);
        barSizer->Add(collapseBtn, 0, wxRIGHT, 4);
        barSizer->Add(renameBtn, 0, wxRIGHT, 8);
        barSizer->Add(m_statusLabel, 1, wxALIGN_CENTER_VERTICAL);
        rootSizer->Add(barSizer, 0, wxEXPAND | wxALL, 6);

        m_tree = new FileTreeViewPanel(
            this,
            {.showHeader = true,
             .allowInlineRename = true,
             .allowMultipleSelection = true,
             .nameColumnTitle = "Item",
             .nameColumnWidth = 280,
             .extraColumns =
                 {
                     {.title = "Size", .width = 90, .alignment = wxALIGN_RIGHT},
                     {.title = "Modified", .width = 140, .alignment = wxALIGN_RIGHT},
                 }},
            {.onSelectionChanged = std::bind_front(&FileTreeViewDemoFrame::HandleSelectionChanged, this),
             .onItemActivated = std::bind_front(&FileTreeViewDemoFrame::HandleItemActivated, this),
             .onContextMenu = std::bind_front(&FileTreeViewDemoFrame::HandleContextMenu, this),
             .onItemExpanding = std::bind_front(&FileTreeViewDemoFrame::HandleItemExpanding, this),
             .canRenameItem = [](const wxString& id) { return id != "plugins"; },
             .onItemRenamed = std::bind_front(&FileTreeViewDemoFrame::HandleItemRenamed, this),
             .onEditingStateChanged = std::bind_front(&FileTreeViewDemoFrame::HandleEditingStateChanged, this)});

        const wxBitmapBundle folderIcon = rottools::ui::icons::Folder();
        const wxBitmapBundle markdownIcon = rottools::ui::icons::MarkdownFile();

        m_nodes = {
            {.id = "src",
             .label = "src",
             .icon = folderIcon,
             .isContainer = true,
             .extraColumns = {"--", "2026-12-11 17:45"},
             .children =
                 {
                     {.id = "src/main.cpp",
                      .label = "main.cpp",
                      .extraColumns = {"4.2 KB", "2026-12-11 17:45"}},
                     {.id = "src/panel.cpp",
                      .label = "panel.cpp",
                      .extraColumns = {"18.4 KB", "2026-12-11 16:20"}},
                 }},
            {.id = "docs",
             .label = "docs",
             .icon = folderIcon,
             .isContainer = true,
             .extraColumns = {"--", "2026-12-10 09:12"},
             .children =
                 {
                     {.id = "docs/README.md",
                      .label = "README.md",
                      .icon = markdownIcon,
                      .extraColumns = {"3.2 KB", "2026-12-10 09:12"}},
                 }},
            {.id = "plugins",
             .label = "plugins (expand to lazy-load)",
             .icon = folderIcon,
             .isContainer = true,
             .hasLazyChildren = true,
             .extraColumns = {"--", ""}},
            {.id = "draft.md",
             .label = "draft.md (disabled)",
             .icon = markdownIcon,
             .disabled = true,
             .extraColumns = {"1.1 KB", "2026-12-09 11:00"}},
        };

        m_tree->SetTree(m_nodes, wxString("src/main.cpp"));
        m_tree->ExpandItemById("src");
        m_tree->ExpandItemById("docs");

        rootSizer->Add(m_tree, 1, wxEXPAND);
        SetSizer(rootSizer);

        expandBtn->Bind(wxEVT_BUTTON, &FileTreeViewDemoFrame::HandleExpandAll, this);
        collapseBtn->Bind(wxEVT_BUTTON, &FileTreeViewDemoFrame::HandleCollapseAll, this);
        renameBtn->Bind(wxEVT_BUTTON, &FileTreeViewDemoFrame::HandleRenameSelected, this);
    }

   private:
    FileTreeViewPanel* m_tree = nullptr;
    wxStaticText* m_statusLabel = nullptr;
    std::vector<FileTreeViewNode> m_nodes;
    bool m_pluginsLoaded = false;

    void HandleExpandAll(wxCommandEvent&) {
        m_tree->ExpandAll();
    }

    void HandleCollapseAll(wxCommandEvent&) {
        m_tree->CollapseAll();
    }

    void HandleRenameSelected(wxCommandEvent&) {
        const auto selected = m_tree->GetSelectedIds();
        if (selected.size() == 1) {
            m_tree->BeginRenameById(selected.front());
        }
    }

    void HandleSelectionChanged(const wxString& id) {
        m_statusLabel->SetLabel("Selected: " + id);
    }

    void HandleItemActivated(const wxString& id) {
        m_statusLabel->SetLabel("Activated: " + id);
    }

    void HandleItemExpanding(const wxString& id) {
        if (id != "plugins" || m_pluginsLoaded) {
            return;
        }
        m_pluginsLoaded = true;
        m_statusLabel->SetLabel("Loading 'plugins' children...");
        CallAfter([this] {
            std::vector<FileTreeViewNode> lazyChildren = {
                {.id = "plugins/markdown.so",
                 .label = "markdown.so",
                 .extraColumns = {"64.0 KB", "2026-12-11 12:00"}},
                {.id = "plugins/notes.md",
                 .label = "notes.md",
                 .icon = rottools::ui::icons::MarkdownFile(),
                 .extraColumns = {"2.0 KB", "2026-12-11 12:05"}},
            };
            if (PopulateLazyNodeRecursive(m_nodes, "plugins", lazyChildren)) {
                m_tree->SetTree(m_nodes, std::nullopt, ScrollBehavior::KeepPosition);
                m_tree->ExpandItemById("plugins");
                m_statusLabel->SetLabel("Loaded 'plugins' children.");
            }
        });
    }

    void HandleItemRenamed(const wxString& id, const wxString& newName) {
        RenameNodeRecursive(m_nodes, id, newName);
        m_tree->SetTree(m_nodes, id, ScrollBehavior::KeepPosition);
        m_statusLabel->SetLabel("Renamed '" + id + "' to '" + newName + "'");
    }

    void HandleEditingStateChanged(bool editing) {
        m_statusLabel->SetLabel(editing ? "Inline rename active..." : "Inline rename finished.");
    }

    void HandleContextMenu(const wxString& clickedId, const std::vector<wxString>& selectedIds) {
        wxMenu menu;
        const int renameId = menu.Append(wxID_ANY, "Rename")->GetId();
        menu.Enable(renameId, selectedIds.size() == 1 && clickedId != "plugins");
        const int choice = m_tree->ShowPopupMenu(menu);
        if (choice == renameId && selectedIds.size() == 1) {
            m_tree->BeginRenameById(selectedIds.front());
        }
    }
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
