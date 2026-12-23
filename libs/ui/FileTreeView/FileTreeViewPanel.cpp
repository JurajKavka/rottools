#include "FileTreeViewPanel.h"

#include <wx/menu.h>
#include <wx/sizer.h>

#include <algorithm>
#include <iterator>
#include <numeric>
#include <utility>

namespace {

bool LessIgnoreCase(const wxString& left, const wxString& right) {
    const int cmp = left.CmpNoCase(right);
    if (cmp != 0) {
        return cmp < 0;
    }
    return left < right;
}

std::vector<wxString> SplitRelativePathSegments(const wxString& relativePath) {
    std::vector<wxString> segments;
    wxString current;
    for (const wxUniChar ch : relativePath) {
        if (ch == '/' || ch == '\\') {
            if (!current.IsEmpty()) {
                segments.push_back(current);
                current.clear();
            }
        } else {
            current += ch;
        }
    }
    if (!current.IsEmpty()) {
        segments.push_back(current);
    }
    return segments;
}

FileTreeViewNode* FindOrCreateContainerChild(FileTreeViewNode* parent, const wxString& label, bool isGroup) {
    const auto it = std::ranges::find_if(parent->children, [&label, isGroup](const auto& child) {
        return child->isContainer && child->label == label && child->isGroup == isGroup;
    });
    if (it != parent->children.end()) {
        return it->get();
    }

    auto created = std::make_unique<FileTreeViewNode>();
    created->label = label;
    created->icon = FileTreeViewNode::IconKind::Folder;
    created->isDirectory = !isGroup;
    created->isContainer = true;
    created->isGroup = isGroup;
    created->parent = parent;
    FileTreeViewNode* raw = created.get();
    parent->children.push_back(std::move(created));
    return raw;
}

void CompactAndSortNode(FileTreeViewNode* node, bool compactFolders, bool sortItems) {
    for (const auto& child : node->children) {
        if (child->isContainer) {
            CompactAndSortNode(child.get(), compactFolders, sortItems);
        }
    }

    if (compactFolders && node->parent != nullptr && !node->isGroup && node->id.IsEmpty() &&
        node->children.size() == 1 && node->children.front()->isContainer && !node->children.front()->isGroup &&
        node->children.front()->id.IsEmpty()) {
        std::unique_ptr<FileTreeViewNode> singleChild = std::move(node->children.front());
        node->label += "/" + singleChild->label;
        node->children = std::move(singleChild->children);
        for (const auto& grandchild : node->children) {
            grandchild->parent = node;
        }
    }

    if (!sortItems) {
        return;
    }

    std::ranges::sort(node->children,
                      [](const std::unique_ptr<FileTreeViewNode>& a, const std::unique_ptr<FileTreeViewNode>& b) {
                          if (a->id == ".." || b->id == "..") {
                              return a->id == ".." && b->id != "..";
                          }
                          if (a->isDirectory != b->isDirectory) {
                              return a->isDirectory > b->isDirectory;
                          }
                          if (a->label != b->label) {
                              return LessIgnoreCase(a->label, b->label);
                          }
                          return a->id < b->id;
                      });
}

void AttachLazyPlaceholderIfNeeded(FileTreeViewNode* node, const std::set<wxString>& lazyIds) {
    for (const auto& child : node->children) {
        if (child->isContainer) {
            AttachLazyPlaceholderIfNeeded(child.get(), lazyIds);
        }
    }
    if (node->isContainer && !node->id.IsEmpty() && lazyIds.contains(node->id) && node->children.empty()) {
        auto placeholder = std::make_unique<FileTreeViewNode>();
        placeholder->label = _("Loading...");
        placeholder->icon = FileTreeViewNode::IconKind::DefaultFile;
        placeholder->dimRow = true;
        placeholder->parent = node;
        node->children.push_back(std::move(placeholder));
    }
}

void AssignItemFieldsToNode(const FileTreeViewPanel::Item& item, FileTreeViewNode* node, const wxString& fallbackLabel,
                            bool flatListMode) {
    node->id = item.id;
    if (flatListMode && !item.listLabel.IsEmpty()) {
        node->label = item.listLabel;
    } else {
        node->label = item.label.IsEmpty() ? fallbackLabel : item.label;
    }
    node->icon = item.icon;
    node->isDirectory = item.isDirectory;
    node->isContainer = !flatListMode && item.isDirectory;
    node->dimRow = item.dimRow;
    node->primaryStyle = item.primaryStyle;
    node->extraColumns = item.extraColumns;
    node->extraColumnStyles = item.extraColumnStyles;
}

}  // namespace

FileTreeViewPanel::FileTreeViewPanel(wxWindow* parent) : FileTreeViewPanel(parent, {}, {}) {}

FileTreeViewPanel::FileTreeViewPanel(wxWindow* parent, Options options, Callbacks callbacks)
    : wxPanel(parent),
      m_options(std::move(options)),
      m_callbacks(std::move(callbacks)),
      m_dataViewCtrl(new wxDataViewCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxDV_ROW_LINES | (m_options.showHeader ? 0 : wxDV_NO_HEADER) |
                                            (m_options.allowMultipleSelection ? wxDV_MULTIPLE : 0))),
      m_model(new FileTreeViewModel(std::bind_front(&FileTreeViewPanel::HandleNameEdited, this))),
      m_keyboardBindings(*m_dataViewCtrl) {
    m_dataViewCtrl->AssociateModel(m_model.get());
    RebuildColumns();

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(m_dataViewCtrl, 1, wxEXPAND | wxALL, 0);
    SetSizer(sizer);

    Bind(wxEVT_IDLE, &FileTreeViewPanel::HandleIdle, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, &FileTreeViewPanel::HandleSelectionChanged, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, &FileTreeViewPanel::HandleItemActivated, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_EXPANDING, &FileTreeViewPanel::HandleItemExpanding, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_COLLAPSED, &FileTreeViewPanel::HandleItemCollapsed, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_CONTEXT_MENU, &FileTreeViewPanel::HandleItemContextMenu, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_COLUMN_HEADER_CLICK, &FileTreeViewPanel::HandleColumnHeaderClick, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_START_EDITING, &FileTreeViewPanel::HandleItemStartEditing, this);
    m_dataViewCtrl->Bind(wxEVT_DATAVIEW_ITEM_EDITING_DONE, &FileTreeViewPanel::HandleItemEditingDone, this);
    m_dataViewCtrl->Bind(wxEVT_SET_FOCUS, &FileTreeViewPanel::HandleTreeFocus, this);
    m_dataViewCtrl->Bind(wxEVT_KEY_DOWN, &FileTreeViewPanel::HandleTreeKeyDown, this);
    m_dataViewCtrl->Bind(wxEVT_CHAR, &FileTreeViewPanel::HandleTreeChar, this);
}

FileTreeViewPanel::~FileTreeViewPanel() {
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_SELECTION_CHANGED, &FileTreeViewPanel::HandleSelectionChanged, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_ACTIVATED, &FileTreeViewPanel::HandleItemActivated, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_EXPANDING, &FileTreeViewPanel::HandleItemExpanding, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_COLLAPSED, &FileTreeViewPanel::HandleItemCollapsed, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_CONTEXT_MENU, &FileTreeViewPanel::HandleItemContextMenu, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_COLUMN_HEADER_CLICK, &FileTreeViewPanel::HandleColumnHeaderClick, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_START_EDITING, &FileTreeViewPanel::HandleItemStartEditing, this);
    m_dataViewCtrl->Unbind(wxEVT_DATAVIEW_ITEM_EDITING_DONE, &FileTreeViewPanel::HandleItemEditingDone, this);
    m_dataViewCtrl->Unbind(wxEVT_SET_FOCUS, &FileTreeViewPanel::HandleTreeFocus, this);
    m_dataViewCtrl->Unbind(wxEVT_KEY_DOWN, &FileTreeViewPanel::HandleTreeKeyDown, this);
    m_dataViewCtrl->Unbind(wxEVT_CHAR, &FileTreeViewPanel::HandleTreeChar, this);
}

void FileTreeViewPanel::RebuildColumns() {
    m_dataViewCtrl->ClearColumns();
    const wxDataViewCellMode nameCellMode =
        m_options.allowInlineRename ? wxDATAVIEW_CELL_EDITABLE : wxDATAVIEW_CELL_INERT;
    const int nameWidth =
        m_options.nameColumnWidth > 0 ? FromDIP(m_options.nameColumnWidth) : m_options.nameColumnWidth;
    wxDataViewColumn* nameCol = m_dataViewCtrl->AppendIconTextColumn(m_options.nameColumnTitle, 0, nameCellMode,
                                                                     nameWidth, wxALIGN_NOT, wxDATAVIEW_COL_RESIZABLE);
    m_dataViewCtrl->SetExpanderColumn(nameCol);

    for (std::size_t i = 0; i < m_options.extraColumns.size(); ++i) {
        const ColumnSpec& col = m_options.extraColumns[i];
        const int colWidth = col.width > 0 ? FromDIP(col.width) : col.width;
        m_dataViewCtrl->AppendTextColumn(col.title, static_cast<unsigned int>(i + 1), wxDATAVIEW_CELL_INERT, colWidth,
                                         col.alignment, col.flags);
    }
}

void FileTreeViewPanel::SetItems(std::vector<Item> items, const std::optional<wxString>& selectId,
                                 ScrollBehavior scrollBehavior) {
    const std::set<wxString> expandedIds = CaptureExpandedIds();
    m_items = std::move(items);
    RebuildModel(selectId, scrollBehavior, expandedIds);
}

void FileTreeViewPanel::ClearItems() {
    m_items.clear();
    RebuildModel(std::nullopt, ScrollBehavior::ResetToTop, {});
}

void FileTreeViewPanel::SetLayoutMode(LayoutMode layout) {
    if (m_options.layout == layout) {
        return;
    }
    const auto selected = GetSelectedIds();
    const std::optional<wxString> selectId =
        selected.size() == 1 ? std::optional<wxString>(selected.front()) : std::nullopt;
    m_options.layout = layout;
    RebuildModel(selectId, ScrollBehavior::ResetToTop, {});
}

FileTreeViewPanel::LayoutMode FileTreeViewPanel::GetLayoutMode() const {
    return m_options.layout;
}

void FileTreeViewPanel::SetCompactFolders(bool compact) {
    if (m_options.compactFolders == compact) {
        return;
    }
    const auto selected = GetSelectedIds();
    const std::optional<wxString> selectId =
        selected.size() == 1 ? std::optional<wxString>(selected.front()) : std::nullopt;
    m_options.compactFolders = compact;
    RebuildModel(selectId, ScrollBehavior::ResetToTop, CaptureExpandedIds());
}

void FileTreeViewPanel::SetNameColumnTitle(const wxString& title) {
    m_options.nameColumnTitle = title;
    if (m_dataViewCtrl->GetColumnCount() > 0) {
        if (wxDataViewColumn* col0 = m_dataViewCtrl->GetColumn(0)) {
            col0->SetTitle(title);
        }
    }
}

void FileTreeViewPanel::SetExtraColumnTitle(std::size_t extraIndex, const wxString& title) {
    if (extraIndex >= m_options.extraColumns.size()) {
        return;
    }
    m_options.extraColumns[extraIndex].title = title;
    const auto colIdx = static_cast<unsigned int>(extraIndex + 1);
    if (colIdx < m_dataViewCtrl->GetColumnCount()) {
        if (wxDataViewColumn* col = m_dataViewCtrl->GetColumn(colIdx)) {
            col->SetTitle(title);
        }
    }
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
    ExpandAllContainers(m_model->GetRootNode());
}

void FileTreeViewPanel::CollapseAll() {
    CollapseAllContainers(m_model->GetRootNode());
}

bool FileTreeViewPanel::ExpandItemById(const wxString& id) {
    const FileTreeViewNode* node = FindNodeById(id);
    if (node == nullptr || !node->isContainer) {
        return false;
    }
    m_suppressExpansionEvents = true;
    m_dataViewCtrl->Expand(FileTreeViewModel::ItemFromNode(node));
    m_suppressExpansionEvents = false;
    return true;
}

bool FileTreeViewPanel::SelectItemById(const wxString& id, bool notify) {
    const FileTreeViewNode* node = FindNodeById(id);
    if (node == nullptr) {
        return false;
    }
    SelectSingleNode(node, notify);
    return true;
}

void FileTreeViewPanel::SelectAllItems(bool notify) {
    std::vector<FileTreeViewNode*> nodes;
    CollectVisibleNodes(m_model->GetRootNode(), nodes, true, false);
    wxDataViewItemArray itemsToSelect;
    for (const FileTreeViewNode* node : nodes) {
        if (node->id != "..") {
            itemsToSelect.Add(FileTreeViewModel::ItemFromNode(node));
        }
    }
    m_suppressSelectionEvents = true;
    m_dataViewCtrl->SetSelections(itemsToSelect);
    if (!itemsToSelect.IsEmpty()) {
        m_dataViewCtrl->SetCurrentItem(itemsToSelect[0]);
    }
    m_suppressSelectionEvents = false;

    if (notify) {
        const std::vector<wxString> selectedIds = GetSelectedIds();
        if (selectedIds.size() == 1 && m_callbacks.onSelectionChanged) {
            m_callbacks.onSelectionChanged(selectedIds.front());
        }
        if (m_callbacks.onMultiSelectionChanged) {
            m_callbacks.onMultiSelectionChanged(selectedIds);
        }
    }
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
        const FileTreeViewNode* node = FileTreeViewModel::NodeFromItem(item);
        if (node != nullptr && !node->isPendingInline && !node->id.IsEmpty()) {
            ids.push_back(node->id);
        }
    }
    return ids;
}

std::optional<wxString> FileTreeViewPanel::GetFocusedId() const {
    if (!ContainsFocus(m_dataViewCtrl)) {
        return std::nullopt;
    }
    return GetCurrentItemId();
}

std::optional<wxString> FileTreeViewPanel::GetCurrentItemId() const {
    wxDataViewItem item = m_dataViewCtrl->GetCurrentItem();
    if (!item.IsOk()) {
        wxDataViewItemArray selections;
        m_dataViewCtrl->GetSelections(selections);
        if (!selections.IsEmpty()) {
            item = selections[0];
        }
    }
    const FileTreeViewNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node == nullptr || node->isPendingInline || node->id.IsEmpty()) {
        return std::nullopt;
    }
    return node->id;
}

std::vector<wxString> FileTreeViewPanel::GetAllLeafIds() const {
    std::vector<FileTreeViewNode*> nodes;
    CollectVisibleNodes(m_model->GetRootNode(), nodes, true, true);
    std::vector<wxString> ids;
    ids.reserve(nodes.size());
    std::ranges::transform(nodes, std::back_inserter(ids), [](const FileTreeViewNode* node) { return node->id; });
    return ids;
}

std::vector<wxString> FileTreeViewPanel::GetAllItemIds() const {
    std::vector<FileTreeViewNode*> nodes;
    CollectVisibleNodes(m_model->GetRootNode(), nodes, true, false);
    std::vector<wxString> ids;
    ids.reserve(nodes.size());
    std::ranges::transform(nodes, std::back_inserter(ids), [](const FileTreeViewNode* node) { return node->id; });
    return ids;
}

bool FileTreeViewPanel::HasFindFocus() const {
    return ContainsFocus(m_dataViewCtrl) && !IsEditingName();
}

bool FileTreeViewPanel::FindName(const wxString& text, const TextSearchOptions& options) {
    if (text.empty() || !IsShownOnScreen() || IsEditingName()) {
        return false;
    }

    std::vector<FileTreeViewNode*> nodes;
    CollectVisibleNodes(m_model->GetRootNode(), nodes, true, false);
    if (nodes.empty()) {
        return false;
    }

    const int count = static_cast<int>(nodes.size());
    const int step = options.backwards ? -1 : 1;
    const int first = options.backwards ? count - 1 : 0;
    int index = first;
    wxDataViewItem selected = m_dataViewCtrl->GetCurrentItem();
    if (!selected.IsOk()) {
        selected = m_dataViewCtrl->GetSelection();
    }
    if (selected.IsOk()) {
        const FileTreeViewNode* selectedNode = FileTreeViewModel::NodeFromItem(selected);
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
        const FileTreeViewNode* node = nodes[static_cast<std::size_t>(index)];
        if (node->id != ".." && FindTextMatch(node->label, text, matchOptions).has_value()) {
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
    return hasEditorCtrl || (m_editingName && wxWindow::FindFocus() == nullptr);
}

void FileTreeViewPanel::BeginRenameById(const wxString& id) {
    const FileTreeViewNode* node = FindNodeById(id);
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
        m_editingName = wxWindow::FindFocus() == nullptr;
    }
}

void FileTreeViewPanel::BeginInlineCreate(const wxString& parentId, const wxString& initialText, ItemIcon icon) {
    DiscardPendingInlineItem();
    m_dataViewCtrl->SetFocus();

    FileTreeViewNode* parentNode = parentId.IsEmpty() ? m_model->GetRootNode() : FindNodeById(parentId);
    if (parentNode == nullptr || !parentNode->isContainer) {
        parentNode = m_model->GetRootNode();
    }
    if (parentNode != m_model->GetRootNode()) {
        m_suppressExpansionEvents = true;
        m_dataViewCtrl->Expand(FileTreeViewModel::ItemFromNode(parentNode));
        m_suppressExpansionEvents = false;
    }

    std::size_t insertIndex = 0;
    while (insertIndex < parentNode->children.size() && parentNode->children[insertIndex]->isContainer) {
        ++insertIndex;
    }

    auto pending = std::make_unique<FileTreeViewNode>();
    pending->label = initialText;
    pending->icon = icon;
    pending->isPendingInline = true;
    m_pendingNode = pending.get();

    const wxDataViewItem item = m_model->InsertPendingChild(parentNode, insertIndex, std::move(pending));
    if (!item.IsOk()) {
        m_pendingNode = nullptr;
        return;
    }

    SelectSingleNode(m_pendingNode, false);
    m_dataViewCtrl->EditItem(item, m_dataViewCtrl->GetColumn(0));
    if (IsMacOsPlatform()) {
        const bool started = wxWindow::FindFocus() == nullptr;
        SetNameEditing(started);
        if (!started) {
            DiscardPendingInlineItem();
        }
    }
}

void FileTreeViewPanel::DiscardPendingInlineItem() {
    if (m_pendingNode == nullptr) {
        return;
    }
    FileTreeViewNode* pending = std::exchange(m_pendingNode, nullptr);
    m_model->RemovePendingNode(pending);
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

void FileTreeViewPanel::RebuildModel(const std::optional<wxString>& selectId, ScrollBehavior scrollBehavior,
                                     const std::set<wxString>& preserveExpandedIds) {
    ++m_treeGeneration;
    m_pendingNode = nullptr;
    SetNameEditing(false);

    wxString savedTopId;
    if (scrollBehavior == ScrollBehavior::KeepPosition) {
        const wxDataViewItem topItem = m_dataViewCtrl->GetTopItem();
        const FileTreeViewNode* topNode = topItem.IsOk() ? FileTreeViewModel::NodeFromItem(topItem) : nullptr;
        if (topNode != nullptr && !topNode->id.IsEmpty()) {
            savedTopId = topNode->id;
        }
    }

    std::vector<wxString> savedSelectedIds;
    if (!selectId) {
        savedSelectedIds = GetSelectedIds();
    }

    auto newRoot = std::make_unique<FileTreeViewNode>();
    newRoot->isContainer = true;
    std::set<wxString> lazyIds;

    for (const Item& item : m_items) {
        if (item.hasLazyChildren && !item.id.IsEmpty()) {
            lazyIds.insert(item.id);
        }

        FileTreeViewNode* targetParent = newRoot.get();
        if (!item.group.IsEmpty()) {
            targetParent = FindOrCreateContainerChild(targetParent, item.group, true);
        }

        const wxString pathForSegments = item.relativePath.IsEmpty() ? item.label : item.relativePath;
        if (m_options.layout == LayoutMode::Tree) {
            const std::vector<wxString> segments = SplitRelativePathSegments(pathForSegments);
            if (item.isDirectory) {
                FileTreeViewNode* container =
                    std::accumulate(segments.begin(), segments.end(), targetParent,
                                    [](FileTreeViewNode* current, const wxString& segment) {
                                        return FindOrCreateContainerChild(current, segment, false);
                                    });
                AssignItemFieldsToNode(item, container, segments.empty() ? item.label : segments.back(), false);
                continue;
            }
            if (segments.size() > 1) {
                for (std::size_t index = 0; index + 1 < segments.size(); ++index) {
                    targetParent = FindOrCreateContainerChild(targetParent, segments[index], false);
                }
            }
            auto leaf = std::make_unique<FileTreeViewNode>();
            leaf->parent = targetParent;
            AssignItemFieldsToNode(item, leaf.get(), segments.empty() ? item.label : segments.back(), false);
            targetParent->children.push_back(std::move(leaf));
        } else {
            auto row = std::make_unique<FileTreeViewNode>();
            row->parent = targetParent;
            AssignItemFieldsToNode(item, row.get(), pathForSegments, true);
            targetParent->children.push_back(std::move(row));
        }
    }

    CompactAndSortNode(newRoot.get(), m_options.layout == LayoutMode::Tree && m_options.compactFolders,
                       m_options.sortItems);
    if (m_options.layout == LayoutMode::Tree && !lazyIds.empty()) {
        AttachLazyPlaceholderIfNeeded(newRoot.get(), lazyIds);
    }

    m_suppressSelectionEvents = true;
    m_suppressExpansionEvents = true;
    m_model->ReplaceRoot(std::move(newRoot));

    if (m_options.layout == LayoutMode::Tree) {
        if (m_options.autoExpandAll) {
            ExpandAllContainers(m_model->GetRootNode());
        } else if (!preserveExpandedIds.empty()) {
            RestoreExpandedIds(preserveExpandedIds);
        }
    }

    wxDataViewItemArray restoredSelections;
    if (selectId) {
        if (const FileTreeViewNode* node = FindNodeById(*selectId)) {
            restoredSelections.Add(FileTreeViewModel::ItemFromNode(node));
        }
    } else {
        for (const wxString& id : savedSelectedIds) {
            if (const FileTreeViewNode* node = FindNodeById(id)) {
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
        if (const FileTreeViewNode* topNode = FindNodeById(savedTopId)) {
            ScrollToNode(topNode);
        }
    }

    m_suppressExpansionEvents = false;
    m_suppressSelectionEvents = false;
}

void FileTreeViewPanel::CollectVisibleNodes(const FileTreeViewNode* parent, std::vector<FileTreeViewNode*>& outNodes,
                                            bool addressableOnly, bool leavesOnly) {
    if (parent == nullptr) {
        return;
    }
    for (const auto& child : parent->children) {
        const bool include = (!addressableOnly || (!child->isPendingInline && !child->id.IsEmpty())) &&
                             (!leavesOnly || !child->isContainer);
        if (include) {
            outNodes.push_back(child.get());
        }
        if (child->isContainer) {
            CollectVisibleNodes(child.get(), outNodes, addressableOnly, leavesOnly);
        }
    }
}

FileTreeViewNode* FileTreeViewPanel::FindNodeById(const wxString& id) const {
    if (id.IsEmpty()) {
        return nullptr;
    }
    std::vector<FileTreeViewNode*> nodes;
    CollectVisibleNodes(m_model->GetRootNode(), nodes, true, false);
    const auto it = std::ranges::find_if(nodes, [&id](const FileTreeViewNode* node) { return node->id == id; });
    return it == nodes.end() ? nullptr : *it;
}

std::set<wxString> FileTreeViewPanel::CaptureExpandedIds() const {
    std::set<wxString> expanded;
    std::vector<FileTreeViewNode*> nodes;
    CollectVisibleNodes(m_model->GetRootNode(), nodes, true, false);
    for (const FileTreeViewNode* node : nodes) {
        if (node->isContainer && m_dataViewCtrl->IsExpanded(FileTreeViewModel::ItemFromNode(node))) {
            expanded.insert(node->id);
        }
    }
    return expanded;
}

void FileTreeViewPanel::RestoreExpandedIds(const std::set<wxString>& expandedIds) {
    std::vector<FileTreeViewNode*> nodes;
    CollectVisibleNodes(m_model->GetRootNode(), nodes, true, false);
    for (const FileTreeViewNode* node : nodes) {
        if (node->isContainer && expandedIds.contains(node->id)) {
            m_dataViewCtrl->Expand(FileTreeViewModel::ItemFromNode(node));
        }
    }
}

void FileTreeViewPanel::ExpandAllContainers(const FileTreeViewNode* parent) {
    if (parent == nullptr) {
        return;
    }
    for (const auto& child : parent->children) {
        if (child->isContainer) {
            m_dataViewCtrl->Expand(FileTreeViewModel::ItemFromNode(child.get()));
            ExpandAllContainers(child.get());
        }
    }
}

void FileTreeViewPanel::CollapseAllContainers(const FileTreeViewNode* parent) {
    if (parent == nullptr) {
        return;
    }
    for (const auto& child : parent->children) {
        if (child->isContainer) {
            CollapseAllContainers(child.get());
            m_dataViewCtrl->Collapse(FileTreeViewModel::ItemFromNode(child.get()));
            if (!m_suppressExpansionEvents && !child->id.IsEmpty() && m_callbacks.onItemCollapsed) {
                m_callbacks.onItemCollapsed(child->id);
            }
        }
    }
}

void FileTreeViewPanel::ScrollToNode(const FileTreeViewNode* node) {
    if (node == nullptr) {
        return;
    }
    std::vector<FileTreeViewNode*> nodes;
    CollectVisibleNodes(m_model->GetRootNode(), nodes, false, false);
    if (!nodes.empty()) {
        m_dataViewCtrl->EnsureVisible(FileTreeViewModel::ItemFromNode(nodes.back()));
    }
    m_dataViewCtrl->EnsureVisible(FileTreeViewModel::ItemFromNode(node));
}

void FileTreeViewPanel::SelectSingleNode(const FileTreeViewNode* node, bool notify) {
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

    if (notify && !node->isPendingInline && !node->id.IsEmpty()) {
        if (m_callbacks.onSelectionChanged) {
            m_callbacks.onSelectionChanged(node->id);
        }
        if (m_callbacks.onMultiSelectionChanged) {
            m_callbacks.onMultiSelectionChanged({node->id});
        }
    }
}

void FileTreeViewPanel::SetNameEditing(bool editing) {
    if (editing) {
        m_keyboardBindings.ResetTypeAhead();
    }
    m_editingName = editing && IsMacOsPlatform();
    if (m_options.allowInlineRename) {
        m_keyboardBindings.SetEnabled(KeyboardOperation::OpenItem, !editing);
        m_keyboardBindings.SetEnabled(KeyboardOperation::RenameFile, !editing);
        m_keyboardBindings.SetEnabled(KeyboardOperation::MoveToTrash, !editing);
        m_keyboardBindings.SetEnabled(KeyboardOperation::PermanentlyDelete, !editing);
    }
}

void FileTreeViewPanel::HandleSelectionChanged(wxDataViewEvent& event) {
    if (m_suppressSelectionEvents) {
        event.Skip();
        return;
    }
    if (m_dataViewCtrl->GetSelectedItemsCount() == 1) {
        const wxDataViewItem item = m_dataViewCtrl->GetSelection();
        const FileTreeViewNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
        if (node != nullptr && !node->isPendingInline && !node->id.IsEmpty() && m_callbacks.onSelectionChanged) {
            m_callbacks.onSelectionChanged(node->id);
        }
    }
    if (m_callbacks.onMultiSelectionChanged) {
        m_callbacks.onMultiSelectionChanged(GetSelectedIds());
    }
    event.Skip();
}

void FileTreeViewPanel::HandleItemActivated(wxDataViewEvent& event) {
    if (IsMacOsPlatform() && event.GetColumn() == -1) {
        event.Skip();
        return;
    }
    const wxDataViewItem item = event.GetItem();
    const FileTreeViewNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node == nullptr || node->isPendingInline) {
        return;
    }
    if (node->id.IsEmpty()) {
        if (node->isContainer) {
            if (m_dataViewCtrl->IsExpanded(item)) {
                m_dataViewCtrl->Collapse(item);
            } else {
                m_dataViewCtrl->Expand(item);
            }
        }
        return;
    }
    if (m_callbacks.onItemActivated) {
        m_callbacks.onItemActivated(node->id);
    }
}

void FileTreeViewPanel::HandleItemExpanding(wxDataViewEvent& event) {
    if (m_suppressExpansionEvents) {
        event.Skip();
        return;
    }
    const wxDataViewItem item = event.GetItem();
    const FileTreeViewNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node != nullptr && !node->id.IsEmpty() && m_callbacks.onItemExpanding) {
        m_callbacks.onItemExpanding(node->id);
    }
    event.Skip();
}

void FileTreeViewPanel::HandleItemCollapsed(wxDataViewEvent& event) {
    if (m_suppressExpansionEvents) {
        event.Skip();
        return;
    }
    const wxDataViewItem item = event.GetItem();
    const FileTreeViewNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node != nullptr && !node->id.IsEmpty() && m_callbacks.onItemCollapsed) {
        m_callbacks.onItemCollapsed(node->id);
    }
    event.Skip();
}

void FileTreeViewPanel::HandleItemContextMenu(wxDataViewEvent& event) {
    const wxDataViewItem item = event.GetItem();
    const FileTreeViewNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (item.IsOk() && node != nullptr && (node->id == ".." || !m_dataViewCtrl->IsSelected(item))) {
        m_suppressSelectionEvents = true;
        m_dataViewCtrl->UnselectAll();
        m_dataViewCtrl->Select(item);
        m_suppressSelectionEvents = false;
    }
    if (m_callbacks.onContextMenu) {
        m_callbacks.onContextMenu(GetSelectedIds());
    }
}

void FileTreeViewPanel::HandleColumnHeaderClick(wxDataViewEvent& event) {
    const wxDataViewColumn* col = event.GetDataViewColumn();
    if (col != nullptr && m_callbacks.onColumnHeaderClick) {
        const unsigned int modelCol = col->GetModelColumn();
        event.Veto();
        CallAfter([this, modelCol]() {
            if (m_callbacks.onColumnHeaderClick) {
                m_callbacks.onColumnHeaderClick(modelCol);
            }
        });
        return;
    }
    event.Skip();
}

void FileTreeViewPanel::HandleItemStartEditing(wxDataViewEvent& event) {
    if (!m_options.allowInlineRename) {
        event.Veto();
        return;
    }
    const wxDataViewItem item = event.GetItem();
    const FileTreeViewNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node == nullptr || m_dataViewCtrl->GetSelectedItemsCount() != 1) {
        event.Veto();
        return;
    }
    if (node != m_pendingNode) {
        if (node->id.IsEmpty() || (m_callbacks.canRenameItem && !m_callbacks.canRenameItem(node->id))) {
            event.Veto();
            return;
        }
    }
    SetNameEditing(true);
}

void FileTreeViewPanel::HandleItemEditingDone(wxDataViewEvent& event) {
    SetNameEditing(false);
    if (m_pendingNode != nullptr) {
        CallAfter([this, generation = m_treeGeneration] {
            if (generation == m_treeGeneration && m_pendingNode != nullptr) {
                DiscardPendingInlineItem();
                if (m_callbacks.onPendingItemCancelled) {
                    m_callbacks.onPendingItemCancelled();
                }
            }
        });
    }
    event.Skip();
}

void FileTreeViewPanel::HandleNameEdited(const wxDataViewItem& item, const wxString& newName) {
    const FileTreeViewNode* node = item.IsOk() ? FileTreeViewModel::NodeFromItem(item) : nullptr;
    if (node == nullptr) {
        return;
    }
    if (node == m_pendingNode) {
        m_pendingNode = nullptr;
        const std::uint64_t generation = m_treeGeneration;
        CallAfter([this, generation, nodePtr = const_cast<FileTreeViewNode*>(node), newName] {
            if (generation == m_treeGeneration) {
                m_model->RemovePendingNode(nodePtr);
            }
            if (m_callbacks.onPendingItemCommitted) {
                m_callbacks.onPendingItemCommitted(newName);
            }
        });
        return;
    }
    if (node->id.IsEmpty() || node->label == newName) {
        return;
    }
    if (m_callbacks.canRenameItem && !m_callbacks.canRenameItem(node->id)) {
        return;
    }
    if (m_callbacks.onItemRenamed) {
        const wxString id = node->id;
        CallAfter([this, id, newName] { m_callbacks.onItemRenamed(id, newName); });
    }
}

void FileTreeViewPanel::HandleIdle(wxIdleEvent& event) {
    if (IsMacOsPlatform() && m_pendingNode != nullptr && !IsEditingName()) {
        SetNameEditing(false);
        DiscardPendingInlineItem();
    }
    event.Skip();
}

void FileTreeViewPanel::HandleTreeFocus(wxFocusEvent& event) {
    m_keyboardBindings.ResetTypeAhead();
    SetNameEditing(false);
    if (IsMacOsPlatform() && m_pendingNode != nullptr) {
        CallAfter([this, generation = m_treeGeneration] {
            if (generation == m_treeGeneration && !IsEditingName()) {
                DiscardPendingInlineItem();
            }
        });
    }
    if (m_callbacks.onFocused) {
        m_callbacks.onFocused();
    }
    event.Skip();
}

void FileTreeViewPanel::HandleTreeKeyDown(wxKeyEvent& event) {
    if (event.GetKeyCode() == WXK_TAB && !event.HasAnyModifiers() && !IsEditingName() &&
        m_callbacks.onTabSwitchPaneRequested) {
        m_callbacks.onTabSwitchPaneRequested();
        return;
    }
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

    std::vector<FileTreeViewNode*> nodes;
    CollectVisibleNodes(m_model->GetRootNode(), nodes, true, false);
    for (const FileTreeViewNode* node : nodes) {
        if (node->id == ".." || node->label.Left(prefix->length()).CmpNoCase(*prefix) != 0) {
            continue;
        }
        SelectSingleNode(node, true);
        return;
    }
}
