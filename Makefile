.DEFAULT_GOAL := help

.PHONY: help all dev configure build rebuild bump-version release-tag cleanup-branches web-icons ui-icons \
        rotreader rotreader-all rotreader-dev rotreader-build rotreader-rebuild \
        rotreader-run rotreader-run-fg rotreader-package rotreader-icons rotreader-clean \
        rotpad rotpad-all rotpad-dev rotpad-build rotpad-rebuild \
        rotpad-run rotpad-run-fg rotpad-package rotpad-icons rotpad-clean \
        rotcsv rotcsv-all rotcsv-dev rotcsv-build rotcsv-rebuild \
        rotcsv-run rotcsv-run-fg rotcsv-package rotcsv-icons rotcsv-clean \
        rotdiff rotdiff-all rotdiff-dev rotdiff-build rotdiff-rebuild \
        rotdiff-run rotdiff-run-fg rotdiff-package rotdiff-clean \
        rotfm rotfm-all rotfm-dev rotfm-build rotfm-rebuild \
        rotfm-run rotfm-run-fg rotfm-package rotfm-clean \
        run-filetree run-filetreeview run-filemanagertree run-keyboardbindings run-flatbuttons run-headerpanel run-icons run-htmlsource run-texteditor run-scintillatexteditor \
        run-textfilepreviewdialog \
        run-dirscan run-md2html run-helpers run-filemanager run-asyncfilemanager run-csvparser run-csveditor run-csvfilepreviewdialog run-syntaxhighlighter \
        build-icons build-filetreeview build-filemanagertree build-texteditor build-scintillatexteditor build-textfilepreviewdialog build-csveditor build-csvfilepreviewdialog \
        build-asyncfilemanager build-webview build-filedrop \
        format check clean _demos

##@ General
help: ## Show this help (default target)
	@awk 'BEGIN {FS = ":.*##"} \
	  /^##@/ {printf "\n\033[1m%s\033[0m\n", substr($$0, 5)} \
	  /^[a-zA-Z0-9_-]+:.*##/ {printf "  \033[36m%-20s\033[0m %s\n", $$1, $$2}' $(MAKEFILE_LIST)
	@echo ""

##@ Suite
all: build                ## Configure and build the complete suite
dev: build                ## Configure and incrementally build the complete suite

configure:                ## Configure the complete suite (system wx)
	cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug

build: configure          ## Build the complete suite
	cmake --build build

rebuild:                  ## Rebuild the configured complete suite
	cmake --build build

##@ App — rotreader
rotreader: rotreader-dev  ## Configure, build, and run rotreader

rotreader-all:           ## Clean, build, and run rotreader
	$(MAKE) -C apps/rotreader all

rotreader-dev:           ## Incrementally build and run rotreader
	$(MAKE) -C apps/rotreader dev

rotreader-build:         ## Configure and build only rotreader
	$(MAKE) -C apps/rotreader build

rotreader-rebuild:       ## Rebuild rotreader without explicitly reconfiguring
	$(MAKE) -C apps/rotreader rebuild

rotreader-run:           ## Launch rotreader
	$(MAKE) -C apps/rotreader run

rotreader-run-fg:        ## Run rotreader in the foreground
	$(MAKE) -C apps/rotreader run-fg

rotreader-package:       ## Build and package only rotreader
	$(MAKE) -C apps/rotreader package

rotreader-icons:         ## Regenerate rotreader's icons from its master SVG
	$(MAKE) -C apps/rotreader icons

rotreader-clean:         ## Remove only rotreader's isolated build
	$(MAKE) -C apps/rotreader clean

##@ App — rotpad
rotpad: rotpad-dev        ## Configure, build, and run rotpad

rotpad-all:               ## Clean, build, and run rotpad
	$(MAKE) -C apps/rotpad all

rotpad-dev:               ## Incrementally build and run rotpad
	$(MAKE) -C apps/rotpad dev

rotpad-build:             ## Configure and build only rotpad
	$(MAKE) -C apps/rotpad build

rotpad-rebuild:           ## Rebuild rotpad without explicitly reconfiguring
	$(MAKE) -C apps/rotpad rebuild

rotpad-run:               ## Launch rotpad
	$(MAKE) -C apps/rotpad run

rotpad-run-fg:            ## Run rotpad in the foreground
	$(MAKE) -C apps/rotpad run-fg

rotpad-package:           ## Build and package only rotpad
	$(MAKE) -C apps/rotpad package

rotpad-icons:             ## Generate rotpad's icons after its master SVG exists
	$(MAKE) -C apps/rotpad icons

rotpad-clean:             ## Remove only rotpad's isolated build
	$(MAKE) -C apps/rotpad clean

##@ App — rotcsv
rotcsv: rotcsv-dev        ## Configure, build, and run rotcsv

rotcsv-all:               ## Clean, build, and run rotcsv
	$(MAKE) -C apps/rotcsv all

rotcsv-dev:               ## Incrementally build and run rotcsv
	$(MAKE) -C apps/rotcsv dev

rotcsv-build:             ## Configure and build only rotcsv
	$(MAKE) -C apps/rotcsv build

rotcsv-rebuild:           ## Rebuild rotcsv without explicitly reconfiguring
	$(MAKE) -C apps/rotcsv rebuild

rotcsv-run:               ## Launch rotcsv
	$(MAKE) -C apps/rotcsv run

rotcsv-run-fg:            ## Run rotcsv in the foreground
	$(MAKE) -C apps/rotcsv run-fg

rotcsv-package:           ## Build and package only rotcsv
	$(MAKE) -C apps/rotcsv package

rotcsv-icons:             ## Generate rotcsv's icons from its master SVG
	$(MAKE) -C apps/rotcsv icons

rotcsv-clean:             ## Remove only rotcsv's isolated build
	$(MAKE) -C apps/rotcsv clean

##@ App — rotdiff
rotdiff: rotdiff-dev      ## Configure, build, and run rotdiff

rotdiff-all:              ## Clean, build, and run rotdiff
	$(MAKE) -C apps/rotdiff all

rotdiff-dev:              ## Incrementally build and run rotdiff
	$(MAKE) -C apps/rotdiff dev

rotdiff-build:            ## Configure and build only rotdiff
	$(MAKE) -C apps/rotdiff build

rotdiff-rebuild:          ## Rebuild rotdiff without explicitly reconfiguring
	$(MAKE) -C apps/rotdiff rebuild

rotdiff-run:              ## Launch rotdiff
	$(MAKE) -C apps/rotdiff run

rotdiff-run-fg:           ## Run rotdiff in the foreground
	$(MAKE) -C apps/rotdiff run-fg

rotdiff-package:          ## Build and package only rotdiff
	$(MAKE) -C apps/rotdiff package

rotdiff-clean:            ## Remove only rotdiff's isolated build
	$(MAKE) -C apps/rotdiff clean

##@ App — rotfm
rotfm: rotfm-dev          ## Configure, build, and run rotfm

rotfm-all:                ## Clean, build, and run rotfm
	$(MAKE) -C apps/rotfm all

rotfm-dev:                ## Incrementally build and run rotfm
	$(MAKE) -C apps/rotfm dev

rotfm-build:              ## Configure and build only rotfm
	$(MAKE) -C apps/rotfm build

rotfm-rebuild:            ## Rebuild rotfm without explicitly reconfiguring
	$(MAKE) -C apps/rotfm rebuild

rotfm-run:                ## Launch rotfm
	$(MAKE) -C apps/rotfm run

rotfm-run-fg:             ## Run rotfm in the foreground
	$(MAKE) -C apps/rotfm run-fg

rotfm-package:            ## Build and package only rotfm
	$(MAKE) -C apps/rotfm package

rotfm-clean:              ## Remove only rotfm's isolated build
	$(MAKE) -C apps/rotfm clean

##@ Graphics
# The suite logo has no binary, so it produces only the favicon set and the
# square PNGs the website uses.
web-icons:             ## Regenerate the rottools suite icons into www/public
	./scripts/generate-icons.sh rottools --name "ROT Tools" --web-out www/public

ui-icons:              ## Extract embeddable UI SVGs from their authoring sources
	python3 scripts/extract-ui-icons.py

##@ Components — build & run a shared library in isolation
run-headerpanel: _demos ## HeaderPanel (rottools::ui_headerpanel)
	cmake --build build --target rottools_ui_headerpanel_app
	./build/libs/ui/HeaderPanel/rottools_ui_headerpanel_app

run-flatbuttons: _demos ## FlatButtons (rottools::ui_flatbuttons)
	cmake --build build --target rottools_ui_flatbuttons_app
	./build/libs/ui/FlatButtons/rottools_ui_flatbuttons_app

build-icons: _demos    ## Build Icons smoke app (rottools::ui_icons)
	cmake --build build --target rottools_ui_icons_app

run-icons: build-icons ## Run Icons smoke app (rottools::ui_icons)
	./build/libs/ui/Icons/rottools_ui_icons_app

run-filetree: _demos   ## FileBrowserTreePanel   (rottools::ui_filetree)
	cmake --build build --target rottools_ui_filetree_app
	./build/libs/ui/FileBrowserTreePanel/rottools_ui_filetree_app

build-filetreeview: _demos ## Build FileTreeView smoke app (rottools::ui_filetreeview)
	cmake --build build --target rottools_ui_filetreeview_app

run-filetreeview: build-filetreeview ## Run FileTreeView smoke app (rottools::ui_filetreeview)
	./build/libs/ui/FileTreeView/rottools_ui_filetreeview_app

build-filemanagertree: _demos ## Build FileManagerTreePanel smoke app (rottools::ui_filemanagertree)
	cmake --build build --target rottools_ui_filemanagertree_app

run-filemanagertree: build-filemanagertree ## Run FileManagerTreePanel smoke app (rottools::ui_filemanagertree)
	./build/libs/ui/FileManagerTreePanel/rottools_ui_filemanagertree_app

run-keyboardbindings: _demos ## KeyboardBindings focus and dispatch demo
	cmake --build build --target rottools_ui_keyboardbindings_app
	./build/libs/ui/KeyboardBindings/rottools_ui_keyboardbindings_app

run-htmlsource: _demos ## HtmlSourcePanel        (rottools::ui_htmlsource)
	cmake --build build --target rottools_ui_htmlsource_app
	./build/libs/ui/HtmlSourcePanel/rottools_ui_htmlsource_app

run-markdownpreview: _demos ## MarkdownPreviewPanel        (rottools::ui_markdownpreview)
	cmake --build build --target rottools_ui_markdownpreview_app
	./build/libs/ui/MarkdownPreviewPanel/rottools_ui_markdownpreview_app

build-scintillatexteditor: _demos ## Build ScintillaTextEditorPanel smoke app
	cmake --build build --target rottools_ui_scintillatexteditor_app

run-scintillatexteditor: build-scintillatexteditor ## Run ScintillaTextEditorPanel smoke app
	./build/libs/ui/ScintillaTextEditorPanel/rottools_ui_scintillatexteditor_app

build-texteditor: _demos ## Build TextEditorPanel smoke app
	cmake --build build --target rottools_ui_texteditor_app

run-texteditor: build-texteditor ## Run TextEditorPanel smoke app
	./build/libs/ui/TextEditorPanel/rottools_ui_texteditor_app

build-textfilepreviewdialog: _demos ## Build TextFilePreviewDialog smoke app
	cmake --build build --target rottools_ui_textfilepreviewdialog_app

run-textfilepreviewdialog: build-textfilepreviewdialog ## Run TextFilePreviewDialog smoke app
	./build/libs/ui/TextFilePreviewDialog/rottools_ui_textfilepreviewdialog_app

run-dirscan: _demos    ## DirectoryScanner       (rottools::dirscan)
	cmake --build build --target rottools_dirscan_app
	./build/libs/backend/DirectoryScanner/rottools_dirscan_app

run-csvparser: _demos ## Run CSV parser smoke app
	cmake --build build --target rottools_csvparser_app
	./build/libs/backend/CsvParser/rottools_csvparser_app

build-csveditor: _demos ## Build CsvEditor smoke app
	cmake --build build --target rottools_ui_csveditor_app

run-csveditor: build-csveditor ## Run CsvEditor smoke app
	./build/libs/ui/CsvEditor/rottools_ui_csveditor_app

build-csvfilepreviewdialog: _demos ## Build CsvFilePreviewDialog smoke app
	cmake --build build --target rottools_ui_csvfilepreviewdialog_app

run-csvfilepreviewdialog: build-csvfilepreviewdialog ## Run CsvFilePreviewDialog smoke app
	./build/libs/ui/CsvFilePreviewDialog/rottools_ui_csvfilepreviewdialog_app

run-syntaxhighlighter: _demos ## Run SyntaxHighlighter smoke app
	cmake --build build --target rottools_syntaxhighlighter_app
	./build/libs/backend/SyntaxHighlighter/rottools_syntaxhighlighter_app

run-filemanager: _demos ## FileManagerBackend    (rottools::filemanager)
	cmake --build build --target rottools_filemanager_app
	./build/libs/backend/FileManagerBackend/rottools_filemanager_app

build-asyncfilemanager: _demos ## Build AsyncFileManager smoke app (rottools::asyncfilemanager)
	cmake --build build --target rottools_asyncfilemanager_app

run-asyncfilemanager: build-asyncfilemanager ## AsyncFileManager      (rottools::asyncfilemanager)
	./build/libs/backend/AsyncFileManager/rottools_asyncfilemanager_app

run-md2html: _demos    ## MarkdownToHtmlAsync    (rottools::md2html)
	cmake --build build --target rottools_md2html_app
	./build/libs/backend/MarkdownToHtmlAsync/rottools_md2html_app

run-helpers: _demos    ## HelperFunctions        (rottools::helpers)
	cmake --build build --target rottools_helpers_app
	./build/libs/HelperFunctions/rottools_helpers_app

##@ Components — library-only (no demo app; compile-check the lib)
build-webview:         ## WebViewPanel           (rottools::ui_webview)
	cmake -S . -B build -G Ninja && cmake --build build --target rottools_ui_webview

build-filedrop:        ## FileDropTarget         (rottools::ui_filedrop)
	cmake -S . -B build -G Ninja && cmake --build build --target rottools_ui_filedrop

##@ Quality
# clang-format all hand-written sources (wxFormBuilder *Wx.* files are excluded).
format:                ## Format all non-generated sources
	find . -path ./build -prune -or \( \( -name "*.cpp" -or -name "*.h" \) -not -name "*Wx.cpp" -not -name "*Wx.h" \) -exec clang-format -i {} +

# Static analysis. wxFormBuilder-generated *Wx.h/*Wx.cpp are excluded.
# constParameterCallback is suppressed globally: wxWidgets' Bind() requires event
# handlers to take a non-const reference.
# ctuOneDefinitionRuleViolation is suppressed because rotreader and rotpad are
# separate executables whose frame classes intentionally share the name MainFrame.
check:                 ## Run cppcheck static analysis over libs + apps
	cppcheck --std=c++20 --enable=warning,style,performance,portability \
		--suppress=missingIncludeSystem \
		--suppress=constParameterCallback \
		--suppress=ctuOneDefinitionRuleViolation \
		--suppress="*:*Wx.h" --suppress="*:*Wx.cpp" \
		--inline-suppr --error-exitcode=1 -i build --quiet \
		libs apps

clean:                 ## Remove build/ and dist/
	rm -rf ./build ./dist

##@ Releases
bump-version:          ## Create and push <tool>-<version> (TOOL=<tool> VERSION=<X.Y.Z>)
	@if [ -z "$(TOOL)" ] || [ -z "$(VERSION)" ]; then \
		echo "usage: make bump-version TOOL=<tool> VERSION=<X.Y.Z>" >&2; \
		exit 2; \
	fi
	./scripts/bump-version.zsh "$(TOOL)" "$(VERSION)"

release-tag:           ## Pull main and push its <tool>-v<version> tag (TOOL=<tool>)
	@if [ -z "$(TOOL)" ]; then \
		echo "usage: make release-tag TOOL=<tool>" >&2; \
		exit 2; \
	fi
	./scripts/release-tag.zsh "$(TOOL)"

cleanup-branches:      ## Delete local and origin branches already merged into main
	./scripts/cleanup-merged-branches.zsh

# internal: (re)configure the tree with the per-library demo apps enabled
_demos:
	cmake -S . -B build -G Ninja -DROTTOOLS_BUILD_LIB_APPS=ON
