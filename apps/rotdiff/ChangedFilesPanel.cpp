#include "ChangedFilesPanel.h"

#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/filename.h>
#include <wx/intl.h>
#include <wx/menu.h>
#include <wx/settings.h>

#include <algorithm>
#include <iterator>
#include <utility>

#include "HelperFunctions.h"
#include "KeyboardBindings.h"

namespace {

bool IsDarkWindowBackground() {
    const wxColour bg = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
    return (bg.Red() * 299 + bg.Green() * 587 + bg.Blue() * 114) < 128000;
}

wxColour GetColourForChangeKind(GitChangeKind kind, bool reviewed, bool dark) {
    if (reviewed) {
        return wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT);
    }
    switch (kind) {
        case GitChangeKind::Added:
        case GitChangeKind::Untracked:
            return dark ? wxColour(86, 211, 100) : wxColour(26, 127, 55);
        case GitChangeKind::Deleted:
            return dark ? wxColour(255, 123, 114) : wxColour(207, 34, 46);
        case GitChangeKind::Renamed:
        case GitChangeKind::Copied:
            return dark ? wxColour(121, 192, 255) : wxColour(9, 105, 218);
        case GitChangeKind::Unmerged:
            return dark ? wxColour(255, 166, 87) : wxColour(188, 76, 0);
        case GitChangeKind::Modified:
            return dark ? wxColour(227, 179, 65) : wxColour(154, 103, 0);
    }
    return wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
}

std::vector<FileTreeViewPanel::ColumnSpec> BuildColumns() {
    return {
        {.title = _("Status"), .width = 62, .alignment = wxALIGN_CENTER},
        {.title = _("Review"), .width = 58, .alignment = wxALIGN_CENTER},
    };
}

std::string ComputeSignature(const std::vector<GitChangedFile>& files, CompareScope scope,
                             const std::set<std::string>& reviewedPaths, bool dark) {
    std::string signature = std::to_string(static_cast<int>(scope)) + (dark ? "|D|" : "|L|");
    for (const GitChangedFile& file : files) {
        signature += file.path;
        signature.push_back(':');
        signature.push_back(file.indexStatus);
        signature.push_back(file.worktreeStatus);
        signature.push_back(reviewedPaths.contains(file.path) ? 'R' : 'U');
        signature.push_back('\n');
    }
    return signature;
}

wxString FormatStatusText(const GitChangedFile& file, CompareScope scope) {
    wxString statusText = GitRepository::GetStatusBadge(file);
    if (scope == CompareScope::AllChanges && file.isStaged && file.hasUnstaged) {
        statusText += "+S";
    } else if (scope == CompareScope::AllChanges && file.isStaged) {
        statusText += " S";
    }
    return statusText;
}

std::vector<std::string> ToUtf8Paths(const std::vector<wxString>& ids) {
    std::vector<std::string> paths;
    paths.reserve(ids.size());
    std::ranges::transform(ids, std::back_inserter(paths),
                           [](const wxString& id) { return std::string(id.utf8_string()); });
    return paths;
}

}  // namespace

ChangedFilesPanel::ChangedFilesPanel(wxWindow* parent, ChangedCallbacks callbacks, LayoutMode layout)
    : FileTreeViewPanel(parent,
                        {
                            .layout = layout,
                            .showHeader = true,
                            .compactFolders = true,
                            .autoExpandAll = true,
                            .allowInlineRename = false,
                            .allowMultipleSelection = true,
                            .nameColumnTitle = _("File"),
                            .nameColumnWidth = 190,
                            .extraColumns = BuildColumns(),
                        }),
      m_changedCallbacks(std::move(callbacks)) {
    if (wxDataViewColumn* nameCol = GetDataViewCtrl()->GetColumn(0)) {
        nameCol->SetWidth(FromDIP(190));
    }

    SetViewCallbacks({
        .onSelectionChanged = std::bind_front(&ChangedFilesPanel::HandleViewSelectionChanged, this),
        .onItemActivated = std::bind_front(&ChangedFilesPanel::HandleViewItemActivated, this),
        .onContextMenu = std::bind_front(&ChangedFilesPanel::HandleViewContextMenu, this),
    });

    KeyboardBindings& kb = GetKeyboardBindings();
    wxDataViewCtrl* ctrl = GetDataViewCtrl();
    const int openId = kb.RegisterEvent(KeyboardOperation::OpenItem);
    kb.RegisterEvent(KeyboardOperation::Copy);

    ctrl->Bind(wxEVT_MENU, &ChangedFilesPanel::HandleKeyboardOpenCommand, this, openId);
    ctrl->Bind(wxEVT_MENU, &ChangedFilesPanel::HandleKeyboardCopyCommand, this, wxID_COPY);
    ctrl->Bind(wxEVT_UPDATE_UI, &ChangedFilesPanel::HandleUpdateCopyCommand, this, wxID_COPY);
    Bind(wxEVT_SYS_COLOUR_CHANGED, &ChangedFilesPanel::HandleSystemColourChanged, this);
}

void ChangedFilesPanel::SetChangedFiles(const std::vector<GitChangedFile>& files, CompareScope scope,
                                        const std::set<std::string>& reviewedPaths,
                                        const std::optional<std::string>& preferredSelection) {
    const std::string signature = ComputeSignature(files, scope, reviewedPaths, IsDarkWindowBackground());
    if (signature == m_lastSignature) {
        return;
    }

    m_lastSignature = signature;
    m_files = files;
    m_scope = scope;
    m_reviewedPaths = reviewedPaths;
    RebuildItems(preferredSelection);
}

void ChangedFilesPanel::ClearChangedFiles() {
    if (m_files.empty() && m_lastSignature.empty()) {
        return;
    }
    m_files.clear();
    m_reviewedPaths.clear();
    m_lastSignature.clear();
    ClearItems();
}

void ChangedFilesPanel::SetLayout(LayoutMode layout) {
    SetLayoutMode(layout);
}

void ChangedFilesPanel::RefreshAppearance() {
    if (m_files.empty()) {
        return;
    }
    m_lastSignature = ComputeSignature(m_files, m_scope, m_reviewedPaths, IsDarkWindowBackground());
    const auto selected = GetSelectedIds();
    const std::optional<std::string> currentPath =
        selected.size() == 1 ? std::optional<std::string>(std::string(selected.front().utf8_string())) : std::nullopt;
    RebuildItems(currentPath);
}

bool ChangedFilesPanel::SelectFile(const std::string& path, bool notify) {
    return SelectItemById(wxString::FromUTF8(path), notify);
}

std::vector<std::string> ChangedFilesPanel::GetAllFilePaths() const {
    return ToUtf8Paths(GetAllLeafIds());
}

std::vector<std::string> ChangedFilesPanel::GetSelectedFilePaths() const {
    return ToUtf8Paths(GetSelectedIds());
}

bool ChangedFilesPanel::CanCopy() const {
    return !GetSelectedIds().empty();
}

void ChangedFilesPanel::Copy() {
    const std::vector<wxString> selected = GetSelectedIds();
    if (selected.empty()) {
        return;
    }

    wxString joined;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        if (i > 0) {
            joined += '\n';
        }
        joined += selected[i];
    }

    wxClipboardLocker clipboard;
    if (!!clipboard) {
        wxTheClipboard->SetData(new wxTextDataObject(joined));
    }
}

void ChangedFilesPanel::RebuildItems(const std::optional<std::string>& preferredSelection) {
    const bool dark = IsDarkWindowBackground();
    const wxColour reviewedColour = wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT);
    const wxColour unreviewedMarkColour = dark ? wxColour(86, 211, 100) : wxColour(26, 127, 55);

    std::vector<Item> items;
    items.reserve(m_files.size());

    for (const GitChangedFile& file : m_files) {
        const wxString relPath = wxString::FromUTF8(file.path);
        const wxFileName fileName(relPath);
        const bool reviewed = m_reviewedPaths.contains(file.path);

        wxString baseName = fileName.GetFullName();
        if (baseName.IsEmpty()) {
            baseName = relPath;
        }
        const wxString dirPath = fileName.GetPath(wxPATH_NO_SEPARATOR, wxPATH_UNIX);
        const wxString listLabel = dirPath.IsEmpty() ? baseName : baseName + "  (" + dirPath + ")";

        const wxColour kindColour = GetColourForChangeKind(file.kind, reviewed, dark);
        const wxString statusText = FormatStatusText(file, m_scope);
        const wxString reviewedText = reviewed ? wxString::FromUTF8("✓") : wxString{};

        Item item;
        item.id = relPath;
        item.relativePath = relPath;
        item.label = baseName;
        item.listLabel = listLabel;
        item.icon = IsMarkdownFile(fileName) ? ItemIcon::MarkdownFile : ItemIcon::DefaultFile;
        item.dimRow = reviewed;
        item.primaryStyle = {.colour = kindColour, .bold = false, .italic = false};
        item.extraColumns = {statusText, reviewedText};
        item.extraColumnStyles = {
            {.colour = kindColour, .bold = !reviewed, .italic = false},
            {.colour = reviewed ? reviewedColour : unreviewedMarkColour, .bold = reviewed, .italic = false},
        };
        items.push_back(std::move(item));
    }

    const std::optional<wxString> selectId =
        preferredSelection ? std::optional<wxString>(wxString::FromUTF8(*preferredSelection)) : std::nullopt;
    SetItems(std::move(items), selectId);
}

void ChangedFilesPanel::HandleViewSelectionChanged(const wxString& id) {
    if (m_changedCallbacks.onFileSelected && !id.IsEmpty()) {
        m_changedCallbacks.onFileSelected(std::string(id.utf8_string()));
    }
}

void ChangedFilesPanel::HandleViewItemActivated(const wxString& id) {
    if (m_changedCallbacks.onFileActivated && !id.IsEmpty()) {
        m_changedCallbacks.onFileActivated(std::string(id.utf8_string()));
    }
}

void ChangedFilesPanel::HandleViewContextMenu(const std::vector<wxString>& selectedIds) {
    wxMenu menu;
    int closeId = wxID_NONE;
    if (m_changedCallbacks.onCloseRequested) {
        wxMenuItem* closeItem = rottools::ui::PrependCloseMenuItem(menu);
        closeItem->SetItemLabel(_("Close Sidebar"));
        closeId = closeItem->GetId();
        menu.AppendSeparator();
    }

    const int toggleReviewId = menu.Append(wxID_ANY, _("Toggle Reviewed"))->GetId();
    menu.Enable(toggleReviewId,
                !selectedIds.empty() && static_cast<bool>(m_changedCallbacks.onToggleReviewedRequested));

    int openDefaultId = wxID_NONE;
    int copyPathId = wxID_NONE;
    if (selectedIds.size() == 1 && m_changedCallbacks.onOpenExternalRequested) {
        openDefaultId = menu.Append(wxID_ANY, _("Open in Default App"))->GetId();
    }
    if (!selectedIds.empty()) {
        copyPathId =
            menu.Append(wxID_ANY, selectedIds.size() > 1 ? _("Copy Relative Paths") : _("Copy Relative Path"))->GetId();
    }
    menu.AppendSeparator();

    const int treeModeId = menu.AppendRadioItem(wxID_ANY, _("View as Tree"))->GetId();
    const int flatModeId = menu.AppendRadioItem(wxID_ANY, _("View as List"))->GetId();
    menu.Check(treeModeId, GetLayoutMode() == LayoutMode::Tree);
    menu.Check(flatModeId, GetLayoutMode() == LayoutMode::FlatList);

    const int expandAllId = menu.Append(wxID_ANY, _("Expand All Folders"))->GetId();
    const int collapseAllId = menu.Append(wxID_ANY, _("Collapse All Folders"))->GetId();
    menu.Enable(expandAllId, GetLayoutMode() == LayoutMode::Tree);
    menu.Enable(collapseAllId, GetLayoutMode() == LayoutMode::Tree);
    menu.AppendSeparator();

    const int refreshId = menu.Append(wxID_ANY, _("Refresh"))->GetId();
    menu.Enable(refreshId, static_cast<bool>(m_changedCallbacks.onRefreshRequested));

    const int selection = ShowPopupMenu(menu);
    if (closeId != wxID_NONE && selection == closeId) {
        if (m_changedCallbacks.onCloseRequested) {
            m_changedCallbacks.onCloseRequested();
        }
    } else if (selection == toggleReviewId) {
        if (m_changedCallbacks.onToggleReviewedRequested) {
            m_changedCallbacks.onToggleReviewedRequested(ToUtf8Paths(selectedIds));
        }
    } else if (openDefaultId != wxID_NONE && selection == openDefaultId) {
        if (m_changedCallbacks.onOpenExternalRequested) {
            m_changedCallbacks.onOpenExternalRequested(std::string(selectedIds.front().utf8_string()));
        }
    } else if (copyPathId != wxID_NONE && selection == copyPathId) {
        Copy();
    } else if (selection == treeModeId) {
        if (GetLayoutMode() != LayoutMode::Tree) {
            SetLayoutMode(LayoutMode::Tree);
            if (m_changedCallbacks.onLayoutModeChanged) {
                m_changedCallbacks.onLayoutModeChanged(LayoutMode::Tree);
            }
        }
    } else if (selection == flatModeId) {
        if (GetLayoutMode() != LayoutMode::FlatList) {
            SetLayoutMode(LayoutMode::FlatList);
            if (m_changedCallbacks.onLayoutModeChanged) {
                m_changedCallbacks.onLayoutModeChanged(LayoutMode::FlatList);
            }
        }
    } else if (selection == expandAllId) {
        ExpandAll();
    } else if (selection == collapseAllId) {
        CollapseAll();
    } else if (selection == refreshId) {
        if (m_changedCallbacks.onRefreshRequested) {
            m_changedCallbacks.onRefreshRequested();
        }
    }
}

void ChangedFilesPanel::HandleKeyboardOpenCommand(wxCommandEvent&) {
    const std::vector<wxString> selected = GetSelectedIds();
    if (selected.size() == 1 && m_changedCallbacks.onFileActivated) {
        m_changedCallbacks.onFileActivated(std::string(selected.front().utf8_string()));
    }
}

void ChangedFilesPanel::HandleKeyboardCopyCommand(wxCommandEvent&) {
    Copy();
}

void ChangedFilesPanel::HandleUpdateCopyCommand(wxUpdateUIEvent& event) {
    event.Enable(CanCopy());
}

void ChangedFilesPanel::HandleSystemColourChanged(wxSysColourChangedEvent& event) {
    RefreshAppearance();
    event.Skip();
}
