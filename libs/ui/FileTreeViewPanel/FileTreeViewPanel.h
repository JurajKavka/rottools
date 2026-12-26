#pragma once

#include <wx/dataview.h>
#include <wx/intl.h>
#include <wx/string.h>

#include <functional>
#include <optional>
#include <set>
#include <vector>

#include "FileTreeViewModel.h"
#include "FileTreeViewPanelWx.h"
#include "HelperFunctions.h"
#include "KeyboardBindings.h"

class wxMenu;

/**
 * Pure explicit-tree multi-column UI panel backed by wxDataViewCtrl.
 * Renders caller-supplied FileTreeViewNode hierarchies in exact caller order,
 * with no path parsing, synthetic folders, sorting, or filesystem logic.
 */
class FileTreeViewPanel : public FileTreeViewPanelWx {
   public:
    struct ColumnSpec {
        wxString title;
        int width = wxCOL_WIDTH_DEFAULT;
        wxAlignment alignment = wxALIGN_NOT;
        int flags = wxDATAVIEW_COL_RESIZABLE;
    };

    struct Options {
        bool showHeader = false;
        bool allowInlineRename = false;
        bool allowMultipleSelection = true;
        wxString nameColumnTitle = _("Name");
        int nameColumnWidth = wxCOL_WIDTH_DEFAULT;
        std::vector<ColumnSpec> extraColumns;
    };

    struct Callbacks {
        std::function<void(const wxString& id)> onSelectionChanged;
        std::function<void(const wxString& id)> onItemActivated;
        /// clickedId is empty when the menu was triggered on empty space or a placeholder row.
        std::function<void(const wxString& clickedId, const std::vector<wxString>& selectedIds)> onContextMenu;
        std::function<void(const wxString& id)> onItemExpanding;
        std::function<void(const wxString& id)> onItemCollapsed;
        std::function<bool(const wxString& id)> canRenameItem;
        std::function<void(const wxString& id, const wxString& newName)> onItemRenamed;
        std::function<void(bool editing)> onEditingStateChanged;
    };

    explicit FileTreeViewPanel(wxWindow* parent);
    explicit FileTreeViewPanel(wxWindow* parent, Options options, Callbacks callbacks = {});
    ~FileTreeViewPanel() override;

    void SetTree(std::vector<FileTreeViewNode> rootNodes, const std::optional<wxString>& selectId = std::nullopt,
                 ScrollBehavior scrollBehavior = ScrollBehavior::ResetToTop);
    void ClearTree();

    void SetExtraColumns(std::vector<ColumnSpec> columns);
    void SetKeyboardLayout(FileBrowserKeyboardLayout layout);

    void ExpandAll();
    void CollapseAll();
    bool ExpandItemById(const wxString& id);
    bool CollapseItemById(const wxString& id);
    bool SelectItemById(const wxString& id, bool notify = true);
    void ClearSelection();
    void RefreshRows();

    [[nodiscard]] std::vector<wxString> GetSelectedIds() const;
    [[nodiscard]] std::optional<wxString> GetFocusedId() const;
    [[nodiscard]] std::vector<wxString> GetAllLeafIds() const;
    [[nodiscard]] std::vector<wxString> GetAllItemIds() const;

    [[nodiscard]] bool HasFindFocus() const;
    [[nodiscard]] bool FindName(const wxString& text, const TextSearchOptions& options = {});
    void FocusTree();
    int ShowPopupMenu(wxMenu& menu);

    [[nodiscard]] bool IsEditingName() const;
    void BeginRenameById(const wxString& id);

   protected:
    [[nodiscard]] wxDataViewCtrl* GetDataViewCtrl() const;
    [[nodiscard]] KeyboardBindings& GetKeyboardBindings();
    [[nodiscard]] const Options& GetViewOptions() const;
    void SetViewCallbacks(Callbacks callbacks);

   private:
    using ModelNode = FileTreeViewModel::ModelNode;

    Options m_options;
    Callbacks m_callbacks;
    wxDataViewCtrl* m_dataViewCtrl = nullptr;
    wxObjectDataPtr<FileTreeViewModel> m_model;
    KeyboardBindings m_keyboardBindings;

    bool m_macFieldEditorActive = false;
    bool m_notifiedEditing = false;
    bool m_suppressSelectionEvents = false;
    bool m_suppressExpansionEvents = false;
    bool m_needsInitialColumnWidths = true;

    void RebuildColumns();
    void ApplyConfiguredColumnWidths();
    void FitSingleNameColumnToClientWidth();
    void ScheduleInitialColumnWidthsIfReady();
    static void CollectNodes(const ModelNode* parent, std::vector<ModelNode*>& outNodes, bool addressableOnly,
                             bool leavesOnly);
    [[nodiscard]] ModelNode* FindNodeById(const wxString& id) const;
    [[nodiscard]] std::set<wxString> CaptureExpandedIds() const;
    void RestoreExpandedIds(const std::set<wxString>& expandedIds);
    void ExpandAllContainers(const ModelNode* parent);
    void CollapseAllContainers(const ModelNode* parent);
    void ScrollToNode(const ModelNode* node);
    void SelectSingleNode(const ModelNode* node, bool notify);
    void SetNameEditing(bool editing);

    void HandleSelectionChanged(wxDataViewEvent& event);
    void HandleItemActivated(wxDataViewEvent& event);
    void HandleItemExpanding(wxDataViewEvent& event);
    void HandleItemCollapsed(wxDataViewEvent& event);
    void HandleItemContextMenu(wxDataViewEvent& event);
    void HandleItemStartEditing(wxDataViewEvent& event);
    void HandleItemEditingDone(wxDataViewEvent& event);
    void HandleNameEdited(const wxDataViewItem& item, const wxString& newName);
    void HandleIdle(wxIdleEvent& event);
    void HandleShow(wxShowEvent& event);
    void HandleDataViewSize(wxSizeEvent& event);
    void HandleTreeFocus(wxFocusEvent& event);
    void HandleTreeChar(wxKeyEvent& event);
};
