#pragma once

#include <wx/bmpbndl.h>
#include <wx/colour.h>
#include <wx/dataview.h>
#include <wx/string.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

/**
 * Caller-facing node description for FileTreeViewPanel and FileTreeViewModel.
 */
struct FileTreeViewNode {
    struct CellStyle {
        std::optional<wxColour> colour;
        bool bold = false;
        bool italic = false;
    };

    wxString id;
    wxString label;
    /// Optional row icon; falls back to the default file icon when empty.
    wxBitmapBundle icon;
    bool isContainer = false;
    /// When true and children is empty, inserts a disabled "Loading..." placeholder child.
    bool hasLazyChildren = false;
    /// Renders all columns of the row in system disabled text (wxSYS_COLOUR_GRAYTEXT),
    /// overriding per-cell styles (used e.g. for cut items and "Loading..." placeholders).
    bool disabled = false;
    /// When false, FindName() and type-ahead navigation skip this row (e.g. "..").
    bool searchable = true;
    CellStyle primaryStyle;
    std::vector<wxString> extraColumns;
    std::vector<CellStyle> extraColumnStyles;
    std::vector<FileTreeViewNode> children;
};

/**
 * Multi-column explicit tree data model backing FileTreeViewPanel.
 */
class FileTreeViewModel final : public wxDataViewModel {
   public:
    struct ModelNode {
        FileTreeViewNode data;
        /// Synthetic non-interactive row (e.g. lazy "Loading..."); ignored by selection, activation, and editing.
        bool isPlaceholder = false;
        ModelNode* parent = nullptr;
        std::vector<std::unique_ptr<ModelNode>> children;
    };

    using NameEditedCallback = std::function<void(const wxDataViewItem&, const wxString&)>;

    explicit FileTreeViewModel(NameEditedCallback onNameEdited);

    void ReplaceRoot(std::vector<FileTreeViewNode> rootNodes);
    [[nodiscard]] ModelNode* GetRootNode() const;
    [[nodiscard]] ModelNode* FindNodeById(const wxString& id) const;
    [[nodiscard]] static ModelNode* NodeFromItem(const wxDataViewItem& item);
    [[nodiscard]] static wxDataViewItem ItemFromNode(const ModelNode* node);

    void GetValue(wxVariant& variant, const wxDataViewItem& item, unsigned int col) const override;
    bool SetValue(const wxVariant& variant, const wxDataViewItem& item, unsigned int col) override;
    bool GetAttr(const wxDataViewItem& item, unsigned int col, wxDataViewItemAttr& attr) const override;
    wxDataViewItem GetParent(const wxDataViewItem& item) const override;
    bool IsContainer(const wxDataViewItem& item) const override;
    bool HasContainerColumns(const wxDataViewItem& item) const override;
    unsigned int GetChildren(const wxDataViewItem& item, wxDataViewItemArray& children) const override;

   private:
    NameEditedCallback m_onNameEdited;
    std::unique_ptr<ModelNode> m_root;
    std::map<wxString, ModelNode*> m_nodesById;
    wxBitmapBundle m_defaultIcon;
};
