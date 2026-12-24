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

	m_toolBar1 = new wxToolBar( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTB_HORIZONTAL );
	m_wordWrapCheckBox = new wxCheckBox( m_toolBar1, wxID_ANY, _("Word Wrap"), wxDefaultPosition, wxDefaultSize, 0 );
	m_wordWrapCheckBox->SetValue(true);
	m_toolBar1->AddControl( m_wordWrapCheckBox );
	m_toolBar1->Realize();

	bSizer1->Add( m_toolBar1, 0, wxEXPAND, 5 );

	wxBoxSizer* mainSizer;
	mainSizer = new wxBoxSizer( wxVERTICAL );

	m_editorSizer = new wxBoxSizer( wxVERTICAL );


	mainSizer->Add( m_editorSizer, 1, wxBOTTOM|wxEXPAND, 8 );

	m_stdDialogSizer = new wxStdDialogButtonSizer();
	m_stdDialogSizerOK = new wxButton( this, wxID_OK );
	m_stdDialogSizer->AddButton( m_stdDialogSizerOK );
	m_stdDialogSizerCancel = new wxButton( this, wxID_CANCEL );
	m_stdDialogSizer->AddButton( m_stdDialogSizerCancel );
	m_stdDialogSizer->Realize();

	mainSizer->Add( m_stdDialogSizer, 0, wxEXPAND, 0 );


	bSizer1->Add( mainSizer, 1, wxALL|wxEXPAND, 4 );


	this->SetSizer( bSizer1 );
	this->Layout();

	this->Centre( wxBOTH );
}

CsvCellEditorDialogWx::~CsvCellEditorDialogWx()
{
}
