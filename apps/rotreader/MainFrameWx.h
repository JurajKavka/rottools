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
#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/icon.h>
#include <wx/menu.h>
#include <wx/gdicmn.h>
#include <wx/font.h>
#include <wx/colour.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/toolbar.h>
#include <wx/statusbr.h>
#include <wx/frame.h>

///////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////
/// Class MainFrameWx
///////////////////////////////////////////////////////////////////////////////
class MainFrameWx : public wxFrame
{
	private:

	protected:
		enum
		{
			wxID_NEW_WINDOW_MENU_ITEM = 6000,
			wxID_NEW_FILE,
			wxID_SOLO_WEB_VIEW_PANEL_MENU_ITEM,
			wxID_TOGGLE_FILE_BROWSER_MENU_ITEM,
			wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM,
			wxID_EDITORWORDWRAP_MENU_ITEM,
			wxID_VIEW_FILE_BROWSER_DETAILS_MENU_ITEM,
			wxID_TOGGLE_HTML_SOURCE_PANEL_MENU_ITEM,
			wxID_FONT,
			wxID_SHOW_FILE_BROWSER_DETAILS_MENU_ITEM,
			wxID_CHOOSE_DEFAULT_FILE_BROWSER_DIRECTORY_MENU_ITEM,
			wxID_RESET_DEFAULT_FILE_BROWSER_DIRECTORY_MENU_ITEM,
			wxID_PRINT_LAYOUT_MENU_ITEM,
			wxID_COPY_ENGLISH_REVIEW_PROMPT_MENU_ITEM,
			wxID_EDIT_TOOL,
		};

		wxMenuBar* MenuBar;
		wxMenu* m_fileMenu;
		wxMenu* m_editMenu;
		wxMenu* m_viewMenu;
		wxMenu* m_themeSubmenu;
		wxMenu* m_settingsMenu;
		wxMenu* m_bookmarksMenu;
		wxMenu* m_toolMenu;
		wxMenu* m_helpMenu;
		wxToolBar* toolBar;
		wxToolBarToolBase* m_fileOpenTool;
		wxToolBarToolBase* m_newFileTool;
		wxToolBarToolBase* m_editTool;
		wxToolBarToolBase* m_saveTool;
		wxToolBarToolBase* m_saveAsTool;
		wxStatusBar* statusBar;

	public:

		MainFrameWx( wxWindow* parent, wxWindowID id = wxID_ANY, const wxString& title = _("ℜ⛤𝔗 reader"), const wxPoint& pos = wxDefaultPosition, const wxSize& size = wxSize( 1051,642 ), long style = wxDEFAULT_FRAME_STYLE|wxTAB_TRAVERSAL );

		~MainFrameWx();

};

