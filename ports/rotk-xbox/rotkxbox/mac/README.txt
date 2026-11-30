The Return of the King (Xbox) - native macOS port
=================================================
By Shagg, with Claude (Anthropic). Part of Athelas.

An unofficial native port of the original Xbox game The Lord of the Rings:
The Return of the King (US release), recompiled to run on Apple Silicon Macs
without an emulator, Wine or CrossOver. No game files are included: you need
your own US Xbox copy, as a disc image (.iso) or its extracted files
(default.xbe with the game's folders beside it). Not affiliated with or
endorsed by Electronic Arts, New Line Cinema, Warner Bros. or the Tolkien
Estate.


REQUIREMENTS
------------
- A Mac with Apple Silicon (M1 or newer) and macOS 13 Ventura or newer.
  Intel Macs aren't supported.
- Nothing else: the Vulkan driver it draws through (on Metal) is inside the
  app.


RUNNING IT
----------
1. Unzip ROTKXbox-<version>-macos-arm64.zip (or open the .dmg and copy its
   folder out). Keep ROTKXbox.app in that folder.
2. Put your game beside ROTKXbox.app: the .iso, or a folder named assets
   with default.xbe at its top.
3. The first time, macOS says it can't check the app for malicious software
   (it isn't signed with a paid Apple Developer ID). Click Done (or Cancel),
   then open System Settings > Privacy & Security, scroll down to "ROTK
   Xbox was blocked..." and click Open Anyway, then Open. On macOS 13 and 14
   you can also Control-click the app, choose Open, then Open again. After
   that it starts with a double-click.

The game can be elsewhere: start the app, and when it says it can't find the
game, choose the folder or the .iso; it remembers the choice. Or from
Terminal: ROTKXbox.app/Contents/MacOS/ROTKXbox --game /path/to/folder-or.iso
(ROTKXBOX_GAME set to the path does the same).


WHERE ITS FILES GO
------------------
Settings (settings.toml), saves, logs, the shader cache, screenshots and
texture packs go to ~/Library/Application Support/Athelas/rotk-xbox (in
Finder: Go > Go to Folder..., then paste that path). To move them, set
ROTKXBOX_DATA to another folder. To keep everything in the app's folder
instead (on an external drive, say), put an empty file named portable.txt
beside ROTKXbox.app. Your game files are only read, never changed.


KEYS
----
Cmd+F (or Ctrl+Cmd+F, or the window's green button): fullscreen and back.
Cmd+Q: quit. F10 or Back + Start: settings menu. \ (above Return):
screenshot. On a Mac keyboard the F keys may need the fn key held. The full
key list is in the port's README (ports/rotk-xbox/rotkxbox/README.md on
GitHub). Xbox, PlayStation and other controllers macOS knows work over USB or
Bluetooth.


IF SOMETHING GOES WRONG
-----------------------
The log (logs/rotkx.log in the folder above) says why the game stopped. A
crash also leaves a crash log in logs/CrashDumps. Include both when you
report a problem: https://github.com/Shagg88/Athelas/issues


LICENCES
--------
The port is MIT licensed. ROTKXbox.app/Contents/Resources holds LICENSE.txt,
the recompiler runtime's licence, and THIRD_PARTY.txt with the licences of
the libraries built into the program and of the Vulkan loader and driver in
Contents/Frameworks.
