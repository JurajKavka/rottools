#include "FileCommanderDialogs.h"

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/datetime.h>
#include <wx/dialog.h>
#include <wx/dirdlg.h>
#include <wx/intl.h>
#include <wx/msgdlg.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>

#include <ctime>
#include <system_error>

#include "FileManagerTreePanel.h"
#include "HelperFunctions.h"

namespace FileCommanderDialogs {
namespace {

wxString FormatExactBytes(std::uintmax_t bytes) {
    return wxString::Format("%s (%llu bytes)", FileManagerTreePanel::FormatByteSize(bytes).c_str(),
                            static_cast<unsigned long long>(bytes));
}

wxString FormatFullUnixTimestamp(const std::optional<std::int64_t>& unixSeconds) {
    if (!unixSeconds.has_value()) {
        return _("Not available");
    }
    const auto rawTime = static_cast<std::time_t>(*unixSeconds);
    const wxDateTime dt(rawTime);
    if (!dt.IsValid()) {
        return _("Not available");
    }
    return dt.Format("%Y-%m-%d %H:%M:%S");
}

wxString DescribeFilesystemKind(AsyncFileManager::FilesystemKind kind) {
    switch (kind) {
        case AsyncFileManager::FilesystemKind::Apfs:
            return "APFS";
        case AsyncFileManager::FilesystemKind::HfsPlus:
            return "HFS+";
        case AsyncFileManager::FilesystemKind::Ext:
            return "ext2/3/4";
        case AsyncFileManager::FilesystemKind::Xfs:
            return "XFS";
        case AsyncFileManager::FilesystemKind::Btrfs:
            return "Btrfs";
        case AsyncFileManager::FilesystemKind::Zfs:
            return "ZFS";
        case AsyncFileManager::FilesystemKind::Fat:
            return "FAT/FAT32";
        case AsyncFileManager::FilesystemKind::ExFat:
            return "exFAT";
        case AsyncFileManager::FilesystemKind::Ntfs:
            return "NTFS";
        case AsyncFileManager::FilesystemKind::NetworkSmb:
            return "SMB/CIFS";
        case AsyncFileManager::FilesystemKind::NetworkNfs:
            return "NFS";
        case AsyncFileManager::FilesystemKind::Fuse:
            return "FUSE";
        case AsyncFileManager::FilesystemKind::Tmpfs:
            return "tmpfs";
        case AsyncFileManager::FilesystemKind::Other:
        case AsyncFileManager::FilesystemKind::Unknown:
            break;
    }
    return _("Filesystem");
}

wxString DescribePromptHeading(const AsyncFileManager::PromptInfo& prompt) {
    switch (prompt.kind) {
        case AsyncFileManager::PromptKind::NameConflict:
            return _("A file or folder with the same name already exists at the destination.");
        case AsyncFileManager::PromptKind::TypeMismatchConflict:
            return _("Destination exists with a different entry type (file vs folder).");
        case AsyncFileManager::PromptKind::TrashUnavailable:
            return wxString::Format(_("%s is not available on this volume."),
                                    FileManagerTreePanel::GetTrashName().c_str());
        case AsyncFileManager::PromptKind::SymlinkUnsupported:
            return _("Destination filesystem does not support symbolic links.");
        case AsyncFileManager::PromptKind::ItemError:
            return _("An error occurred while processing this item.");
    }
    return _("Confirmation required.");
}

wxString DescribePromptActionButton(AsyncFileManager::PromptAction action) {
    switch (action) {
        case AsyncFileManager::PromptAction::Overwrite:
            return _("Overwrite");
        case AsyncFileManager::PromptAction::Skip:
            return _("Skip");
        case AsyncFileManager::PromptAction::Retry:
            return _("Retry");
        case AsyncFileManager::PromptAction::AutoRename:
            return _("Auto-Rename");
        case AsyncFileManager::PromptAction::RenameCustom:
            return _("Rename To...");
        case AsyncFileManager::PromptAction::CopySymlinkTarget:
            return _("Copy Link Target");
        case AsyncFileManager::PromptAction::DeletePermanently:
            return _("Delete Permanently");
        case AsyncFileManager::PromptAction::Abort:
        case AsyncFileManager::PromptAction::DeferToEvent:
            return _("Cancel Operation");
    }
    return _("Cancel");
}

class ItemDetailsDialog final : public wxDialog {
   public:
    ItemDetailsDialog(wxWindow* parent, AsyncFileManager::Manager& manager, const wxFileName& itemPath,
                      const std::optional<AsyncFileManager::DirectoryItem>& cachedMetadata,
                      const std::optional<std::filesystem::path>& targetVolumePath,
                      std::function<void(const std::filesystem::path&, std::uintmax_t)> onDirectorySizeKnown)
        : wxDialog(parent, wxID_ANY, _("Item Details"), wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_manager(manager),
          m_fsPath(ToFilesystemPath(itemPath.GetFullPath())),
          m_onDirectorySizeKnown(std::move(onDirectorySizeKnown)) {
        const bool isDir =
            cachedMetadata ? cachedMetadata->isDirectory : (!itemPath.FileExists() && itemPath.DirExists());
        const bool isSymlink = cachedMetadata && cachedMetadata->isSymlink;
        const bool isScannableDir = isDir && !isSymlink;
        const wxString displayName =
            (isDir && !itemPath.HasName()) ? GetLastDirectoryName(itemPath) : itemPath.GetFullName();

        auto* rootSizer = new wxBoxSizer(wxVERTICAL);

        auto* titleLabel = new wxStaticText(this, wxID_ANY, displayName);
        wxFont titleFont = titleLabel->GetFont();
        titleFont.SetWeight(wxFONTWEIGHT_BOLD);
        titleFont.MakeLarger();
        titleLabel->SetFont(titleFont);
        rootSizer->Add(titleLabel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

        auto* grid = new wxFlexGridSizer(0, 2, FromDIP(6), FromDIP(14));
        grid->AddGrowableCol(1, 1);

        auto addRow = [this, grid](const wxString& key, const wxString& value) -> wxStaticText* {
            auto* keyLabel = new wxStaticText(this, wxID_ANY, key);
            keyLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
            auto* valLabel = new wxStaticText(this, wxID_ANY, value);
            grid->Add(keyLabel, 0, wxALIGN_LEFT | wxALIGN_TOP);
            grid->Add(valLabel, 1, wxEXPAND);
            return valLabel;
        };

        addRow(_("Full path:"), itemPath.GetFullPath());

        wxString kindStr = isDir ? _("Directory") : _("File");
        if (isSymlink && cachedMetadata) {
            kindStr += wxString::Format(_(" (Symbolic link -> %s)"),
                                        FromFilesystemPath(cachedMetadata->symlinkTarget).c_str());
        }
        addRow(_("Kind:"), kindStr);

        if (isScannableDir) {
            m_sizeValueLabel = addRow(_("Folder size:"), _("Calculating asynchronously..."));
            m_countsValueLabel = addRow(_("Contents:"), _("Scanning..."));
            if (targetVolumePath.has_value()) {
                m_targetAllocLabel = addRow(_("Size on target volume:"), _("Calculating..."));
            }
        } else if (!isDir) {
            const std::uintmax_t fileBytes = cachedMetadata ? cachedMetadata->size : 0ULL;
            addRow(_("Size:"), FormatExactBytes(fileBytes));
        }

        if (cachedMetadata) {
            addRow(_("Modified:"), FormatFullUnixTimestamp(cachedMetadata->modifiedUnixTime));
            addRow(_("Created:"), FormatFullUnixTimestamp(cachedMetadata->createdUnixTime));
            addRow(_("Attributes:"), FileManagerTreePanel::FormatAttributes(*cachedMetadata));
        } else {
            const wxDateTime dtMod = itemPath.GetModificationTime();
            addRow(_("Modified:"), dtMod.IsValid() ? dtMod.Format("%Y-%m-%d %H:%M:%S") : wxString(_("Not available")));
        }

        std::error_code volEc;
        const AsyncFileManager::VolumeInfo vol = AsyncFileManager::Manager::QueryVolumeInfoSync(m_fsPath, volEc);
        if (!volEc) {
            const wxString fsLabel = vol.filesystemName.empty() ? DescribeFilesystemKind(vol.filesystemKind)
                                                                : wxString::FromUTF8(vol.filesystemName);
            addRow(_("Volume:"),
                   wxString::Format("%s (%s)", FromFilesystemPath(vol.mountPoint).c_str(), fsLabel.c_str()));
            addRow(
                _("Volume space:"),
                wxString::Format(_("%s free of %s"), FileManagerTreePanel::FormatByteSize(vol.availableBytes).c_str(),
                                 FileManagerTreePanel::FormatByteSize(vol.totalBytes).c_str()));
        }

        rootSizer->Add(grid, 1, wxEXPAND | wxALL, FromDIP(14));
        rootSizer->Add(new wxStaticLine(this, wxID_ANY), 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(14));

        auto* btnSizer = CreateStdDialogButtonSizer(wxCLOSE);
        rootSizer->Add(btnSizer, 0, wxEXPAND | wxALL, FromDIP(10));

        SetSizer(rootSizer);
        SetMinSize(wxSize(FromDIP(480), FromDIP(280)));
        Fit();
        CentreOnParent();

        Bind(wxEVT_ASYNC_FM_PROGRESS, &ItemDetailsDialog::HandleScanProgress, this);
        Bind(wxEVT_ASYNC_FM_COMPLETED, &ItemDetailsDialog::HandleScanCompleted, this);

        if (isScannableDir) {
            m_scanJobId = m_manager.ScanTreeSizeAsync({m_fsPath}, targetVolumePath, this);
        }
    }

    ~ItemDetailsDialog() override {
        if (m_scanJobId != 0) {
            (void)m_manager.CancelJob(m_scanJobId);
        }
        m_manager.DetachEventTarget(this);
    }

   private:
    AsyncFileManager::Manager& m_manager;
    std::filesystem::path m_fsPath;
    std::function<void(const std::filesystem::path&, std::uintmax_t)> m_onDirectorySizeKnown;
    AsyncFileManager::JobId m_scanJobId = 0;
    wxStaticText* m_sizeValueLabel = nullptr;
    wxStaticText* m_countsValueLabel = nullptr;
    wxStaticText* m_targetAllocLabel = nullptr;

    void HandleScanProgress(AsyncFileManagerProgressEvent& event) {
        if (event.progress.jobId != m_scanJobId) {
            return;
        }
        if (m_sizeValueLabel != nullptr) {
            m_sizeValueLabel->SetLabel(wxString::Format(
                _("Scanning... %s"), FileManagerTreePanel::FormatByteSize(event.progress.totalBytesCompleted).c_str()));
        }
        if (m_countsValueLabel != nullptr) {
            m_countsValueLabel->SetLabel(wxString::Format(_("%zu items inspected"), event.progress.itemsCompleted));
        }
    }

    void HandleScanCompleted(AsyncFileManagerResultEvent& event) {
        if (event.jobId != m_scanJobId) {
            return;
        }
        m_scanJobId = 0;
        if (!event.Succeeded() || !event.treeSize.has_value()) {
            if (m_sizeValueLabel != nullptr) {
                m_sizeValueLabel->SetLabel(_("Unable to calculate folder size"));
            }
            return;
        }

        const AsyncFileManager::TreeSizeSummary& ts = *event.treeSize;
        if (m_sizeValueLabel != nullptr) {
            m_sizeValueLabel->SetLabel(FormatExactBytes(ts.logicalBytes));
        }
        if (m_countsValueLabel != nullptr) {
            wxString counts = wxString::Format(_("%zu files, %zu subfolders"), ts.fileCount,
                                               ts.directoryCount > 0 ? ts.directoryCount - 1 : 0);
            if (ts.symlinkCount > 0) {
                counts += wxString::Format(_(", %zu symlinks"), ts.symlinkCount);
            }
            if (ts.deduplicatedHardLinks > 0) {
                counts += wxString::Format(_(" (%zu hard links deduplicated)"), ts.deduplicatedHardLinks);
            }
            m_countsValueLabel->SetLabel(counts);
        }
        if (m_targetAllocLabel != nullptr) {
            m_targetAllocLabel->SetLabel(FormatExactBytes(ts.allocatedBytesOnTarget));
        }

        if (m_onDirectorySizeKnown) {
            m_onDirectorySizeKnown(m_fsPath, ts.logicalBytes);
        }
        Layout();
        Fit();
    }
};

}  // namespace

std::optional<TransferDialogChoice> ShowTransferTargetDialog(wxWindow* parent, const TransferDialogRequest& request) {
    if (request.sources.empty()) {
        return std::nullopt;
    }

    const wxString actionVerb = request.isMove ? _("Move") : _("Copy");
    wxDialog dlg(parent, wxID_ANY, request.isMove ? _("Move (F6)") : _("Copy (F5)"), wxDefaultPosition, wxDefaultSize,
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);

    auto* rootSizer = new wxBoxSizer(wxVERTICAL);

    wxString promptText;
    if (request.sources.size() == 1) {
        const wxFileName& single = request.sources.front();
        const bool isDir = !single.FileExists() && single.DirExists();
        const wxString itemName = isDir ? GetLastDirectoryName(single) : single.GetFullName();
        promptText = wxString::Format(_("%s \"%s\" to:"), actionVerb.c_str(), itemName.c_str());
    } else {
        promptText =
            wxString::Format(_("%s %zu selected items to directory:"), actionVerb.c_str(), request.sources.size());
    }
    rootSizer->Add(new wxStaticText(&dlg, wxID_ANY, promptText), 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP,
                   dlg.FromDIP(14));

    auto* pathRow = new wxBoxSizer(wxHORIZONTAL);
    const wxString initialTarget = request.defaultTargetDirectory.GetFullPath();
    auto* targetText = new wxTextCtrl(&dlg, wxID_ANY, initialTarget);
    auto* browseBtn = new wxButton(&dlg, wxID_ANY, _("Browse..."));
    pathRow->Add(targetText, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(6));
    pathRow->Add(browseBtn, 0, wxALIGN_CENTER_VERTICAL);
    rootSizer->Add(pathRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(8));

    auto* conflictRow = new wxBoxSizer(wxHORIZONTAL);
    conflictRow->Add(new wxStaticText(&dlg, wxID_ANY, _("Existing files:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT,
                     dlg.FromDIP(8));
    wxArrayString conflictChoices;
    conflictChoices.Add(_("Ask interactively"));
    conflictChoices.Add(_("Overwrite existing"));
    conflictChoices.Add(_("Overwrite only if newer"));
    conflictChoices.Add(_("Auto-rename (keep both)"));
    conflictChoices.Add(_("Skip existing"));
    auto* conflictChoice = new wxChoice(&dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, conflictChoices);
    conflictChoice->SetSelection(0);
    conflictRow->Add(conflictChoice, 1, wxALIGN_CENTER_VERTICAL);
    rootSizer->Add(conflictRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(10));

    auto* preserveCheck = new wxCheckBox(&dlg, wxID_ANY, _("Preserve timestamps and permissions"));
    preserveCheck->SetValue(true);
    rootSizer->Add(preserveCheck, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(10));

    auto* sanitizeCheck =
        new wxCheckBox(&dlg, wxID_ANY, _("Sanitize incompatible filenames for FAT32 / exFAT / NTFS / SMB"));
    sanitizeCheck->SetValue(false);
    rootSizer->Add(sanitizeCheck, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(6));

    rootSizer->Add(new wxStaticLine(&dlg, wxID_ANY), 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));
    rootSizer->Add(dlg.CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, dlg.FromDIP(10));

    browseBtn->Bind(wxEVT_BUTTON, [&dlg, targetText](wxCommandEvent&) {
        wxDirDialog dirDlg(&dlg, _("Choose Destination Directory"), targetText->GetValue(),
                           wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
        if (dirDlg.ShowModal() == wxID_OK) {
            targetText->SetValue(dirDlg.GetPath());
        }
    });

    dlg.SetSizer(rootSizer);
    dlg.SetMinSize(wxSize(dlg.FromDIP(480), -1));
    dlg.Fit();
    dlg.CentreOnParent();
    targetText->SetFocus();
    targetText->SelectAll();

    if (dlg.ShowModal() != wxID_OK) {
        return std::nullopt;
    }

    const wxString chosenWx = targetText->GetValue().Strip(wxString::both);
    if (chosenWx.IsEmpty()) {
        return std::nullopt;
    }

    TransferDialogChoice choice;
    choice.destinationPath = ToFilesystemPath(chosenWx);

    std::error_code dirEc;
    const bool targetExistsAsDir = std::filesystem::is_directory(choice.destinationPath, dirEc) && !dirEc;
    if (!targetExistsAsDir && request.sources.size() == 1) {
        choice.destinationIsExplicitItemPath = true;
    }

    choice.options.errorPolicy = AsyncFileManager::ErrorPolicy::Ask;
    choice.options.symlinkPolicy = AsyncFileManager::SymlinkPolicy::CopyTargetOnUnsupportedFs;
    choice.options.preserveTimestamps = preserveCheck->GetValue();
    choice.options.preservePermissions = preserveCheck->GetValue();
    choice.options.sanitizeIncompatibleNames = sanitizeCheck->GetValue();

    switch (conflictChoice->GetSelection()) {
        case 1:
            choice.options.conflictPolicy = AsyncFileManager::ConflictPolicy::Overwrite;
            break;
        case 2:
            choice.options.conflictPolicy = AsyncFileManager::ConflictPolicy::OverwriteIfNewer;
            break;
        case 3:
            choice.options.conflictPolicy = AsyncFileManager::ConflictPolicy::AutoRename;
            break;
        case 4:
            choice.options.conflictPolicy = AsyncFileManager::ConflictPolicy::Skip;
            break;
        case 0:
        default:
            choice.options.conflictPolicy = AsyncFileManager::ConflictPolicy::Ask;
            break;
    }

    return choice;
}

AsyncFileManager::PromptDecision ShowAsyncPromptDialog(wxWindow* parent, const AsyncFileManager::PromptInfo& prompt) {
    wxDialog dlg(parent, wxID_ANY, _("File Operation Prompt"), wxDefaultPosition, wxDefaultSize,
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);

    auto* rootSizer = new wxBoxSizer(wxVERTICAL);

    auto* headingLabel = new wxStaticText(&dlg, wxID_ANY, DescribePromptHeading(prompt));
    wxFont boldFont = headingLabel->GetFont();
    boldFont.SetWeight(wxFONTWEIGHT_BOLD);
    headingLabel->SetFont(boldFont);
    rootSizer->Add(headingLabel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(14));

    auto* grid = new wxFlexGridSizer(0, 2, dlg.FromDIP(5), dlg.FromDIP(12));
    grid->AddGrowableCol(1, 1);

    auto addInfo = [&dlg, grid](const wxString& label, const wxString& val) {
        if (val.IsEmpty()) {
            return;
        }
        auto* keyTxt = new wxStaticText(&dlg, wxID_ANY, label);
        keyTxt->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
        grid->Add(keyTxt, 0, wxALIGN_LEFT | wxALIGN_TOP);
        grid->Add(new wxStaticText(&dlg, wxID_ANY, val), 1, wxEXPAND);
    };

    if (!prompt.source.empty()) {
        wxString srcDesc = FromFilesystemPath(prompt.source);
        if (!prompt.sourceIsDirectory && prompt.sourceSize > 0) {
            srcDesc += "  (" + FileManagerTreePanel::FormatByteSize(prompt.sourceSize) + ")";
        }
        addInfo(_("Source:"), srcDesc);
    }
    if (!prompt.destination.empty()) {
        wxString dstDesc = FromFilesystemPath(prompt.destination);
        if (!prompt.destinationIsDirectory && prompt.destinationSize > 0) {
            dstDesc += "  (" + FileManagerTreePanel::FormatByteSize(prompt.destinationSize) + ")";
        }
        addInfo(_("Destination:"), dstDesc);
    }
    if (!prompt.diagnostic.empty()) {
        addInfo(_("Details:"), wxString::FromUTF8(prompt.diagnostic));
    } else if (prompt.error) {
        addInfo(_("Error:"), wxString::FromUTF8(prompt.error.message()));
    }

    rootSizer->Add(grid, 1, wxEXPAND | wxALL, dlg.FromDIP(14));

    auto* applyAllCheck = new wxCheckBox(&dlg, wxID_ANY, _("Apply this choice to all remaining items in this job"));
    rootSizer->Add(applyAllCheck, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(12));
    rootSizer->Add(new wxStaticLine(&dlg, wxID_ANY), 0, wxEXPAND | wxLEFT | wxRIGHT, dlg.FromDIP(14));

    AsyncFileManager::PromptDecision decision;
    decision.action = AsyncFileManager::PromptAction::Abort;

    auto* buttonsSizer = new wxBoxSizer(wxHORIZONTAL);
    buttonsSizer->AddStretchSpacer(1);

    std::vector<AsyncFileManager::PromptAction> actions = prompt.allowedActions;
    if (actions.empty()) {
        actions = {AsyncFileManager::PromptAction::Abort};
    }

    bool defaultAssigned = false;
    bool escapeAssigned = false;
    for (const AsyncFileManager::PromptAction act : actions) {
        if (act == AsyncFileManager::PromptAction::DeferToEvent) {
            continue;
        }
        const int btnId = (act == AsyncFileManager::PromptAction::Abort && !escapeAssigned) ? wxID_CANCEL : wxID_ANY;
        auto* btn = new wxButton(&dlg, btnId, DescribePromptActionButton(act));
        if (btnId == wxID_CANCEL) {
            dlg.SetEscapeId(wxID_CANCEL);
            escapeAssigned = true;
        }
        if (!defaultAssigned && act != AsyncFileManager::PromptAction::Abort) {
            btn->SetDefault();
            defaultAssigned = true;
        }
        buttonsSizer->Add(btn, 0, wxLEFT, dlg.FromDIP(6));
        btn->Bind(wxEVT_BUTTON, [&dlg, &decision, &prompt, applyAllCheck, act](wxCommandEvent&) {
            if (act == AsyncFileManager::PromptAction::RenameCustom) {
                const wxString initialLeaf = FromFilesystemPath(
                    prompt.destination.empty() ? prompt.source.filename() : prompt.destination.filename());
                wxTextEntryDialog nameDlg(&dlg, _("Enter a new destination name:"), _("Rename Destination"),
                                          initialLeaf);
                if (nameDlg.ShowModal() != wxID_OK || nameDlg.GetValue().IsEmpty()) {
                    return;
                }
                decision.customNewName = ToFilesystemPath(nameDlg.GetValue());
                decision.applyToAll = false;
            } else if (act == AsyncFileManager::PromptAction::Abort) {
                decision.applyToAll = false;
            } else {
                decision.applyToAll = applyAllCheck->GetValue();
            }
            decision.action = act;
            dlg.EndModal(wxID_OK);
        });
    }

    rootSizer->Add(buttonsSizer, 0, wxEXPAND | wxALL, dlg.FromDIP(12));
    dlg.SetSizer(rootSizer);
    dlg.SetMinSize(wxSize(dlg.FromDIP(480), -1));
    dlg.Fit();
    dlg.CentreOnParent();
    dlg.ShowModal();
    return decision;
}

void ShowItemDetailsDialog(
    wxWindow* parent, AsyncFileManager::Manager& manager, const wxFileName& itemPath,
    const std::optional<AsyncFileManager::DirectoryItem>& cachedMetadata,
    const std::optional<std::filesystem::path>& targetVolumePath,
    const std::function<void(const std::filesystem::path&, std::uintmax_t)>& onDirectorySizeKnown) {
    if (!itemPath.IsOk()) {
        return;
    }
    ItemDetailsDialog dlg(parent, manager, itemPath, cachedMetadata, targetVolumePath, onDirectorySizeKnown);
    dlg.ShowModal();
}

}  // namespace FileCommanderDialogs
