#include "FileTreeViewModel.h"

#include <wx/intl.h>
#include <wx/settings.h>

#include <utility>

#include "Icons.h"

namespace {

std::unique_ptr<FileTreeViewModel::ModelNode> BuildModelNode(
    FileTreeViewNode spec, FileTreeViewModel::ModelNode* parent,
    std::map<wxString, FileTreeViewModel::ModelNode*>& nodesById) {
    std::vector<FileTreeViewNode> childSpecs = std::move(spec.children);
    spec.children.clear();

    auto node = std::make_unique<FileTreeViewModel::ModelNode>();
    node->data = std::move(spec);
    node->parent = parent;
    if (!node->data.id.IsEmpty()) {
        nodesById.try_emplace(node->data.id, node.get());
    }

    if (node->data.isContainer) {
        node->children.reserve(childSpecs.size());
        for (FileTreeViewNode& childSpec : childSpecs) {
            node->children.push_back(BuildModelNode(std::move(childSpec), node.get(), nodesById));
        }
        if (node->data.hasLazyChildren && node->children.empty()) {
            auto placeholder = std::make_unique<FileTreeViewModel::ModelNode>();
            placeholder->data.label = _("Loading...");
            placeholder->data.disabled = true;
            placeholder->data.searchable = false;
            placeholder->isPlaceholder = true;
            placeholder->parent = node.get();
            node->children.push_back(std::move(placeholder));
        }
    }
    return node;
}

}  // namespace

FileTreeViewModel::FileTreeViewModel(NameEditedCallback onNameEdited)
    : m_onNameEdited(std::move(onNameEdited)),
      m_root(std::make_unique<ModelNode>()),
      m_defaultIcon(rottools::ui::icons::DefaultFile()) {
    m_root->data.isContainer = true;
}

void FileTreeViewModel::ReplaceRoot(std::vector<FileTreeViewNode> rootNodes) {
    auto newRoot = std::make_unique<ModelNode>();
    newRoot->data.isContainer = true;
    newRoot->children.reserve(rootNodes.size());
    std::map<wxString, ModelNode*> newNodesById;
    for (FileTreeViewNode& spec : rootNodes) {
        newRoot->children.push_back(BuildModelNode(std::move(spec), newRoot.get(), newNodesById));
    }
    // Notify views to drop cached item pointers before destroying old nodes.
    BeforeReset();
    m_nodesById = std::move(newNodesById);
    m_root = std::move(newRoot);
    AfterReset();
}

FileTreeViewModel::ModelNode* FileTreeViewModel::GetRootNode() const {
    return m_root.get();
}

FileTreeViewModel::ModelNode* FileTreeViewModel::FindNodeById(const wxString& id) const {
    if (id.IsEmpty()) {
        return nullptr;
    }
    const auto it = m_nodesById.find(id);
    return it == m_nodesById.end() ? nullptr : it->second;
}

FileTreeViewModel::ModelNode* FileTreeViewModel::NodeFromItem(const wxDataViewItem& item) {
    return static_cast<ModelNode*>(item.GetID());
}

wxDataViewItem FileTreeViewModel::ItemFromNode(const ModelNode* node) {
    return wxDataViewItem(const_cast<ModelNode*>(node));
}

void FileTreeViewModel::GetValue(wxVariant& variant, const wxDataViewItem& item, unsigned int col) const {
    const ModelNode* node = NodeFromItem(item);
    if (node == nullptr) {
        return;
    }

    if (col == 0) {
        const wxBitmapBundle& icon = node->data.icon.IsOk() ? node->data.icon : m_defaultIcon;
        variant << wxDataViewIconText(node->data.label, icon);
        return;
    }

    const std::size_t extraIndex = static_cast<std::size_t>(col - 1);
    if (extraIndex < node->data.extraColumns.size()) {
        variant = node->data.extraColumns[extraIndex];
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
    const ModelNode* node = NodeFromItem(item);
    if (node == nullptr) {
        return false;
    }
    if (node->data.disabled) {
        attr.SetColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
        return true;
    }

    const FileTreeViewNode::CellStyle* style = nullptr;
    if (col == 0) {
        style = &node->data.primaryStyle;
    } else {
        const std::size_t extraIndex = static_cast<std::size_t>(col - 1);
        if (extraIndex < node->data.extraColumnStyles.size()) {
            style = &node->data.extraColumnStyles[extraIndex];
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
    return modified;
}

wxDataViewItem FileTreeViewModel::GetParent(const wxDataViewItem& item) const {
    const ModelNode* node = NodeFromItem(item);
    if (node == nullptr || node->parent == nullptr || node->parent == m_root.get()) {
        return wxDataViewItem(nullptr);
    }
    return ItemFromNode(node->parent);
}

bool FileTreeViewModel::IsContainer(const wxDataViewItem& item) const {
    if (!item.IsOk()) {
        return true;
    }
    const ModelNode* node = NodeFromItem(item);
    return node != nullptr && node->data.isContainer;
}

bool FileTreeViewModel::HasContainerColumns(const wxDataViewItem& item) const {
    const ModelNode* node = NodeFromItem(item);
    return node != nullptr && !node->data.extraColumns.empty();
}

unsigned int FileTreeViewModel::GetChildren(const wxDataViewItem& item, wxDataViewItemArray& children) const {
    const ModelNode* parentNode = item.IsOk() ? NodeFromItem(item) : m_root.get();
    if (parentNode == nullptr) {
        return 0;
    }
    for (const auto& child : parentNode->children) {
        children.Add(ItemFromNode(child.get()));
    }
    return static_cast<unsigned int>(parentNode->children.size());
}
