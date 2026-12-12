#pragma once

#include <wx/filename.h>
#include <wx/font.h>
#include <wx/string.h>

#include <functional>
#include <optional>

#include "HelperFunctions.h"
#include "ScintillaTextEditorPanelWx.h"
#include "SyntaxHighlighter.h"

// Forward declarations keep the Scintilla headers out of consumers.
class wxStyledTextCtrl;
class wxStyledTextEvent;
class wxSysColourChangedEvent;
class wxMenu;
class wxMenuEvent;

class ScintillaTextEditorPanel : public ScintillaTextEditorPanelWx {
   public:
    struct Options {
        Syntax syntax = Syntax::None;
        bool lineNumbers = false;
        bool wordWrap = false;
        bool readOnly = false;
    };

    enum class LoadBehavior {
        ResetToTop,
        KeepPosition,
    };

    enum class ChangeReason {
        NewDocument,
        Opened,
        Reloaded,
        Saved,
    };

    struct DocumentChange {
        ChangeReason reason = ChangeReason::Opened;
        bool diskEntryChanged = false;
        wxString text;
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
        /** The path passed to OpenFile does not identify an existing file. */
        FileDoesNotExist,
        /** The file passed to OpenFile exists but is not readable. */
        FileNotReadable,
        /** Reading the file passed to OpenFile failed. */
        FileReadFailed,
        /** The save target exists but is not writable. */
        FileNotWritable,
        /** Writing the editor contents to the save target failed. */
        FileWriteFailed,
        /** Reading the current file to check for external changes failed. */
        ExternalChangeCheckFailed,
    };

    enum class SavePromptReason {
        /** The document has editor changes that have not been saved. */
        UnsavedChanges,
        /** The current document file was removed outside the editor. */
        FileRemoved,
    };

    enum class SavePromptDecision {
        /** Save or recreate the document before continuing. */
        Save,
        /** Continue without saving or recreating the document. */
        Discard,
        /** Cancel the operation that would discard the current document. */
        Cancel,
    };

    struct SavePrompt {
        SavePromptReason reason = SavePromptReason::UnsavedChanges;
        /** Absolute current file path; invalid when the document is untitled. */
        wxFileName filePath;
    };

    enum class OverwritePromptReason {
        /** The current file was removed and saving would recreate it. */
        FileRemoved,
        /** The current file contents changed since the editor loaded them. */
        FileChanged,
    };

    enum class OverwritePromptDecision {
        /** Continue by recreating the removed file or overwriting its changes. */
        Proceed,
        /** Cancel the save without changing the file. */
        Cancel,
    };

    struct OverwritePrompt {
        OverwritePromptReason reason = OverwritePromptReason::FileChanged;
        /** Absolute path of the file that would be recreated or overwritten. */
        wxFileName filePath;
    };

    using OnDocumentChangedCallback = std::function<void(const DocumentChange&)>;
    using OnStatusChangedCallback = std::function<void(Status, const wxFileName&)>;
    using OnErrorCallback = std::function<void(ErrorCode, const wxFileName&)>;
    using ConfirmSaveBeforeDiscardCallback = std::function<SavePromptDecision(const SavePrompt&)>;
    using ConfirmOverwriteExternalChangesCallback = std::function<OverwritePromptDecision(const OverwritePrompt&)>;
    using OnDocumentWatchRequestedCallback = std::function<void(const wxFileName&)>;
    using OnEditorContextMenuOpeningCallback = std::function<void(wxMenu&)>;
    using SelectOpenFileCallback = std::function<std::optional<wxFileName>()>;
    using SelectSaveFileCallback = std::function<std::optional<wxFileName>(const wxFileName&)>;

    struct Callbacks {
        /**
         * Called after a new document is started, or a document is opened,
         * reloaded from disk, or saved.
         * DocumentChange identifies the operation and carries the current text
         * and absolute file path. diskEntryChanged is true when saving created,
         * recreated, or switched to a different file.
         */
        OnDocumentChangedCallback documentChanged;

        /**
         * Called when the editor status changes. The callback receives the
         * semantic status and absolute document path; the consumer decides
         * how to present it, including its user-facing label.
         */
        OnStatusChangedCallback statusChanged;

        /**
         * Called when continuing may discard unsaved editor contents or leave
         * a removed file unrecreated. The callback presents that choice and
         * returns the user's decision; absence of a callback means Cancel.
         */
        ConfirmSaveBeforeDiscardCallback confirmSaveBeforeDiscard;

        /**
         * Called before saving would recreate a removed current file or
         * overwrite changes made outside the editor. The callback presents
         * that choice and returns the user's decision; absence means Cancel.
         */
        ConfirmOverwriteExternalChangesCallback confirmOverwriteExternalChanges;

        /**
         * Called when a file operation fails. The callback receives a stable
         * error code and the absolute path involved; the consumer decides how
         * to report or otherwise handle the error.
         */
        OnErrorCallback onError;

        /**
         * Called after opening a file, changing the save path, or recreating a
         * missing file. The host should replace its external watcher so it
         * watches the supplied absolute document path.
         */
        OnDocumentWatchRequestedCallback documentWatchRequested;

        /**
         * Called when the host should present its Open dialog. Returning an
         * empty optional, or omitting the callback, cancels the operation.
         */
        SelectOpenFileCallback selectOpenFile;

        /**
         * Called when the host should present its Save As dialog. The argument
         * is the absolute current file, or an invalid path for an untitled
         * document. Returning an empty optional, or omitting the callback,
         * cancels the operation.
         */
        SelectSaveFileCallback selectSaveFile;

        /** Lets a consumer add commands to Scintilla's standard editing menu. */
        OnEditorContextMenuOpeningCallback onEditorContextMenuOpening;
    };

   private:
    wxStyledTextCtrl* m_textEditor = nullptr;
    Options m_options;
    Callbacks m_callbacks;
    wxFileName m_currentFile;
    wxString m_loadedText;

    [[nodiscard]] bool SaveFile(const wxFileName& filePath, bool missingFileRecreationConfirmed = false);
    [[nodiscard]] bool ConfirmOverwriteExternalChanges(const wxFileName& filePath,
                                                       bool missingFileRecreationConfirmed = false);
    void ApplyLexer();
    void RequestDocumentWatch() const;
    void NotifyDocumentChanged(ChangeReason reason, const wxString& text, bool diskEntryChanged = false) const;
    void NotifyStatusChanged(Status status) const;
    void NotifyError(ErrorCode errorCode, const wxFileName& filePath) const;
    void ApplyBaseEditorStyles(const wxFont& font);
    void ApplyEditorStyles(const wxFont& font);
    void ApplySelectionColours();
    void UpdateEolModeForText(const wxString& text);
    void UpdateBaseLineNumberMarginWidth(int digitCount);
    void HandleEditorMetricsChanged(wxStyledTextEvent& event);
    void HandleEditorMenuOpen(wxMenuEvent& event);
    void HandleSystemColourChanged(wxSysColourChangedEvent& event);

   public:
    explicit ScintillaTextEditorPanel(wxWindow* parent);
    explicit ScintillaTextEditorPanel(wxWindow* parent, Options options, Callbacks callbacks = {});

    /** Start an empty untitled document after confirming any pending discard. */
    [[nodiscard]] bool NewDocument();
    /** Clear the current document without prompting after its discard was explicitly confirmed. */
    void DiscardDocument();
    [[nodiscard]] bool ShowOpenDialog();
    /** Opens a document and reports errors through onError. Returns false on failure or cancellation. */
    bool OpenFile(const wxFileName& filePath);
    [[nodiscard]] bool Save();
    [[nodiscard]] bool SaveAs();
    [[nodiscard]] bool ConfirmSaveBeforeDiscard();

    /**
     * Replace the current document and clear its undo history. KeepPosition
     * also retains the primary selection and visible viewport.
     */
    void LoadText(const wxString& text, LoadBehavior loadBehavior = LoadBehavior::ResetToTop);

    void SetSyntax(Syntax syntax);
    [[nodiscard]] wxString GetText() const;
    [[nodiscard]] bool HasUnsavedChanges() const;
    void MarkSaved();
    void Undo();
    void Redo();
    virtual void Copy();
    void Cut();
    void Paste();
    void SelectAll();
    [[nodiscard]] bool CanUndo() const;
    [[nodiscard]] bool CanRedo() const;
    [[nodiscard]] bool CanCopy() const;
    [[nodiscard]] bool CanCut() const;
    [[nodiscard]] bool CanPaste() const;
    [[nodiscard]] virtual wxString GetSelectedText() const;

    /** Finds and selects the next match relative to the current selection. */
    bool FindText(const wxString& text, const TextSearchOptions& options = {});

    /** Replaces the selected match, or selects the next match when needed. */
    [[nodiscard]] bool ReplaceText(const wxString& text, const wxString& replacement,
                                   const TextSearchOptions& options = {});

    /** Replaces every match as one undoable editor operation. */
    [[nodiscard]] int ReplaceAllText(const wxString& text, const wxString& replacement,
                                     const TextSearchOptions& options = {});

    void SetWordWrap(bool enabled);
    [[nodiscard]] bool IsWordWrapEnabled() const;
    void SetEditorFont(const wxFont& font);
    [[nodiscard]] wxFont GetEditorFont() const;
    // Change the displayed size through zoom while keeping the configured font.
    void SetEditorPointSize(int pointSize);
    [[nodiscard]] int GetEditorPointSize() const;
    void FocusEditor();

   protected:
    /** Process a change reported by the optional external document watcher. */
    void HandleDocumentWatcherChange();
    [[nodiscard]] wxStyledTextCtrl* GetTextEditor() const;
    [[nodiscard]] const Options& GetOptions() const;
    void LoadTextInternal(const wxString& text, LoadBehavior loadBehavior);
    void UpdateLineNumberMarginWidth();
    virtual void HandleBeforeLoadText() {}
    virtual void HandleApplyCustomStyles() {}
    [[nodiscard]] virtual int GetLineNumberMarginDigits() const;
};
