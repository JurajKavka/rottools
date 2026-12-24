///////////////////////////////////////////////////////////////////////////
// C++ code generated with wxFormBuilder (version 4.2.1-85-gdf26f269)
// http://www.wxformbuilder.org/
//
// PLEASE DO *NOT* EDIT THIS FILE!
///////////////////////////////////////////////////////////////////////////

#include "CsvCellEditorDialogWx.h"

///////////////////////////////////////////////////////////////////////////

CsvCellEditorDialogWx::CsvCellEditorDialogWx( wxWindow* parent, wxWindowID id, const wxString& title, const wxPoint& pos, const wxSize& size, long style ) : wxDialog( parent, id, title, pos, size, style )
{
	this->SetSizeHints( wxDefaultSize, wxDefaultSize );

	wxBoxSizer* bSizer1;
	bSizer1 = new wxBoxSizer( wxVERTICAL );

	wxBoxSizer* mainSizer;
	mainSizer = new wxBoxSizer( wxVERTICAL );

	wxBoxSizer* controlsSizer;
	controlsSizer = new wxBoxSizer( wxHORIZONTAL );

	m_wordWrapCheckBox = new wxCheckBox( this, wxID_ANY, _("Word Wrap"), wxDefaultPosition, wxDefaultSize, 0 );
	m_wordWrapCheckBox->SetValue(true);
	controlsSizer->Add( m_wordWrapCheckBox, 0, wxALIGN_CENTER_VERTICAL, 0 );


	mainSizer->Add( controlsSizer, 0, wxBOTTOM|wxEXPAND, 8 );

	m_editorSizer = new wxBoxSizer( wxVERTICAL );


	mainSizer->Add( m_editorSizer, 1, wxBOTTOM|wxEXPAND, 8 );

	m_stdDialogSizer = new wxStdDialogButtonSizer();
	m_stdDialogSizerOK = new wxButton( this, wxID_OK );
	m_stdDialogSizer->AddButton( m_stdDialogSizerOK );
	m_stdDialogSizerCancel = new wxButton( this, wxID_CANCEL );
	m_stdDialogSizer->AddButton( m_stdDialogSizerCancel );
	m_stdDialogSizer->Realize();

	mainSizer->Add( m_stdDialogSizer, 0, wxEXPAND, 0 );


	bSizer1->Add( mainSizer, 1, wxALL|wxEXPAND, 12 );


	this->SetSizer( bSizer1 );
	this->Layout();

	this->Centre( wxBOTH );
}

CsvCellEditorDialogWx::~CsvCellEditorDialogWx()
{
}
