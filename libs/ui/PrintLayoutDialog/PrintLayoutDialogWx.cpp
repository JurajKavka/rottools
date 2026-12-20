///////////////////////////////////////////////////////////////////////////
// C++ code generated with wxFormBuilder (version 4.2.1-85-gdf26f269)
// http://www.wxformbuilder.org/
//
// PLEASE DO *NOT* EDIT THIS FILE!
///////////////////////////////////////////////////////////////////////////

#include "PrintLayoutDialogWx.h"

///////////////////////////////////////////////////////////////////////////

PrintLayoutDialogWx::PrintLayoutDialogWx( wxWindow* parent, wxWindowID id, const wxString& title, const wxPoint& pos, const wxSize& size, long style ) : wxDialog( parent, id, title, pos, size, style )
{
	this->SetSizeHints( wxDefaultSize, wxDefaultSize );

	wxBoxSizer* bSizer1;
	bSizer1 = new wxBoxSizer( wxVERTICAL );

	wxBoxSizer* mainSizer;
	mainSizer = new wxBoxSizer( wxVERTICAL );

	m_hintLabel = new wxStaticText( this, wxID_ANY, _("Choose layout for this print job only. \nSaved default settings are unchanged."), wxDefaultPosition, wxDefaultSize, 0 );
	m_hintLabel->Wrap( 340 );
	mainSizer->Add( m_hintLabel, 0, wxBOTTOM|wxEXPAND|wxTOP, 0 );

	wxFlexGridSizer* presetSizer;
	presetSizer = new wxFlexGridSizer( 0, 2, 8, 12 );
	presetSizer->AddGrowableCol( 1 );
	presetSizer->SetFlexibleDirection( wxHORIZONTAL );
	presetSizer->SetNonFlexibleGrowMode( wxFLEX_GROWMODE_SPECIFIED );

	m_staticText2 = new wxStaticText( this, wxID_ANY, _("Preset:"), wxDefaultPosition, wxDefaultSize, 0 );
	m_staticText2->Wrap( -1 );
	presetSizer->Add( m_staticText2, 0, wxALIGN_CENTER_VERTICAL, 0 );

	wxArrayString m_presetChoiceChoices;
	m_presetChoice = new wxChoice( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, m_presetChoiceChoices, 0 );
	m_presetChoice->SetSelection( 0 );
	presetSizer->Add( m_presetChoice, 0, wxALIGN_CENTER_VERTICAL|wxEXPAND, 0 );

	m_staticText21 = new wxStaticText( this, wxID_ANY, _("Font Size (pt):"), wxDefaultPosition, wxDefaultSize, 0 );
	m_staticText21->Wrap( -1 );
	presetSizer->Add( m_staticText21, 0, wxALIGN_CENTER_VERTICAL, 0 );

	m_spinCtrl2 = new wxSpinCtrl( this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 10, 0 );
	presetSizer->Add( m_spinCtrl2, 0, wxALIGN_CENTER_VERTICAL|wxALIGN_LEFT, 5 );


	mainSizer->Add( presetSizer, 0, wxBOTTOM|wxEXPAND|wxTOP, 24 );

	wxBoxSizer* bSizer8;
	bSizer8 = new wxBoxSizer( wxVERTICAL );


	mainSizer->Add( bSizer8, 1, wxEXPAND, 0 );

	wxBoxSizer* buttonsSizer;
	buttonsSizer = new wxBoxSizer( wxHORIZONTAL );

	m_resetButton = new wxButton( this, wxID_ANY, _("Reset to Defaults"), wxDefaultPosition, wxDefaultSize, 0 );
	buttonsSizer->Add( m_resetButton, 0, wxALIGN_CENTER_VERTICAL, 0 );

	m_stdDialogSizer = new wxStdDialogButtonSizer();
	m_stdDialogSizerOK = new wxButton( this, wxID_OK );
	m_stdDialogSizer->AddButton( m_stdDialogSizerOK );
	m_stdDialogSizerCancel = new wxButton( this, wxID_CANCEL );
	m_stdDialogSizer->AddButton( m_stdDialogSizerCancel );
	m_stdDialogSizer->Realize();

	buttonsSizer->Add( m_stdDialogSizer, 1, wxEXPAND, 0 );


	mainSizer->Add( buttonsSizer, 0, wxEXPAND, 0 );


	bSizer1->Add( mainSizer, 1, wxALL|wxEXPAND, 12 );


	this->SetSizer( bSizer1 );
	this->Layout();

	this->Centre( wxBOTH );
}

PrintLayoutDialogWx::~PrintLayoutDialogWx()
{
}
