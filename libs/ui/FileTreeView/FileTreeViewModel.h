#pragma once

#include <wx/bmpbndl.h>
#include <wx/colour.h>
#include <wx/dataview.h>
#include <wx/string.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

/**
 * Node stored in FileTreeViewModel. Synthetic group/folder containers leave `id` empty;
 * host-addressable rows (files, explicit directories, "..") carry a non-empty `id`.
 */
struct FileTreeViewNode {
    struct CellStyle {
        std::optional<wxColour> colour;
        bool bold = false;
        bool italic = false;
    };

    enum class IconKind {
        Folder,
        MarkdownFile,
        DefaultFile,
    };

    wxString id;
    wxString label;
    IconKind icon = IconKind::DefaultFile;
    bool isDirectory = false;
    bool isContainer = false;
    bool isGroup = false;
    bool isPendingInline = false;
    bool dimRow = false;
    CellStyle primaryStyle;
    std::vector<wxString> extraColumns;
    std::vector<CellStyle> extraColumnStyles;
    FileTreeViewNode* parent = nullptr;
    std::vector<std::unique_ptr<FileTreeViewNode>> children;
};

/**
 * Multi-column tree/list data model backing FileTreeViewPanel.
 */
class FileTreeViewModel final : public wxDataViewModel {
   public:
    using NameEditedCallback = std::function<void(const wxDataViewItem&, const wxString&)>;

    explicit FileTreeViewModel(NameEditedCallback onNameEdited);

    void ReplaceRoot(std::unique_ptr<FileTreeViewNode> newRoot);
    [[nodiscard]] FileTreeViewNode* GetRootNode() const;
    [[nodiscard]] static FileTreeViewNode* NodeFromItem(const wxDataViewItem& item);
    [[nodiscard]] static wxDataViewItem ItemFromNode(const FileTreeViewNode* node);

    wxDataViewItem InsertPendingChild(FileTreeViewNode* parentNode, std::size_t insertIndex,
                                      std::unique_ptr<FileTreeViewNode> pendingNode);
    void RemovePendingNode(FileTreeViewNode* pendingNode);

    void GetValue(wxVariant& variant, const wxDataViewItem& item, unsigned int col) const override;
    bool SetValue(const wxVariant& variant, const wxDataViewItem& item, unsigned int col) override;
    bool GetAttr(const wxDataViewItem& item, unsigned int col, wxDataViewItemAttr& attr) const override;
    wxDataViewItem GetParent(const wxDataViewItem& item) const override;
    bool IsContainer(const wxDataViewItem& item) const override;
    bool HasContainerColumns(const wxDataViewItem& item) const override;
    unsigned int GetChildren(const wxDataViewItem& item, wxDataViewItemArray& children) const override;

   private:
    NameEditedCallback m_onNameEdited;
    std::unique_ptr<FileTreeViewNode> m_root;
    wxBitmapBundle m_folderIcon;
    wxBitmapBundle m_markdownIcon;
    wxBitmapBundle m_defaultFileIcon;
};
