#pragma once

#include <wx/colour.h>
#include <wx/dataview.h>
#include <wx/intl.h>
#include <wx/panel.h>
#include <wx/string.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <vector>

#include "FileTreeViewModel.h"
#include "HelperFunctions.h"
#include "KeyboardBindings.h"

class wxMenu;

/**
 * Pure UI component that renders hierarchical trees or flat lists with configurable
 * status/metadata columns. Contains no filesystem scanning or file-manager backend logic.
 */
class FileTreeViewPanel : public wxPanel {
   public:
    enum class LayoutMode {
        Tree,
        FlatList,
    };

    using ItemIcon = FileTreeViewNode::IconKind;
    using CellStyle = FileTreeViewNode::CellStyle;

    struct ColumnSpec {
        wxString title;
        int width = wxCOL_WIDTH_DEFAULT;
        wxAlignment alignment = wxALIGN_NOT;
        int flags = wxDATAVIEW_COL_RESIZABLE;
    };

    struct Item {
        wxString id;
        wxString relativePath;
        wxString label;
        wxString listLabel;
        wxString group;
        ItemIcon icon = ItemIcon::DefaultFile;
        bool isDirectory = false;
        bool hasLazyChildren = false;
        bool dimRow = false;
        CellStyle primaryStyle;
        std::vector<wxString> extraColumns;
        std::vector<CellStyle> extraColumnStyles;
    };

    struct Options {
        LayoutMode layout = LayoutMode::Tree;
        bool showHeader = false;
        bool compactFolders = true;
        bool autoExpandAll = true;
        bool sortItems = true;
        bool allowInlineRename = false;
        bool allowMultipleSelection = true;
        wxString nameColumnTitle = _("Name");
        int nameColumnWidth = wxCOL_WIDTH_DEFAULT;
        std::vector<ColumnSpec> extraColumns;
    };

    struct Callbacks {
        std::function<void(const wxString& id)> onSelectionChanged;
        std::function<void(const std::vector<wxString>& selectedIds)> onMultiSelectionChanged;
        std::function<void(const wxString& id)> onItemActivated;
        std::function<void(const std::vector<wxString>& selectedIds)> onContextMenu;
        std::function<void(const wxString& id)> onItemExpanding;
        std::function<void(const wxString& id)> onItemCollapsed;
        std::function<void(unsigned int columnIndex)> onColumnHeaderClick;
        std::function<void()> onFocused;
        std::function<void()> onTabSwitchPaneRequested;
        std::function<bool(const wxString& id)> canRenameItem;
        std::function<void(const wxString& id, const wxString& newName)> onItemRenamed;
        std::function<void(const wxString& newName)> onPendingItemCommitted;
        std::function<void()> onPendingItemCancelled;
    };

    explicit FileTreeViewPanel(wxWindow* parent);
    explicit FileTreeViewPanel(wxWindow* parent, Options options, Callbacks callbacks = {});
    ~FileTreeViewPanel() override;

    void SetItems(std::vector<Item> items, const std::optional<wxString>& selectId = std::nullopt,
                  ScrollBehavior scrollBehavior = ScrollBehavior::ResetToTop);
    void ClearItems();

    void SetLayoutMode(LayoutMode layout);
    [[nodiscard]] LayoutMode GetLayoutMode() const;
    void SetCompactFolders(bool compact);
    void SetNameColumnTitle(const wxString& title);
    void SetExtraColumnTitle(std::size_t extraIndex, const wxString& title);
    void SetExtraColumns(std::vector<ColumnSpec> columns);
    void SetKeyboardLayout(FileBrowserKeyboardLayout layout);

    void ExpandAll();
    void CollapseAll();
    bool ExpandItemById(const wxString& id);
    bool SelectItemById(const wxString& id, bool notify = true);
    void SelectAllItems(bool notify = true);
    void RefreshRows();

    [[nodiscard]] std::vector<wxString> GetSelectedIds() const;
    [[nodiscard]] std::optional<wxString> GetFocusedId() const;
    [[nodiscard]] std::optional<wxString> GetCurrentItemId() const;
    [[nodiscard]] std::vector<wxString> GetAllLeafIds() const;
    [[nodiscard]] std::vector<wxString> GetAllItemIds() const;

    [[nodiscard]] bool HasFindFocus() const;
    [[nodiscard]] bool FindName(const wxString& text, const TextSearchOptions& options = {});
    void FocusTree();
    int ShowPopupMenu(wxMenu& menu);

    [[nodiscard]] bool IsEditingName() const;
    void BeginRenameById(const wxString& id);
    void BeginInlineCreate(const wxString& parentId = wxEmptyString, const wxString& initialText = wxEmptyString,
                           ItemIcon icon = ItemIcon::DefaultFile);
    void DiscardPendingInlineItem();

   protected:
    [[nodiscard]] wxDataViewCtrl* GetDataViewCtrl() const;
    [[nodiscard]] KeyboardBindings& GetKeyboardBindings();
    [[nodiscard]] const Options& GetViewOptions() const;
    void SetViewCallbacks(Callbacks callbacks);

   private:
    Options m_options;
    Callbacks m_callbacks;
    wxDataViewCtrl* m_dataViewCtrl = nullptr;
    wxObjectDataPtr<FileTreeViewModel> m_model;
    KeyboardBindings m_keyboardBindings;

    std::vector<Item> m_items;
    std::uint64_t m_treeGeneration = 0;
    FileTreeViewNode* m_pendingNode = nullptr;
    bool m_editingName = false;
    bool m_suppressSelectionEvents = false;
    bool m_suppressExpansionEvents = false;

    void RebuildColumns();
    void RebuildModel(const std::optional<wxString>& selectId, ScrollBehavior scrollBehavior,
                      const std::set<wxString>& preserveExpandedIds);
    static void CollectVisibleNodes(const FileTreeViewNode* parent, std::vector<FileTreeViewNode*>& outNodes,
                                    bool addressableOnly, bool leavesOnly);
    [[nodiscard]] FileTreeViewNode* FindNodeById(const wxString& id) const;
    [[nodiscard]] std::set<wxString> CaptureExpandedIds() const;
    void RestoreExpandedIds(const std::set<wxString>& expandedIds);
    void ExpandAllContainers(const FileTreeViewNode* parent);
    void CollapseAllContainers(const FileTreeViewNode* parent);
    void ScrollToNode(const FileTreeViewNode* node);
    void SelectSingleNode(const FileTreeViewNode* node, bool notify);
    void SetNameEditing(bool editing);

    void HandleSelectionChanged(wxDataViewEvent& event);
    void HandleItemActivated(wxDataViewEvent& event);
    void HandleItemExpanding(wxDataViewEvent& event);
    void HandleItemCollapsed(wxDataViewEvent& event);
    void HandleItemContextMenu(wxDataViewEvent& event);
    void HandleColumnHeaderClick(wxDataViewEvent& event);
    void HandleItemStartEditing(wxDataViewEvent& event);
    void HandleItemEditingDone(wxDataViewEvent& event);
    void HandleNameEdited(const wxDataViewItem& item, const wxString& newName);
    void HandleIdle(wxIdleEvent& event);
    void HandleTreeFocus(wxFocusEvent& event);
    void HandleTreeKeyDown(wxKeyEvent& event);
    void HandleTreeChar(wxKeyEvent& event);
};
