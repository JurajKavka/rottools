#pragma once

#include <wx/dataview.h>

#include <functional>
#include <utility>

/** Tree model that forwards committed inline filename edits to FileBrowserTreePanel. */
class FileBrowserTreeStore : public wxDataViewTreeStore {
   public:
    using NameEditedCallback = std::function<void(const wxDataViewItem&, const wxString&)>;

    explicit FileBrowserTreeStore(NameEditedCallback onNameEdited) : m_onNameEdited(std::move(onNameEdited)) {}

    bool SetValue(const wxVariant& value, const wxDataViewItem& item, unsigned int) override {
        wxDataViewIconText label;
        // wxWidgets overloads << to extract the icon and text from the wxVariant into label.
        label << value;
        m_onNameEdited(item, label.GetText());
        // Tell wxWidgets that SetValue left the row unchanged.
        // The panel calls SetItemText after a successful filesystem rename.
        return false;
    }

   private:
    NameEditedCallback m_onNameEdited;
};
