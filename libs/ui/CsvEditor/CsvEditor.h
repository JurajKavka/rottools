#pragma once

#include <wx/filename.h>
#include <wx/panel.h>
#include <wx/string.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "CsvParser.h"
#include "CsvTableModel.h"
#include "CsvUndoManager.h"
#include "HelperFunctions.h"

class CsvEditCommand;
class CsvGridTable;
class KeyboardBindings;
class wxButton;
class wxCheckBox;
class wxCommandEvent;
class wxFont;
class wxGrid;
class wxGridEvent;
class wxGridRangeSelectEvent;
class wxMenu;
class wxStaticText;
class wxTextCtrl;
class wxUpdateUIEvent;

/**
 * Editable tabular CSV panel backed by a virtual wxGrid table model.
 *
 * Stores parsed UTF-8 cell records in memory and feeds wxGrid on demand so
 * large tables open without duplicating cell strings into wxGridStringTable.
 * Tracks an atomic undo/redo command stack and save point.
 */
class CsvEditor : public wxPanel {
   public:
    enum class LoadBehavior {
        ResetToTop,
        KeepPosition,
    };

    enum class ChangeReason {
        NewDocument,
        Opened,
        Reloaded,
        Edited,
        ReplacedFromSource,
        Saved,
    };

    struct DocumentChange {
        ChangeReason reason = ChangeReason::Opened;
        bool diskEntryChanged = false;
        wxFileName filePath;
    };

    enum class Status {
        Loading,
        Reloading,
        Saved,
        FileRemoved,
        FileChangedWithUnsavedEdits,
    };

    enum class ErrorCode {
        FileDoesNotExist,
        FileNotReadable,
        FileReadFailed,
        InvalidCsvSyntax,
        FileNotWritable,
        FileWriteFailed,
        ExternalChangeCheckFailed,
    };

    struct ErrorInfo {
        ErrorCode code = ErrorCode::FileReadFailed;
        wxFileName filePath;
        std::size_t csvRecordNumber = 0;
    };

    enum class SavePromptReason {
        UnsavedChanges,
        FileRemoved,
    };

    enum class SavePromptDecision {
        Save,
        Discard,
        Cancel,
    };

    struct SavePrompt {
        SavePromptReason reason = SavePromptReason::UnsavedChanges;
        wxFileName filePath;
    };

    enum class OverwritePromptReason {
        FileRemoved,
        FileChanged,
    };

    enum class OverwritePromptDecision {
        Proceed,
        Cancel,
    };

    struct OverwritePrompt {
        OverwritePromptReason reason = OverwritePromptReason::FileChanged;
        wxFileName filePath;
    };

    using OnDocumentChangedCallback = std::function<void(const DocumentChange&)>;
    using OnStatusChangedCallback = std::function<void(Status, const wxFileName&)>;
    using OnErrorCallback = std::function<void(const ErrorInfo&)>;
    using ConfirmSaveBeforeDiscardCallback = std::function<SavePromptDecision(const SavePrompt&)>;
    using ConfirmOverwriteExternalChangesCallback = std::function<OverwritePromptDecision(const OverwritePrompt&)>;
    using OnDocumentWatchRequestedCallback = std::function<void(const wxFileName&)>;
    using SelectOpenFileCallback = std::function<std::optional<wxFileName>()>;
    using SelectSaveFileCallback = std::function<std::optional<wxFileName>(const wxFileName&)>;
    using OnFirstRowAsHeaderChangedCallback = std::function<void(bool)>;

    struct Callbacks {
        OnDocumentChangedCallback documentChanged;
        OnStatusChangedCallback statusChanged;
        ConfirmSaveBeforeDiscardCallback confirmSaveBeforeDiscard;
        ConfirmOverwriteExternalChangesCallback confirmOverwriteExternalChanges;
        OnErrorCallback onError;
        OnDocumentWatchRequestedCallback documentWatchRequested;
        SelectOpenFileCallback selectOpenFile;
        SelectSaveFileCallback selectSaveFile;
        OnFirstRowAsHeaderChangedCallback firstRowAsHeaderChanged;
    };

    explicit CsvEditor(wxWindow* parent);
    explicit CsvEditor(wxWindow* parent, Callbacks callbacks);
    ~CsvEditor() override;

    /** Start a fresh untitled CSV grid after confirming any pending discard. */
    [[nodiscard]] bool NewDocument();
    /** Reset to an empty untitled CSV grid without prompting. */
    void DiscardDocument();
    [[nodiscard]] bool ShowOpenDialog();
    /** Open and parse a UTF-8 CSV file. Reports errors via onError. */
    bool OpenFile(const wxFileName& filePath, bool confirmDiscard = true);
    [[nodiscard]] bool Save();
    [[nodiscard]] bool SaveAs();
    [[nodiscard]] bool ConfirmSaveBeforeDiscard();
    [[nodiscard]] bool ConfirmOverwriteExternalChanges(const wxFileName& filePath,
                                                       bool missingFileRecreationConfirmed = false);

    /** Replace the grid model from CSV text and clear undo history. */
    bool LoadCsvText(const wxString& text, LoadBehavior loadBehavior = LoadBehavior::ResetToTop,
                     std::size_t* errorRecordNumber = nullptr);
    /** Replace table contents from edited CSV source as an undoable edit. */
    bool ReplaceCsvFromSource(const wxString& text, std::size_t* errorRecordNumber = nullptr);
    /** Clear the table model while optionally keeping an external file path for raw source editing. */
    void ClearTable(const wxFileName& currentFile = {}, const wxString& baselineText = {});

    [[nodiscard]] wxString GetCsvText() const;
    [[nodiscard]] const wxFileName& GetCurrentFile() const noexcept;
    void RelocateCurrentFile(const wxFileName& filePath);
    void SetDocumentBaseline(const wxFileName& filePath, const wxString& baselineText);
    [[nodiscard]] bool HasUnsavedChanges() const;
    void MarkSaved();

    void SetFirstRowAsHeader(bool enabled);
    [[nodiscard]] bool IsFirstRowAsHeader() const noexcept;

    void InsertRowBefore();
    void InsertRowAfter();
    void AppendRow();
    void DeleteSelectedRows();
    void InsertColumnBefore();
    void InsertColumnAfter();
    void AppendColumn();
    void DeleteSelectedColumns();
    void AutoSizeColumns();
    void EditCell(int viewRow, int col);
    void EditCurrentCell();

    void Undo();
    void Redo();
    void Copy();
    void Cut();
    void Paste();
    void ClearSelection();
    void SelectAll();
    [[nodiscard]] bool CanUndo() const;
    [[nodiscard]] bool CanRedo() const;
    [[nodiscard]] bool CanCopy() const;
    [[nodiscard]] bool CanCut() const;
    [[nodiscard]] bool CanPaste() const;
    [[nodiscard]] bool CanDeleteRows() const;
    [[nodiscard]] bool CanDeleteColumns() const;
    [[nodiscard]] wxString GetSelectedText() const;

    bool FindText(const wxString& text, const TextSearchOptions& options = {});
    [[nodiscard]] bool ReplaceText(const wxString& text, const wxString& replacement,
                                   const TextSearchOptions& options = {});
    [[nodiscard]] int ReplaceAllText(const wxString& text, const wxString& replacement,
                                     const TextSearchOptions& options = {});

    void SetTableFont(const wxFont& font);
    [[nodiscard]] wxFont GetTableFont() const;
    void FocusGrid();

    [[nodiscard]] std::size_t GetRowCount() const noexcept;
    [[nodiscard]] std::size_t GetColumnCount() const noexcept;

    /** Process an external modification reported by the host's file watcher. */
    void HandleDocumentWatcherChange();

   private:
    Callbacks m_callbacks;
    wxCheckBox* m_firstRowAsHeaderCheckBox = nullptr;
    wxButton* m_addRowButton = nullptr;
    wxButton* m_deleteRowButton = nullptr;
    wxButton* m_addColButton = nullptr;
    wxButton* m_deleteColButton = nullptr;
    wxStaticText* m_summaryLabel = nullptr;
    wxGrid* m_grid = nullptr;
    CsvGridTable* m_table = nullptr;
    std::unique_ptr<KeyboardBindings> m_keyboardBindings;
    int m_clearSelectionCommandId = wxID_NONE;
    int m_editCellCommandId = wxID_NONE;

    CsvTableModel m_model;
    bool m_firstRowAsHeader = true;
    char m_delimiter = ',';
    CsvLineEnding m_lineEnding = DefaultCsvLineEnding();
    wxFileName m_currentFile;
    wxString m_loadedText;

    CsvUndoManager m_undoManager;

    int m_defaultColLabelHeight = 0;
    int m_defaultRowHeight = 0;
    bool m_cellEditorDialogOpen = false;
    bool m_deferredWatcherChange = false;

    [[nodiscard]] bool HasHeaderRow() const noexcept;
    [[nodiscard]] int GetViewRowCount() const noexcept;
    [[nodiscard]] bool IsValidViewCell(int viewRow, int col) const;
    [[nodiscard]] std::size_t ViewRowToDataRow(int viewRow) const noexcept;
    [[nodiscard]] std::optional<int> DataRowToViewRow(std::size_t dataRow) const noexcept;
    [[nodiscard]] wxString GetCellWxString(std::size_t dataRow, std::size_t col) const;

    [[nodiscard]] wxTextCtrl* GetActiveCellTextEditor() const;
    [[nodiscard]] bool ParseUtf8Csv(std::string_view utf8, CsvResult& parsed, std::size_t* errorRecordNumber) const;
    [[nodiscard]] bool LoadCsvTextInternal(const wxString& text, LoadBehavior loadBehavior, bool resetHeaderToDefault,
                                           std::size_t* errorRecordNumber);
    void ApplyFirstRowAsHeaderState(bool enabled);
    void SetGridShortcutsEnabled(bool enabled);
    void CommitActiveCellEdit();
    void ApplyCommand(std::unique_ptr<CsvEditCommand> command);
    void FinishUndoRedo(const CsvCommandOutcome& outcome);
    void HandleGridTableCellEdited(int viewRow, int col, const wxString& value);
    void ReplaceRowsWithCommand(std::vector<std::vector<std::string>> rows, std::size_t columnCount);
    void ResetTableModel(std::vector<std::vector<std::string>> rows, std::size_t columnCount,
                         LoadBehavior loadBehavior);
    void UpdateRowHeight(int viewRow);
    void UpdateSampleRowHeights();
    void UpdateColumnLabels();
    void UpdateSummaryLabel();
    void UpdateActionButtons();
    void AppendRowContextMenuItems(wxMenu& menu);
    void AppendColumnContextMenuItems(wxMenu& menu, std::optional<int> fallbackCol = std::nullopt);
    void NotifyDocumentChanged(ChangeReason reason, bool diskEntryChanged = false) const;
    void NotifyStatusChanged(Status status) const;
    void NotifyError(ErrorCode code, const wxFileName& filePath, std::size_t csvRecordNumber = 0) const;
    void RequestDocumentWatch() const;

    [[nodiscard]] bool SaveFile(const wxFileName& filePath, bool missingFileRecreationConfirmed = false);

    [[nodiscard]] std::vector<int> GetTargetViewRows() const;
    [[nodiscard]] std::vector<int> GetTargetCols() const;
    [[nodiscard]] std::vector<std::pair<int, int>> GetTargetViewCells() const;
    void InsertRowsAt(std::size_t dataPos, std::size_t count);
    void InsertColsAt(std::size_t colPos, std::size_t count);
    void DeleteColumns(const std::vector<int>& cols);
    void RenameHeaderColumn(int col);
    [[nodiscard]] wxString FormatCellEditorTitle(int viewRow, int col) const;
    [[nodiscard]] bool CellHasLineBreak(int viewRow, int col) const;
    [[nodiscard]] bool ShouldOpenExternalCellEditor(int viewRow, int col) const;
    void PasteRangeAt(int startViewRow, int startCol, const std::vector<std::vector<std::string>>& values);

    void HandleFirstRowAsHeaderCheckBox(wxCommandEvent& event);
    void HandleAddRowClick(wxCommandEvent& event);
    void HandleDeleteRowClick(wxCommandEvent& event);
    void HandleAddColClick(wxCommandEvent& event);
    void HandleDeleteColClick(wxCommandEvent& event);
    void HandleClearSelectionCommand(wxCommandEvent& event);
    void HandleEditCellCommand(wxCommandEvent& event);
    void HandleGridCellLeftDoubleClick(wxGridEvent& event);
    void HandleGridCellRightClick(wxGridEvent& event);
    void HandleGridLabelRightClick(wxGridEvent& event);
    void HandleGridLabelLeftDoubleClick(wxGridEvent& event);
    void HandleGridSelectCell(wxGridEvent& event);
    void HandleGridRangeSelected(wxGridRangeSelectEvent& event);
    void HandleGridCellChanged(wxGridEvent& event);
    void HandleGridEditorShown(wxGridEvent& event);
    void HandleGridEditorHidden(wxGridEvent& event);
};
