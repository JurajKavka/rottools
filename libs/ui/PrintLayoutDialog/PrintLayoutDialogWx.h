///////////////////////////////////////////////////////////////////////////
// C++ code generated with wxFormBuilder (version 4.2.1-85-gdf26f269)
// http://www.wxformbuilder.org/
//
// PLEASE DO *NOT* EDIT THIS FILE!
///////////////////////////////////////////////////////////////////////////

#pragma once

#include <wx/artprov.h>
#include <wx/xrc/xmlres.h>
#include <wx/intl.h>
#include <wx/string.h>
#include <wx/stattext.h>
#include <wx/gdicmn.h>
#include <wx/font.h>
#include <wx/colour.h>
#include <wx/settings.h>
#include <wx/choice.h>
#include <wx/spinctrl.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/button.h>
#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/icon.h>
#include <wx/dialog.h>

///////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////
/// Class PrintLayoutDialogWx
///////////////////////////////////////////////////////////////////////////////
class PrintLayoutDialogWx : public wxDialog
{
	private:

	protected:
		wxStaticText* m_hintLabel;
		wxStaticText* m_staticText2;
		wxChoice* m_presetChoice;
		wxStaticText* m_staticText21;
		wxSpinCtrl* m_spinCtrl2;
		wxStaticText* m_staticText5;
		wxSpinCtrl* m_topMarginSpin;
		wxStaticText* m_staticText51;
		wxSpinCtrl* m_bottomMarginSpin;
		wxStaticText* m_staticText511;
		wxSpinCtrl* m_leftMarginSpin;
		wxStaticText* m_staticText12;
		wxSpinCtrl* m_rightMarginSpin;
		wxButton* m_resetButton;
		wxStdDialogButtonSizer* m_stdDialogSizer;
		wxButton* m_stdDialogSizerOK;
		wxButton* m_stdDialogSizerCancel;

	public:

		PrintLayoutDialogWx( wxWindow* parent, wxWindowID id = wxID_ANY, const wxString& title = _("Print Layout"), const wxPoint& pos = wxDefaultPosition, const wxSize& size = wxSize( 377,323 ), long style = wxDEFAULT_DIALOG_STYLE );

		~PrintLayoutDialogWx();

};

