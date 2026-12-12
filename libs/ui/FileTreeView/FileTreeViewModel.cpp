#include "FileTreeViewModel.h"

#include <wx/settings.h>

#include <algorithm>
#include <utility>

#include "Icons.h"

FileTreeViewModel::FileTreeViewModel(NameEditedCallback onNameEdited)
    : m_onNameEdited(std::move(onNameEdited)),
      m_root(std::make_unique<FileTreeViewNode>()),
      m_folderIcon(rottools::ui::icons::Folder()),
      m_markdownIcon(rottools::ui::icons::MarkdownFile()),
      m_defaultFileIcon(rottools::ui::icons::DefaultFile()) {
    m_root->isContainer = true;
}

void FileTreeViewModel::ReplaceRoot(std::unique_ptr<FileTreeViewNode> newRoot) {
    if (!newRoot) {
        newRoot = std::make_unique<FileTreeViewNode>();
        newRoot->isContainer = true;
    }
    // Notify views to drop cached item pointers before destroying old nodes.
    BeforeReset();
    m_root = std::move(newRoot);
    AfterReset();
}

FileTreeViewNode* FileTreeViewModel::GetRootNode() const {
    return m_root.get();
}

FileTreeViewNode* FileTreeViewModel::NodeFromItem(const wxDataViewItem& item) {
    return static_cast<FileTreeViewNode*>(item.GetID());
}

wxDataViewItem FileTreeViewModel::ItemFromNode(const FileTreeViewNode* node) {
    return wxDataViewItem(const_cast<FileTreeViewNode*>(node));
}

wxDataViewItem FileTreeViewModel::InsertPendingChild(FileTreeViewNode* parentNode, std::size_t insertIndex,
                                                     std::unique_ptr<FileTreeViewNode> pendingNode) {
    FileTreeViewNode* targetParent = (parentNode != nullptr) ? parentNode : m_root.get();
    pendingNode->parent = targetParent;
    const FileTreeViewNode* rawNode = pendingNode.get();
    const std::size_t clampedIndex = std::min(insertIndex, targetParent->children.size());
    targetParent->children.insert(targetParent->children.begin() + static_cast<std::ptrdiff_t>(clampedIndex),
                                  std::move(pendingNode));

    const wxDataViewItem parentItem =
        (targetParent == m_root.get()) ? wxDataViewItem(nullptr) : ItemFromNode(targetParent);
    const wxDataViewItem childItem = ItemFromNode(rawNode);
    ItemAdded(parentItem, childItem);
    return childItem;
}

void FileTreeViewModel::RemovePendingNode(FileTreeViewNode* pendingNode) {
    if (pendingNode == nullptr || pendingNode->parent == nullptr) {
        return;
    }
    FileTreeViewNode* parentNode = pendingNode->parent;
    auto& siblings = parentNode->children;
    const auto it = std::ranges::find_if(
        siblings, [pendingNode](const std::unique_ptr<FileTreeViewNode>& child) { return child.get() == pendingNode; });
    if (it == siblings.end()) {
        return;
    }

    // Hold ownership across ItemDeleted so backends never read freed memory.
    std::unique_ptr<FileTreeViewNode> held = std::move(*it);
    siblings.erase(it);

    const wxDataViewItem parentItem = (parentNode == m_root.get()) ? wxDataViewItem(nullptr) : ItemFromNode(parentNode);
    ItemDeleted(parentItem, ItemFromNode(held.get()));
}

void FileTreeViewModel::GetValue(wxVariant& variant, const wxDataViewItem& item, unsigned int col) const {
    const FileTreeViewNode* node = NodeFromItem(item);
    if (node == nullptr) {
        return;
    }

    if (col == 0) {
        wxBitmapBundle icon = m_defaultFileIcon;
        if (node->icon == FileTreeViewNode::IconKind::Folder) {
            icon = m_folderIcon;
        } else if (node->icon == FileTreeViewNode::IconKind::MarkdownFile) {
            icon = m_markdownIcon;
        }
        variant << wxDataViewIconText(node->label, icon);
        return;
    }

    const std::size_t extraIndex = static_cast<std::size_t>(col - 1);
    if (extraIndex < node->extraColumns.size()) {
        variant = node->extraColumns[extraIndex];
    } else {
        variant = wxString{};
    }
}

bool FileTreeViewModel::SetValue(const wxVariant& variant, const wxDataViewItem& item, unsigned int col) {
    if (col != 0 || !m_onNameEdited) {
        return false;
    }
    wxDataViewIconText label;
    label << variant;
    m_onNameEdited(item, label.GetText());
    return false;
}

bool FileTreeViewModel::GetAttr(const wxDataViewItem& item, unsigned int col, wxDataViewItemAttr& attr) const {
    const FileTreeViewNode* node = NodeFromItem(item);
    if (node == nullptr) {
        return false;
    }
    if (node->dimRow) {
        attr.SetColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
        return true;
    }

    const FileTreeViewNode::CellStyle* style = nullptr;
    if (col == 0) {
        style = &node->primaryStyle;
    } else {
        const std::size_t extraIndex = static_cast<std::size_t>(col - 1);
        if (extraIndex < node->extraColumnStyles.size()) {
            style = &node->extraColumnStyles[extraIndex];
        }
    }

    bool modified = false;
    if (style != nullptr) {
        if (style->colour) {
            attr.SetColour(*style->colour);
            modified = true;
        }
        if (style->bold) {
            attr.SetBold(true);
            modified = true;
        }
        if (style->italic) {
            attr.SetItalic(true);
            modified = true;
        }
    }
    if (node->isGroup && col == 0 && (style == nullptr || !style->bold)) {
        attr.SetBold(true);
        modified = true;
    }
    return modified;
}

wxDataViewItem FileTreeViewModel::GetParent(const wxDataViewItem& item) const {
    const FileTreeViewNode* node = NodeFromItem(item);
    if (node == nullptr || node->parent == nullptr || node->parent == m_root.get()) {
        return wxDataViewItem(nullptr);
    }
    return ItemFromNode(node->parent);
}

bool FileTreeViewModel::IsContainer(const wxDataViewItem& item) const {
    if (!item.IsOk()) {
        return true;
    }
    const FileTreeViewNode* node = NodeFromItem(item);
    return node != nullptr && node->isContainer;
}

bool FileTreeViewModel::HasContainerColumns(const wxDataViewItem& item) const {
    const FileTreeViewNode* node = NodeFromItem(item);
    return node != nullptr && !node->extraColumns.empty();
}

unsigned int FileTreeViewModel::GetChildren(const wxDataViewItem& item, wxDataViewItemArray& children) const {
    const FileTreeViewNode* parentNode = item.IsOk() ? NodeFromItem(item) : m_root.get();
    if (parentNode == nullptr) {
        return 0;
    }
    for (const auto& child : parentNode->children) {
        children.Add(ItemFromNode(child.get()));
    }
    return static_cast<unsigned int>(parentNode->children.size());
}
