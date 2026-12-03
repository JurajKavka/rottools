# File browser keyboard layout on macOS

Add **Settings → File Browser Keyboard Layout** to ROT Reader and ROT Pad on macOS. Use two radio items, **macOS** and **Windows-style**, with **macOS** selected by default. Windows-style changes the keys for opening and renaming in the file browser. Switching back restores the current macOS behavior immediately.

| Action in the file browser | macOS (default) | Windows-style on macOS |
| --- | --- | --- |
| Open the selected file or enter the selected folder | ⌘O or double-click | Return, keypad Enter, ⌘O, or double-click |
| Rename the selected item | Return or keypad Enter | F2 |
| Cut, copy, and paste | ⌘X, ⌘C, ⌘V | ⌘X, ⌘C, ⌘V |
| Move to Trash | ⌘⌫ | ⌘⌫ |
| Delete permanently | ⌘⌥⌫ | ⌘⌥⌫ |

Return and F2 follow the selected layout when the file tree has focus and exactly one eligible item is selected. While editing a filename, Return confirms the edit and Escape cancels it. When the document editor has focus, its existing shortcuts apply. File → Open keeps its current behavior in both layouts, including opening the file dialog when no browser item is eligible.

Use the existing Settings menu so people can switch even when the file browser is closed. Store the preference per app and apply changes to all of that app’s open windows without a restart. Default to macOS if the setting is missing or unrecognized. Windows and Linux keep their existing shortcuts and do not show this macOS setting.

## Implementation outline

1. Keep the operating system and the selected layout separate. The platform still determines Command-based accelerators and the handling of the native inline editor. The layout determines only the browser’s unmodified open and rename keys.
2. Extend [KeyboardBindings](../libs/ui/KeyboardBindings/KeyboardBindings.cpp) to update those keys at runtime while retaining the existing command IDs and enabled states. In Windows-style mode on macOS, route Return and keypad Enter to a browser-local Open command. In macOS mode, those keys continue to dispatch Rename. F2 dispatches Rename only in Windows-style mode on macOS.
3. Keep the existing macOS guard for the columnless activation that precedes the Return key event in [FileBrowserTreePanel](../libs/ui/FileBrowserTreePanel/FileBrowserTreePanel.cpp). Handle keyboard Open through one path so Return opens an item only once. Reuse the existing selection checks and open action. Suspend the browser’s Open and Rename bindings during inline editing so the native editor receives Return. Derive the context menu’s Open and Rename shortcut labels from the active bindings.
4. Populate the existing Settings menu in each app’s hand-written frame on macOS, where the layout options apply. Save and load the choice through [AppConfigFunctions](../libs/backend/AppConfigFunctions/AppConfigFunctions.cpp), and pass the layout to the shared panel. The panel can also be used without app settings, with the platform default.

## What to verify

- On macOS, try both layouts with a selected file and folder. Test Return, keypad Enter, F2, ⌘O, and double-click. Check that opening fires once. With no selection or multiple selections, the unmodified shortcuts should do nothing. The parent row should navigate up when opened and cannot be renamed.
- Start renaming with F2, then use Return and Escape to finish and cancel. Check that switching layouts updates the menu labels and that the browser shortcuts stay out of the document editor.
- Verify Command-based clipboard and deletion shortcuts in both layouts. Switch back to macOS with two windows open, then relaunch and confirm the preference was saved.
- On Windows and Linux, check that the existing open and rename shortcuts still work and the layout setting is absent.
