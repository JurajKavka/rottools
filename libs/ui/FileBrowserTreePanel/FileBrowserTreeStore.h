#pragma once

#include <wx/dataview.h>

#include <functional>
#include <utility>

class FileBrowserTreeStore : public wxDataViewTreeStore {
   public:
    using NameEditedCallback = std::function<void(const wxDataViewItem&, const wxString&)>;

    explicit FileBrowserTreeStore(NameEditedCallback onNameEdited) : m_onNameEdited(std::move(onNameEdited)) {}

    bool SetValue(const wxVariant& value, const wxDataViewItem& item, unsigned int) override {
        wxDataViewIconText label;
        label << value;
        m_onNameEdited(item, label.GetText());
        // A label changes only after the filesystem rename succeeds.
        return false;
    }

   private:
    NameEditedCallback m_onNameEdited;
};
