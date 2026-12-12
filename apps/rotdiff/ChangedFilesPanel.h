#pragma once

#include <wx/string.h>

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "FileTreeViewPanel.h"
#include "GitRepository.h"

class wxSysColourChangedEvent;

/**
 * Git changed-files sidebar built on FileTreeViewPanel with File, Status, and
 * Reviewed columns plus Tree/FlatList switching and review context actions.
 */
class ChangedFilesPanel final : public FileTreeViewPanel {
   public:
    struct ChangedCallbacks {
        std::function<void()> onCloseRequested;
        std::function<void(const std::string& path)> onFileSelected;
        std::function<void(const std::string& path)> onFileActivated;
        std::function<void(const std::vector<std::string>& paths)> onToggleReviewedRequested;
        std::function<void(const std::string& path)> onOpenExternalRequested;
        std::function<void(LayoutMode layout)> onLayoutModeChanged;
        std::function<void()> onRefreshRequested;
    };

    explicit ChangedFilesPanel(wxWindow* parent, ChangedCallbacks callbacks = {}, LayoutMode layout = LayoutMode::Tree);

    void SetChangedFiles(const std::vector<GitChangedFile>& files, CompareScope scope,
                         const std::set<std::string>& reviewedPaths,
                         const std::optional<std::string>& preferredSelection = std::nullopt);
    void ClearChangedFiles();
    void SetLayout(LayoutMode layout);
    void RefreshAppearance();

    [[nodiscard]] bool SelectFile(const std::string& path, bool notify = true);
    [[nodiscard]] std::vector<std::string> GetAllFilePaths() const;
    [[nodiscard]] std::vector<std::string> GetSelectedFilePaths() const;

    [[nodiscard]] bool CanCopy() const;
    void Copy();

   private:
    ChangedCallbacks m_changedCallbacks;
    std::vector<GitChangedFile> m_files;
    CompareScope m_scope = CompareScope::AllChanges;
    std::set<std::string> m_reviewedPaths;
    std::string m_lastSignature;

    void RebuildItems(const std::optional<std::string>& preferredSelection);

    void HandleViewSelectionChanged(const wxString& id);
    void HandleViewItemActivated(const wxString& id);
    void HandleViewContextMenu(const std::vector<wxString>& selectedIds);
    void HandleKeyboardOpenCommand(wxCommandEvent& event);
    void HandleKeyboardCopyCommand(wxCommandEvent& event);
    void HandleUpdateCopyCommand(wxUpdateUIEvent& event);
    void HandleSystemColourChanged(wxSysColourChangedEvent& event);
};
