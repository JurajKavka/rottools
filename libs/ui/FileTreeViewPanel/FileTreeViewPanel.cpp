#include "FileTreeViewPanel.h"

#include <wx/menu.h>
#include <wx/sizer.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace {

int ResolveMinColumnWidth(int configuredWidth, int defaultMin) {
    if (configuredWidth > 0) {
        return std::min(configuredWidth, defaultMin);
    }
    return defaultMin;
}

void CaptureExpandedNodes(const wxDataViewCtrl* ctrl, const FileTreeViewModel::ModelNode* parent,
                          std::set<wxString>& outExpanded) {
    if (parent == nullptr) {
        return;
    }
    for (const auto& child : parent->children) {
        if (!child->data.isContainer) {
            continue;
        }
        if (!child->isPlaceholder && !child->data.id.IsEmpty() &&
            ctrl->IsExpanded(FileTreeViewModel::ItemFromNode(child.get()))) {
            outExpanded.insert(child->data.id);
        }
        CaptureExpandedNodes(ctrl, child.get(), outExpanded);
    }
}

void RestoreExpandedNodes(wxDataViewCtrl* ctrl, const FileTreeViewModel::ModelNode* parent,
                          const std::set<wxString>& expandedIds) {
    if (parent == nullptr) {
        return;
    }
    for (const auto& child : parent->children) {
        if (!child->data.isContainer) {
            continue;
        }
        if (!child->isPlaceholder && !child->data.id.IsEmpty() && expandedIds.contains(child->data.id)) {
            ctrl->Expand(FileTreeViewModel::ItemFromNode(child.get()));
        }
        RestoreExpandedNodes(ctrl, child.get(), expandedIds);
    }
}

}  // namespace

FileTreeViewPanel::FileTreeViewPanel(wxWindow* parent) : FileTreeViewPanel(parent, {}, {}) {}

FileTreeViewPanel::FileTreeViewPanel(wxWindow* parent, Options options, Callbacks callbacks)
    : FileTreeViewPanelWx(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize),
      m_options(std::move(options)),
      m_callbacks(std::move(callbacks)),
      m_dataViewCtrl(new wxDataViewCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxDV_ROW_LINES | (m_options.showHeader ? 0 : wxDV_NO_HEADER) |
                                            (m_options.allowMultipleSelection ? wxDV_MULTIPLE : 0))),
      m_model(new FileTreeViewModel(std::bind_front(&FileTreeViewPanel::HandleNameEdited, this))),
      m_keyboardBindings(*m_dataViewCtrl) {
    m_dataViewCtrl->AssociateModel(m_model.get());
    RebuildColumns();

    wxSizer* mainSizer = GetSizer();
    mainSizer->Add(m_dataViewCtrl, 1, wxEXPAND | wxALL, 0);
    Layout();

    Bind(wxEVT_IDLE, &FileTreeViewPanel::HandleIdle, this);
    Bind(wxEVT_SHOW, &FileTreeViewPanel::HandleShow, this);
    m_dataViewCtrl->Bind(wxEVT_SIZE, &FileTreeViewPanel::HandleDataViewSize, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, &FileTreeViewPanel::HandleSelectionChanged, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, &FileTreeViewPanel::HandleItemActivated, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_EXPANDING, &FileTreeViewPanel::HandleItemExpanding, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_COLLAPSED, &FileTreeViewPanel::HandleItemCollapsed, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_CONTEXT_MENU, &FileTreeViewPanel::HandleItemContextMenu, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_START_EDITING, &FileTreeViewPanel::HandleItemStartEditing, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_EDITING_DONE, &FileTreeViewPanel::HandleItemEditingDone, this);
    m_dataViewCtrl->Bind(wxEVT_SET_FOCUS, &FileTreeViewPanel::HandleTreeFocus, this);
    m_dataViewCtrl->Bind(wxEVT_CHAR, &FileTreeViewPanel::HandleTreeChar, this);
}

FileTreeViewPanel::~FileTreeViewPanel() {
    m_dataViewCtrl->Unbind(wxEVT_SIZE, &FileTreeViewPanel::HandleDataViewSize, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_SELECTION_CHANGED, &FileTreeViewPanel::HandleSelectionChanged, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_ACTIVATED, &FileTreeViewPanel::HandleItemActivated, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_EXPANDING, &FileTreeViewPanel::HandleItemExpanding, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_COLLAPSED, &FileTreeViewPanel::HandleItemCollapsed, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_CONTEXT_MENU, &FileTreeViewPanel::HandleItemContextMenu, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_START_EDITING, &FileTreeViewPanel::HandleItemStartEditing, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_EDITING_DONE, &FileTreeViewPanel::HandleItemEditingDone, this);
    m_dataViewCtrl->Unbind(wxEVT_SET_FOCUS, &FileTreeViewPanel::HandleTreeFocus, this);
    m_dataViewCtrl->Unbind(wxEVT_CHAR, &FileTreeViewPanel::HandleTreeChar, this);
}

void FileTreeViewPanel::RebuildColumns() {
    m_dataViewCtrl->ClearColumns();
    const wxDataViewCellMode nameCellMode =
        m_options.allowInlineRename ? wxDATAVIEW_CELL_EDITABLE : wxDATAVIEW_CELL_INERT;
    wxDataViewColumn* nameCol = m_dataViewCtrl->AppendIconTextColumn(
        m_options.nameColumnTitle, 0, nameCellMode, m_options.nameColumnWidth, wxALIGN_NOT, wxDATAVIEW_COL_RESIZABLE);
    if (nameCol != nullptr) {
        nameCol->SetMinWidth(ResolveMinColumnWidth(m_options.nameColumnWidth, FromDIP(80)));
    }

    for (std::size_t i = 0; i < m_options.extraColumns.size(); ++i) {
        const ColumnSpec& col = m_options.extraColumns[i];
        wxDataViewColumn* extraCol = m_dataViewCtrl->AppendTextColumn(
            col.title, static_cast<unsigned int>(i + 1), wxDATAVIEW_CELL_INERT, col.width, col.alignment, col.flags);
        if (extraCol != nullptr) {
            extraCol->SetMinWidth(ResolveMinColumnWidth(col.width, FromDIP(40)));
        }
    }

    if (nameCol != nullptr) {
        m_dataViewCtrl->SetExpanderColumn(nameCol);
    }
    m_needsInitialColumnWidths = true;
    ApplyConfiguredColumnWidths();
}

void FileTreeViewPanel::ApplyConfiguredColumnWidths() {
    if (m_dataViewCtrl->GetColumnCount() == 0) {
        return;
    }
    wxDataViewColumn* nameCol = m_dataViewCtrl->GetColumn(0);
    if (nameCol == nullptr) {
        return;
    }

    const int clientWidth = m_dataViewCtrl->GetClientSize().GetWidth();
    int extraWidthSum = 0;
    for (std::size_t i = 0; i < m_options.extraColumns.size(); ++i) {
        wxDataViewColumn* extraCol = m_dataViewCtrl->GetColumn(static_cast<unsigned int>(i + 1));
        if (extraCol == nullptr) {
            continue;
        }
        const int configuredWidth = m_options.extraColumns[i].width;
        if (configuredWidth == wxCOL_WIDTH_AUTOSIZE) {
            extraCol->SetWidth(wxCOL_WIDTH_AUTOSIZE);
            extraWidthSum += std::max(extraCol->GetWidth(), extraCol->GetMinWidth());
        } else {
            const int width = configuredWidth > 0 ? configuredWidth : FromDIP(wxDVC_DEFAULT_WIDTH);
            extraCol->SetWidth(width);
            extraWidthSum += width;
        }
    }

    if (m_options.nameColumnWidth == wxCOL_WIDTH_AUTOSIZE) {
        nameCol->SetWidth(wxCOL_WIDTH_AUTOSIZE);
        return;
    }

    int nameWidth = m_options.nameColumnWidth;
    if (nameWidth <= 0) {
        const int minNameWidth = nameCol->GetMinWidth();
        if (clientWidth > 0) {
            nameWidth = std::max(minNameWidth, clientWidth - extraWidthSum);
        } else {
            nameWidth = std::max(minNameWidth, FromDIP(200));
        }
    }
    nameCol->SetWidth(nameWidth);
}

void FileTreeViewPanel::FitSingleNameColumnToClientWidth() {
    if (m_options.showHeader || !m_options.extraColumns.empty() || m_options.nameColumnWidth == wxCOL_WIDTH_AUTOSIZE ||
        m_options.nameColumnWidth > 0) {
        return;
    }
    if (m_dataViewCtrl->GetColumnCount() == 0) {
        return;
    }
    wxDataViewColumn* nameCol = m_dataViewCtrl->GetColumn(0);
    if (nameCol == nullptr) {
        return;
    }
    const int clientWidth = m_dataViewCtrl->GetClientSize().GetWidth();
    if (clientWidth <= 0) {
        return;
    }
    const int targetWidth = std::max(nameCol->GetMinWidth(), clientWidth);
    if (nameCol->GetWidth() != targetWidth) {
        nameCol->SetWidth(targetWidth);
    }
}

void FileTreeViewPanel::ScheduleInitialColumnWidthsIfReady() {
    if (!m_needsInitialColumnWidths || !IsShownOnScreen() || m_dataViewCtrl->GetClientSize().GetWidth() <= 0) {
        return;
    }
    m_needsInitialColumnWidths = false;
    CallAfter([this] { ApplyConfiguredColumnWidths(); });
}

void FileTreeViewPanel::SetTree(std::vector<FileTreeViewNode> rootNodes, const std::optional<wxString>& selectId,
                                ScrollBehavior scrollBehavior) {
    const std::set<wxString> expandedIds = CaptureExpandedIds();

    wxString savedTopId;
    if (scrollBehavior == ScrollBehavior::KeepPosition) {
        const wxDataViewItem topItem = m_dataViewCtrl->GetTopItem();
        const ModelNode* topNode = topItem.IsOk() ? FileTreeViewModel::NodeFromItem(topItem) : nullptr;
        if (topNode != nullptr && !topNode->isPlaceholder && !topNode->data.id.IsEmpty()) {
            savedTopId = topNode->data.id;
        }
    }

    std::vector<wxString> savedSelectedIds;
    if (!selectId) {
        savedSelectedIds = GetSelectedIds();
    }

    SetNameEditing(false);

    m_suppressSelectionEvents = true;
    m_suppressExpansionEvents = true;
    m_model->ReplaceRoot(std::move(rootNodes));

    if (!expandedIds.empty()) {
        RestoreExpandedIds(expandedIds);
    }

    wxDataViewItemArray restoredSelections;
    if (selectId) {
        if (const ModelNode* node = FindNodeById(*selectId)) {
            restoredSelections.Add(FileTreeViewModel::ItemFromNode(node));
        }
    } else {
        for (const wxString& id : savedSelectedIds) {
            if (const ModelNode* node = FindNodeById(id)) {
                restoredSelections.Add(FileTreeViewModel::ItemFromNode(node));
            }
        }
    }

    if (!restoredSelections.IsEmpty()) {
        m_dataViewCtrl->SetSelections(restoredSelections);
        m_dataViewCtrl->SetCurrentItem(restoredSelections[0]);
        if (scrollBehavior == ScrollBehavior::ResetToTop) {
            m_dataViewCtrl->EnsureVisible(restoredSelections[0]);
        }
    }

    if (scrollBehavior == ScrollBehavior::KeepPosition && !savedTopId.IsEmpty()) {
        if (const ModelNode* topNode = FindNodeById(savedTopId)) {
            ScrollToNode(topNode);
        }
    }

    m_suppressExpansionEvents = false;
    m_suppressSelectionEvents = false;
}

void FileTreeViewPanel::ClearTree() {
    SetTree({}, std::nullopt, ScrollBehavior::ResetToTop);
}

void FileTreeViewPanel::SetExtraColumns(std::vector<ColumnSpec> columns) {
    m_options.extraColumns = std::move(columns);
    RebuildColumns();
    RefreshRows();
}

void FileTreeViewPanel::SetKeyboardLayout(FileBrowserKeyboardLayout layout) {
    m_keyboardBindings.SetFileBrowserLayout(layout);
}

void FileTreeViewPanel::ExpandAll() {
    m_suppressExpansionEvents = true;
    ExpandAllContainers(m_model->GetRootNode());
    m_suppressExpansionEvents = false;
}

void FileTreeViewPanel::CollapseAll() {
    m_suppressExpansionEvents = true;
    CollapseAllContainers(m_model->GetRootNode());
    m_suppressExpansionEvents = false;
}

bool FileTreeViewPanel::ExpandItemById(const wxString& id) {
    const ModelNode* node = FindNodeById(id);
    if (node == nullptr || !node->data.isContainer) {
        return false;
    }
    m_suppressExpansionEvents = true;
    m_dataViewCtrl->Expand(FileTreeViewModel::ItemFromNode(node));
    m_suppressExpansionEvents = false;
    return true;
}

bool FileTreeViewPanel::CollapseItemById(const wxString& id) {
    const ModelNode* node = FindNodeById(id);
    if (node == nullptr || !node->data.isContainer) {
        return false;
    }
    m_suppressExpansionEvents = true;
    m_dataViewCtrl->Collapse(FileTreeViewModel::ItemFromNode(node));
    m_suppressExpansionEvents = false;
    return true;
}

bool FileTreeViewPanel::SelectItemById(const wxString& id, bool notify) {
    const ModelNode* node = FindNodeById(id);
    if (node == nullptr) {
        return false;
    }
    SelectSingleNode(node, notify);
    return true;
}

void FileTreeViewPanel::ClearSelection() {
    m_suppressSelectionEvents = true;
    m_dataViewCtrl->UnselectAll();
    m_suppressSelectionEvents = false;
}

void FileTreeViewPanel::RefreshRows() {
    m_dataViewCtrl->Refresh();
}

std::vector<wxString> FileTreeViewPanel::GetSelectedIds() const {
    wxDataViewItemArray selections;
    m_dataViewCtrl->GetSelections(selections);
    std::vector<wxString> ids;
    ids.reserve(selections.size());
    for (const wxDataViewItem& item : selections) {
        const ModelNode* node = FileTreeViewModel::NodeFromItem(item);
        if (node != nullptr && !node->isPlaceholder && !node->data.id.IsEmpty()) {
            ids.push_back(node->data.id);
        }
    }
    return ids;
}

std::optional<wxString> FileTreeViewPanel::GetFocusedId() const {
    if (!ContainsFocus(m_dataViewCtrl)) {
        return std::nullopt;
    }
    if (m_dataViewCtrl->GetSelectedItemsCount() != 1) {
        return std::nullopt;
    }
    const wxDataViewItem item = m_dataViewCtrl->GetSelection();
    const ModelNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node == nullptr || node->isPlaceholder || node->data.id.IsEmpty()) {
        return std::nullopt;
    }
    return node->data.id;
}

std::vector<wxString> FileTreeViewPanel::GetAllLeafIds() const {
    std::vector<ModelNode*> nodes;
    CollectNodes(m_model->GetRootNode(), nodes, true, true);
    std::vector<wxString> ids;
    ids.reserve(nodes.size());
    std::ranges::transform(nodes, std::back_inserter(ids), [](const ModelNode* node) { return node->data.id; });
    return ids;
}

std::vector<wxString> FileTreeViewPanel::GetAllItemIds() const {
    std::vector<ModelNode*> nodes;
    CollectNodes(m_model->GetRootNode(), nodes, true, false);
    std::vector<wxString> ids;
    ids.reserve(nodes.size());
    std::ranges::transform(nodes, std::back_inserter(ids), [](const ModelNode* node) { return node->data.id; });
    return ids;
}

bool FileTreeViewPanel::HasFindFocus() const {
    return ContainsFocus(m_dataViewCtrl) && !IsEditingName();
}

bool FileTreeViewPanel::FindName(const wxString& text, const TextSearchOptions& options) {
    if (text.empty() || !IsShownOnScreen() || IsEditingName()) {
        return false;
    }

    std::vector<ModelNode*> nodes;
    CollectNodes(m_model->GetRootNode(), nodes, true, false);
    if (nodes.empty()) {
        return false;
    }

    const int count = static_cast<int>(nodes.size());
    const int step = options.backwards ? -1 : 1;
    const int first = options.backwards ? count - 1 : 0;
    int index = first;
    const wxDataViewItem selected = m_dataViewCtrl->GetSelection();
    if (selected.IsOk()) {
        const ModelNode* selectedNode = FileTreeViewModel::NodeFromItem(selected);
        for (int i = 0; i < count; ++i) {
            if (nodes[static_cast<std::size_t>(i)] == selectedNode) {
                index = i + step;
                break;
            }
        }
    }

    const TextSearchOptions matchOptions{.matchCase = options.matchCase, .wholeWord = options.wholeWord};
    for (int visited = 0; visited < count; ++visited, index += step) {
        if (index < 0 || index >= count) {
            if (!options.wrap) {
                break;
            }
            index = first;
        }
        const ModelNode* node = nodes[static_cast<std::size_t>(index)];
        if (node->data.searchable && FindTextMatch(node->data.label, text, matchOptions).has_value()) {
            SelectSingleNode(node, true);
            return true;
        }
    }
    return false;
}

void FileTreeViewPanel::FocusTree() {
    if (IsShownOnScreen()) {
        m_dataViewCtrl->SetFocus();
    }
}

int FileTreeViewPanel::ShowPopupMenu(wxMenu& menu) {
    return m_dataViewCtrl->GetPopupMenuSelectionFromUser(menu);
}

bool FileTreeViewPanel::IsEditingName() const {
    wxDataViewColumn* col0 = m_dataViewCtrl->GetColumn(0);
    const bool hasEditorCtrl = col0 != nullptr && col0->GetRenderer()->GetEditorCtrl() != nullptr;
    return hasEditorCtrl || (m_macFieldEditorActive && wxWindow::FindFocus() == nullptr);
}

void FileTreeViewPanel::BeginRenameById(const wxString& id) {
    if (!m_options.allowInlineRename) {
        return;
    }
    const ModelNode* node = FindNodeById(id);
    if (node == nullptr) {
        return;
    }
    if (m_callbacks.canRenameItem && !m_callbacks.canRenameItem(id)) {
        return;
    }
    const wxDataViewItem item = FileTreeViewModel::ItemFromNode(node);
    m_dataViewCtrl->SetFocus();
    m_dataViewCtrl->EditItem(item, m_dataViewCtrl->GetColumn(0));
    if (IsMacOsPlatform()) {
        SetNameEditing(wxWindow::FindFocus() == nullptr);
    }
}

wxDataViewCtrl* FileTreeViewPanel::GetDataViewCtrl() const {
    return m_dataViewCtrl;
}

KeyboardBindings& FileTreeViewPanel::GetKeyboardBindings() {
    return m_keyboardBindings;
}

const FileTreeViewPanel::Options& FileTreeViewPanel::GetViewOptions() const {
    return m_options;
}

void FileTreeViewPanel::SetViewCallbacks(Callbacks callbacks) {
    m_callbacks = std::move(callbacks);
}

void FileTreeViewPanel::CollectNodes(const ModelNode* parent, std::vector<ModelNode*>& outNodes, bool addressableOnly,
                                     bool leavesOnly) {
    if (parent == nullptr) {
        return;
    }
    for (const auto& child : parent->children) {
        const bool include = (!addressableOnly || (!child->isPlaceholder && !child->data.id.IsEmpty())) &&
                             (!leavesOnly || !child->data.isContainer);
        if (include) {
            outNodes.push_back(child.get());
        }
        if (child->data.isContainer) {
            CollectNodes(child.get(), outNodes, addressableOnly, leavesOnly);
        }
    }
}

FileTreeViewPanel::ModelNode* FileTreeViewPanel::FindNodeById(const wxString& id) const {
    return m_model->FindNodeById(id);
}

std::set<wxString> FileTreeViewPanel::CaptureExpandedIds() const {
    std::set<wxString> expanded;
    CaptureExpandedNodes(m_dataViewCtrl, m_model->GetRootNode(), expanded);
    return expanded;
}

void FileTreeViewPanel::RestoreExpandedIds(const std::set<wxString>& expandedIds) {
    RestoreExpandedNodes(m_dataViewCtrl, m_model->GetRootNode(), expandedIds);
}

void FileTreeViewPanel::ExpandAllContainers(const ModelNode* parent) {
    if (parent == nullptr) {
        return;
    }
    for (const auto& child : parent->children) {
        if (child->data.isContainer) {
            m_dataViewCtrl->Expand(FileTreeViewModel::ItemFromNode(child.get()));
            ExpandAllContainers(child.get());
        }
    }
}

void FileTreeViewPanel::CollapseAllContainers(const ModelNode* parent) {
    if (parent == nullptr) {
        return;
    }
    for (const auto& child : parent->children) {
        if (child->data.isContainer) {
            CollapseAllContainers(child.get());
            m_dataViewCtrl->Collapse(FileTreeViewModel::ItemFromNode(child.get()));
        }
    }
}

void FileTreeViewPanel::ScrollToNode(const ModelNode* node) {
    if (node == nullptr) {
        return;
    }
    const ModelNode* last = m_model->GetRootNode();
    while (last != nullptr && !last->children.empty()) {
        last = last->children.back().get();
    }
    if (last != nullptr && last != m_model->GetRootNode()) {
        m_dataViewCtrl->EnsureVisible(FileTreeViewModel::ItemFromNode(last));
    }
    m_dataViewCtrl->EnsureVisible(FileTreeViewModel::ItemFromNode(node));
}

void FileTreeViewPanel::SelectSingleNode(const ModelNode* node, bool notify) {
    if (node == nullptr) {
        return;
    }
    const wxDataViewItem item = FileTreeViewModel::ItemFromNode(node);
    m_suppressSelectionEvents = true;
    wxDataViewItemArray selection;
    selection.Add(item);
    m_dataViewCtrl->SetSelections(selection);
    m_dataViewCtrl->SetCurrentItem(item);
    m_dataViewCtrl->EnsureVisible(item);
    m_suppressSelectionEvents = false;

    if (notify && !node->isPlaceholder && !node->data.id.IsEmpty() && m_callbacks.onSelectionChanged) {
        m_callbacks.onSelectionChanged(node->data.id);
    }
}

void FileTreeViewPanel::SetNameEditing(bool editing) {
    if (editing) {
        m_keyboardBindings.ResetTypeAhead();
    }
    m_macFieldEditorActive = editing && IsMacOsPlatform();
    if (m_notifiedEditing != editing) {
        m_notifiedEditing = editing;
        if (m_callbacks.onEditingStateChanged) {
            m_callbacks.onEditingStateChanged(editing);
        }
    }
}

void FileTreeViewPanel::HandleSelectionChanged(wxDataViewEvent& event) {
    if (m_suppressSelectionEvents) {
        event.Skip();
        return;
    }
    if (m_dataViewCtrl->GetSelectedItemsCount() == 1) {
        const wxDataViewItem item = m_dataViewCtrl->GetSelection();
        const ModelNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
        if (node != nullptr && !node->isPlaceholder && !node->data.id.IsEmpty() && m_callbacks.onSelectionChanged) {
            m_callbacks.onSelectionChanged(node->data.id);
        }
    }
    event.Skip();
}

void FileTreeViewPanel::HandleItemActivated(wxDataViewEvent& event) {
    // wxOSX sends a column-less activation for Return before sending the key event.
    if (IsMacOsPlatform() && event.GetColumn() == -1) {
        event.Skip();
        return;
    }
    const wxDataViewItem item = event.GetItem();
    const ModelNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node == nullptr || node->isPlaceholder) {
        return;
    }
    if (node->data.id.IsEmpty()) {
        if (node->data.isContainer) {
            if (m_dataViewCtrl->IsExpanded(item)) {
                m_dataViewCtrl->Collapse(item);
            } else {
                m_dataViewCtrl->Expand(item);
            }
        }
        return;
    }
    if (m_callbacks.onItemActivated) {
        m_callbacks.onItemActivated(node->data.id);
    }
}

void FileTreeViewPanel::HandleItemExpanding(wxDataViewEvent& event) {
    if (m_suppressExpansionEvents) {
        event.Skip();
        return;
    }
    const wxDataViewItem item = event.GetItem();
    const ModelNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node != nullptr && !node->isPlaceholder && !node->data.id.IsEmpty() && m_callbacks.onItemExpanding) {
        m_callbacks.onItemExpanding(node->data.id);
    }
    event.Skip();
}

void FileTreeViewPanel::HandleItemCollapsed(wxDataViewEvent& event) {
    if (m_suppressExpansionEvents) {
        event.Skip();
        return;
    }
    const wxDataViewItem item = event.GetItem();
    const ModelNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node != nullptr && !node->isPlaceholder && !node->data.id.IsEmpty() && m_callbacks.onItemCollapsed) {
        m_callbacks.onItemCollapsed(node->data.id);
    }
    event.Skip();
}

void FileTreeViewPanel::HandleItemContextMenu(wxDataViewEvent& event) {
    const wxDataViewItem item = event.GetItem();
    const ModelNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    wxString clickedId;
    if (item.IsOk() && node != nullptr && !node->isPlaceholder && !node->data.id.IsEmpty()) {
        clickedId = node->data.id;
        if (!m_dataViewCtrl->IsSelected(item)) {
            m_suppressSelectionEvents = true;
            m_dataViewCtrl->UnselectAll();
            m_dataViewCtrl->Select(item);
            m_suppressSelectionEvents = false;
        }
    }
    if (m_callbacks.onContextMenu) {
        m_callbacks.onContextMenu(clickedId, GetSelectedIds());
    }
}

void FileTreeViewPanel::HandleItemStartEditing(wxDataViewEvent& event) {
    if (!m_options.allowInlineRename) {
        event.Veto();
        return;
    }
    const wxDataViewItem item = event.GetItem();
    const ModelNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node == nullptr || node->isPlaceholder || node->data.id.IsEmpty() ||
        m_dataViewCtrl->GetSelectedItemsCount() != 1) {
        event.Veto();
        return;
    }
    if (m_callbacks.canRenameItem && !m_callbacks.canRenameItem(node->data.id)) {
        event.Veto();
        return;
    }
    SetNameEditing(true);
}

void FileTreeViewPanel::HandleItemEditingDone(wxDataViewEvent& event) {
    SetNameEditing(false);
    event.Skip();
}

void FileTreeViewPanel::HandleNameEdited(const wxDataViewItem& item, const wxString& newName) {
    const ModelNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node == nullptr || node->isPlaceholder || node->data.id.IsEmpty() || node->data.label == newName) {
        return;
    }
    if (m_callbacks.canRenameItem && !m_callbacks.canRenameItem(node->data.id)) {
        return;
    }
    if (m_callbacks.onItemRenamed) {
        const wxString id = node->data.id;
        CallAfter([this, id, newName] { m_callbacks.onItemRenamed(id, newName); });
    }
}

void FileTreeViewPanel::HandleIdle(wxIdleEvent& event) {
    ScheduleInitialColumnWidthsIfReady();
    event.Skip();
}

void FileTreeViewPanel::HandleShow(wxShowEvent& event) {
    if (event.IsShown()) {
        ScheduleInitialColumnWidthsIfReady();
    }
    event.Skip();
}

void FileTreeViewPanel::HandleDataViewSize(wxSizeEvent& event) {
    if (m_needsInitialColumnWidths) {
        ScheduleInitialColumnWidthsIfReady();
    } else {
        FitSingleNameColumnToClientWidth();
    }
    event.Skip();
}

void FileTreeViewPanel::HandleTreeFocus(wxFocusEvent& event) {
    m_keyboardBindings.ResetTypeAhead();
    // An unchanged wxOSX edit can return focus without an editing-done event.
    SetNameEditing(false);
    event.Skip();
}

void FileTreeViewPanel::HandleTreeChar(wxKeyEvent& event) {
    if (!HasFindFocus()) {
        event.Skip();
        return;
    }

    const auto prefix = m_keyboardBindings.HandleTypeAheadKey(event);
    if (!prefix) {
        event.Skip();
        return;
    }
    if (prefix->length() < 2) {
        return;
    }

    std::vector<ModelNode*> nodes;
    CollectNodes(m_model->GetRootNode(), nodes, true, false);
    for (const ModelNode* node : nodes) {
        if (!node->data.searchable || node->data.label.Left(prefix->length()).CmpNoCase(*prefix) != 0) {
            continue;
        }
        SelectSingleNode(node, true);
        return;
    }
}
