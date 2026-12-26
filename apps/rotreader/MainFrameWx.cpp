///////////////////////////////////////////////////////////////////////////
// C++ code generated with wxFormBuilder (version 4.2.1-85-gdf26f269)
// http://www.wxformbuilder.org/
//
// PLEASE DO *NOT* EDIT THIS FILE!
///////////////////////////////////////////////////////////////////////////

#include "MainFrameWx.h"

///////////////////////////////////////////////////////////////////////////

MainFrameWx::MainFrameWx( wxWindow* parent, wxWindowID id, const wxString& title, const wxPoint& pos, const wxSize& size, long style ) : wxFrame( parent, id, title, pos, size, style )
{
	this->SetSizeHints( wxDefaultSize, wxDefaultSize );
	this->SetForegroundColour( wxSystemSettings::GetColour( wxSYS_COLOUR_WINDOWTEXT ) );
	this->SetBackgroundColour( wxSystemSettings::GetColour( wxSYS_COLOUR_WINDOW ) );

	MenuBar = new wxMenuBar( 0 );
	m_fileMenu = new wxMenu();
	wxMenuItem* OpenFileMenuItem;
	OpenFileMenuItem = new wxMenuItem( m_fileMenu, wxID_OPEN, wxString( _("&Open...\tCtrl+O") ) , wxEmptyString, wxITEM_NORMAL );
	m_fileMenu->Append( OpenFileMenuItem );

	wxMenuItem* m_newWindowMenuItem;
	m_newWindowMenuItem = new wxMenuItem( m_fileMenu, wxID_NEW_WINDOW_MENU_ITEM, wxString( _("New Window") ) + wxT('\t') + wxT("CTRL+SHIFT+N"), wxEmptyString, wxITEM_NORMAL );
	m_fileMenu->Append( m_newWindowMenuItem );

	m_fileMenu->AppendSeparator();

	wxMenuItem* m_newFileMenuItem;
	m_newFileMenuItem = new wxMenuItem( m_fileMenu, wxID_NEW_FILE, wxString( _("New file...") ) + wxT('\t') + wxT("CTRL+N"), wxEmptyString, wxITEM_NORMAL );
	m_fileMenu->Append( m_newFileMenuItem );

	wxMenuItem* m_saveMenuItem;
	m_saveMenuItem = new wxMenuItem( m_fileMenu, wxID_SAVE, wxString( _("&Save") ) + wxT('\t') + wxT("CTRL+S"), wxEmptyString, wxITEM_NORMAL );
	m_fileMenu->Append( m_saveMenuItem );

	wxMenuItem* m_saveAsMenuItem;
	m_saveAsMenuItem = new wxMenuItem( m_fileMenu, wxID_SAVEAS, wxString( _("Save As...") ) + wxT('\t') + wxT("CTRL+SHIFT+S"), wxEmptyString, wxITEM_NORMAL );
	m_fileMenu->Append( m_saveAsMenuItem );

	m_fileMenu->AppendSeparator();

	wxMenuItem* m_printMenuItem;
	m_printMenuItem = new wxMenuItem( m_fileMenu, wxID_PRINT, wxString( _("Print") ) + wxT('\t') + wxT("CTRL+P"), wxEmptyString, wxITEM_NORMAL );
	m_fileMenu->Append( m_printMenuItem );

	MenuBar->Append( m_fileMenu, _("File") );

	m_editMenu = new wxMenu();
	wxMenuItem* m_undoMenuItem;
	m_undoMenuItem = new wxMenuItem( m_editMenu, wxID_UNDO, wxString( _("Undo") ) + wxT('\t') + wxT("CTRL+Z"), wxEmptyString, wxITEM_NORMAL );
	m_editMenu->Append( m_undoMenuItem );

	wxMenuItem* m_redoMenuItem;
	m_redoMenuItem = new wxMenuItem( m_editMenu, wxID_REDO, wxString( _("Redo") ) , wxEmptyString, wxITEM_NORMAL );
	m_editMenu->Append( m_redoMenuItem );

	m_editMenu->AppendSeparator();

	wxMenuItem* m_copyMenuItem;
	m_copyMenuItem = new wxMenuItem( m_editMenu, wxID_COPY, wxString( _("Copy") ) + wxT('\t') + wxT("CTRL+C"), wxEmptyString, wxITEM_NORMAL );
	m_editMenu->Append( m_copyMenuItem );

	wxMenuItem* m_cutMenuItem;
	m_cutMenuItem = new wxMenuItem( m_editMenu, wxID_CUT, wxString( _("Cut") ) + wxT('\t') + wxT("CTRL+X"), wxEmptyString, wxITEM_NORMAL );
	m_editMenu->Append( m_cutMenuItem );

	wxMenuItem* m_pasteMenuItem;
	m_pasteMenuItem = new wxMenuItem( m_editMenu, wxID_PASTE, wxString( _("Paste") ) , wxEmptyString, wxITEM_NORMAL );
	m_editMenu->Append( m_pasteMenuItem );

	wxMenuItem* m_findMenuItem;
	m_findMenuItem = new wxMenuItem( m_editMenu, wxID_FIND, wxString( _("Find") ) , wxEmptyString, wxITEM_NORMAL );
	m_editMenu->Append( m_findMenuItem );

	wxMenuItem* m_replaceMenuItem;
	m_replaceMenuItem = new wxMenuItem( m_editMenu, wxID_REPLACE, wxString( _("Replace...") ) , wxEmptyString, wxITEM_NORMAL );
	m_editMenu->Append( m_replaceMenuItem );

	MenuBar->Append( m_editMenu, _("Edit") );

	m_viewMenu = new wxMenu();
	wxMenuItem* m_soloWebViewPanelMenuItem;
	m_soloWebViewPanelMenuItem = new wxMenuItem( m_viewMenu, wxID_SOLO_WEB_VIEW_PANEL_MENU_ITEM, wxString( _("Solo Markdown Preview") ) , wxEmptyString, wxITEM_NORMAL );
	m_viewMenu->Append( m_soloWebViewPanelMenuItem );

	wxMenuItem* m_toggleFileBrowserMenuItem;
	m_toggleFileBrowserMenuItem = new wxMenuItem( m_viewMenu, wxID_TOGGLE_FILE_BROWSER_MENU_ITEM, wxString( _("File Browser") ) , wxEmptyString, wxITEM_CHECK );
	m_viewMenu->Append( m_toggleFileBrowserMenuItem );

	wxMenuItem* m_toggleMarkdownEditorPanelMenuItem;
	m_toggleMarkdownEditorPanelMenuItem = new wxMenuItem( m_viewMenu, wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM, wxString( _("Markdown Editor") ) , wxEmptyString, wxITEM_CHECK );
	m_viewMenu->Append( m_toggleMarkdownEditorPanelMenuItem );
	m_toggleMarkdownEditorPanelMenuItem->Enable( false );

	m_themeSubmenu = new wxMenu();
	wxMenuItem* m_themeSubmenuItem = new wxMenuItem( m_viewMenu, wxID_ANY, _("Theme"), wxEmptyString, wxITEM_NORMAL, m_themeSubmenu );
	m_viewMenu->Append( m_themeSubmenuItem );

	wxMenu* m_moreOptionsSubmenu;
	m_moreOptionsSubmenu = new wxMenu();
	wxMenuItem* m_moreOptionsSubmenuItem = new wxMenuItem( m_viewMenu, wxID_ANY, _("More"), wxEmptyString, wxITEM_NORMAL, m_moreOptionsSubmenu );
	wxMenuItem* m_editorWordWrapMenuItem;
	m_editorWordWrapMenuItem = new wxMenuItem( m_moreOptionsSubmenu, wxID_EDITORWORDWRAP_MENU_ITEM, wxString( _("Editor Word Wrap") ) , wxEmptyString, wxITEM_CHECK );
	m_moreOptionsSubmenu->Append( m_editorWordWrapMenuItem );

	wxMenuItem* m_viewFileBrowserDetailsMenuItem;
	m_viewFileBrowserDetailsMenuItem = new wxMenuItem( m_moreOptionsSubmenu, wxID_VIEW_FILE_BROWSER_DETAILS_MENU_ITEM, wxString( _("Details in File Browser") ) , wxEmptyString, wxITEM_CHECK );
	m_moreOptionsSubmenu->Append( m_viewFileBrowserDetailsMenuItem );

	wxMenuItem* m_toggleHtmlSourcePanelMenuItem;
	m_toggleHtmlSourcePanelMenuItem = new wxMenuItem( m_moreOptionsSubmenu, wxID_TOGGLE_HTML_SOURCE_PANEL_MENU_ITEM, wxString( _("HTML Source") ) , wxEmptyString, wxITEM_CHECK );
	m_moreOptionsSubmenu->Append( m_toggleHtmlSourcePanelMenuItem );
	m_toggleHtmlSourcePanelMenuItem->Enable( false );

	m_viewMenu->Append( m_moreOptionsSubmenuItem );

	MenuBar->Append( m_viewMenu, _("View") );

	m_settingsMenu = new wxMenu();
	wxMenuItem* m_fontMenuItem;
	m_fontMenuItem = new wxMenuItem( m_settingsMenu, wxID_FONT, wxString( _("Font") ) , wxEmptyString, wxITEM_NORMAL );
	m_settingsMenu->Append( m_fontMenuItem );

	wxMenuItem* m_showFileBrowserDetailsMenuItem;
	m_showFileBrowserDetailsMenuItem = new wxMenuItem( m_settingsMenu, wxID_SHOW_FILE_BROWSER_DETAILS_MENU_ITEM, wxString( _("Show File Browser Details") ) , wxEmptyString, wxITEM_CHECK );
	m_settingsMenu->Append( m_showFileBrowserDetailsMenuItem );

	wxMenu* m_defaultFileBrowserDirectorySubmenu;
	m_defaultFileBrowserDirectorySubmenu = new wxMenu();
	wxMenuItem* m_defaultFileBrowserDirectorySubmenuItem = new wxMenuItem( m_settingsMenu, wxID_ANY, _("Default File Browser Directory"), wxEmptyString, wxITEM_NORMAL, m_defaultFileBrowserDirectorySubmenu );
	wxMenuItem* m_chooseDefaultFileBrowserDirectoryMenuItem;
	m_chooseDefaultFileBrowserDirectoryMenuItem = new wxMenuItem( m_defaultFileBrowserDirectorySubmenu, wxID_CHOOSE_DEFAULT_FILE_BROWSER_DIRECTORY_MENU_ITEM, wxString( _("Choose Directory...") ) , wxEmptyString, wxITEM_NORMAL );
	m_defaultFileBrowserDirectorySubmenu->Append( m_chooseDefaultFileBrowserDirectoryMenuItem );

	wxMenuItem* m_resetDefaultFileBrowserDirectoryMenuItem;
	m_resetDefaultFileBrowserDirectoryMenuItem = new wxMenuItem( m_defaultFileBrowserDirectorySubmenu, wxID_RESET_DEFAULT_FILE_BROWSER_DIRECTORY_MENU_ITEM, wxString( _("Reset to Home Directory") ) , wxEmptyString, wxITEM_NORMAL );
	m_defaultFileBrowserDirectorySubmenu->Append( m_resetDefaultFileBrowserDirectoryMenuItem );

	m_settingsMenu->Append( m_defaultFileBrowserDirectorySubmenuItem );

	wxMenuItem* m_printLayoutMenuItem;
	m_printLayoutMenuItem = new wxMenuItem( m_settingsMenu, wxID_PRINT_LAYOUT_MENU_ITEM, wxString( _("Print Layout...") ) , wxEmptyString, wxITEM_NORMAL );
	m_settingsMenu->Append( m_printLayoutMenuItem );

	MenuBar->Append( m_settingsMenu, _("Settings") );

	m_bookmarksMenu = new wxMenu();
	MenuBar->Append( m_bookmarksMenu, _("Bookmarks") );

	m_toolMenu = new wxMenu();
	wxMenuItem* m_copyEnglishReviewPromptMenuItem;
	m_copyEnglishReviewPromptMenuItem = new wxMenuItem( m_toolMenu, wxID_COPY_ENGLISH_REVIEW_PROMPT_MENU_ITEM, wxString( _("Copy English Review Prompt") ) , _("Copy a prompt for an AI agent to proofread the current document"), wxITEM_NORMAL );
	m_toolMenu->Append( m_copyEnglishReviewPromptMenuItem );

	MenuBar->Append( m_toolMenu, _("Tools") );

	m_helpMenu = new wxMenu();
	wxMenuItem* m_aboutMenuItem;
	m_aboutMenuItem = new wxMenuItem( m_helpMenu, wxID_ABOUT, wxString( _("About ROT Reader") ) , wxEmptyString, wxITEM_NORMAL );
	m_helpMenu->Append( m_aboutMenuItem );

	MenuBar->Append( m_helpMenu, _("Help") );

	this->SetMenuBar( MenuBar );

	wxBoxSizer* MainFrameSizer;
	MainFrameSizer = new wxBoxSizer( wxHORIZONTAL );


	this->SetSizer( MainFrameSizer );
	this->Layout();
	toolBar = this->CreateToolBar( wxTB_HORIZONTAL, wxID_ANY );
	m_fileOpenTool = toolBar->AddTool( wxID_ANY, _("Open file"), wxArtProvider::GetBitmap( wxASCII_STR(wxART_FILE_OPEN), wxASCII_STR(wxART_TOOLBAR) ), wxNullBitmap, wxITEM_NORMAL, wxEmptyString, wxEmptyString, NULL );

	m_newFileTool = toolBar->AddTool( wxID_NEW_FILE, _("tool"), wxArtProvider::GetBitmap( wxASCII_STR(wxART_NEW), wxASCII_STR(wxART_TOOLBAR) ), wxNullBitmap, wxITEM_NORMAL, wxEmptyString, wxEmptyString, NULL );

	m_editTool = toolBar->AddTool( wxID_EDIT_TOOL, _("tool"), wxArtProvider::GetBitmap( wxASCII_STR(wxART_EDIT), wxASCII_STR(wxART_TOOLBAR) ), wxNullBitmap, wxITEM_NORMAL, wxEmptyString, wxEmptyString, NULL );

	m_saveTool = toolBar->AddTool( wxID_ANY, _("Save"), wxArtProvider::GetBitmap( wxASCII_STR(wxART_FILE_SAVE), wxASCII_STR(wxART_TOOLBAR) ), wxNullBitmap, wxITEM_NORMAL, _("Save"), _("Save the current Markdown file"), NULL );

	m_saveAsTool = toolBar->AddTool( wxID_ANY, _("Save As"), wxArtProvider::GetBitmap( wxASCII_STR(wxART_FILE_SAVE_AS), wxASCII_STR(wxART_TOOLBAR) ), wxNullBitmap, wxITEM_NORMAL, _("Save As"), _("Save the current Markdown file with a new name"), NULL );

	toolBar->Realize();

	statusBar = this->CreateStatusBar( 1, wxSTB_SIZEGRIP, wxID_ANY );

	this->Centre( wxBOTH );
}

MainFrameWx::~MainFrameWx()
{
}
