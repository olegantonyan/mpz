## [next] -  

### Added

- Rename and delete files and folders from the library tree context menu. Delete moves them to trash; an option in Settings → Library deletes them permanently instead. Keys in the library tree: F2 renames, Delete runs the chosen delete, Shift+Delete deletes permanently (⌘⌫ and ⌥⌘⌫ on macOS)
- Stop after current track: a button in the playlist pane, next to "Playback follows cursor". It switches off once playback stops. "Playback follows cursor" is now an icon button too, with its name in the tooltip. Both are also in the main menu and in the macOS Playback menu (#237)

### Fixed

### Misc

## [2.1.10] - 2026-12-17 

### Added

- Crossfade, up to 12 s, in Settings → Playback. A fade occurs only at the end of a song
- An option to keep the tracks of one album gapless when crossfade is on
- MixRamp: the songs overlap at their quiet parts. mpz measures the loudness during playback, so the songs do not need tags
- Add repeat-one playback mode (@onekyuu)


### Fixed

- Fix gapless track-end handling for drained audio and CUE tracks (@onekyuu)
- Radio streams did not play if the URL had a query string, for example `?token=...`

### Misc

- Settings: a new Playback tab. The playback options moved there from the General and Advanced tabs

## [2.1.9] - 2026-11-04 

### Added

- Theme setting: Follow system (default), Light or Dark
  - macOS: native light/dark appearance
  - Windows 11: native style, dark title bar
  - Windows 10: Dark switches to the Fusion style, since the native style has no dark mode
  - KDE Plasma: picking the scheme the system already uses changes nothing. Picking the opposite one switches mpz to Breeze Light or Breeze Dark colors with your accent color, title bar included, the same way KDE apps apply a per-app color scheme
  - GNOME, Xfce and other GTK-based desktops: Qt's GTK theme plugin switches to the GTK theme's own light/dark variant (e.g. Adwaita dark)
  - Other Linux desktops, Flatpak without a matching theme, Qt older than 6.8: Breeze Light/Dark colors if Breeze is installed, otherwise a generic light/dark palette
  - Styles that draw their own colors (e.g. Kvantum) ignore the setting

### Fixed

- mpz offered as a handler for WMV and Ogg video files (Linux)

### Misc

- Skip the PipeWire `node.linger` workaround on Qt 6.11.3+ (QTBUG-149181)
- Windows and Mac builds updated to Qt 6.12

## [2.1.8] - 2026-10-18 

### Added

- Show ReplayGain data in track info dialog

### Fixed

- Crash when an audio device disappears, notably while paused (Linux, WirePlumber 0.5.18+)
- One more crash on audio device removal (Linux, PipeWire)

### Misc

## [2.1.7] - 2026-09-21 

### Fixed

- Album cover and lyrics sidebar sometimes squeezed narrow on startup
- Loose tracks next to album folders picked up another album's cover instead of embedded art

### Misc

- Keyboard shortcuts editor moved into Settings
- Crash reports carry module-relative addresses and the fault address
- MPRIS object is unregistered on quit
- Update vendored TagLib to 2.3.2
- Update vendored libmpdclient to 2.27

## [2.1.6] - 2026-09-02

### Fixed

- Crash when a retired decoder was destroyed while running
- Play button starts the selected playlist when nothing is selected
- Sorting: "Arist" typo in default presets, old presets repaired
- MPD: stale errors breaking later commands, multi-track delete hitting wrong rows, save over existing playlist on 0.24, last queued track skipped on priority reset, missing port, endless retries on a never-connected address
- Radio: stopping while connecting froze the UI
- Dynamic range scan stuck on a missing file
- Playlist name when the library folder name repeats in the path
- Long track titles widened the window and blocked resizing it back down

## [2.1.5] - 2026-08-26

### Added

- ReplayGain: optional dynamics compensation
- Option to show playlist column headers
- Play button creates a playlist from the library selection when there is nothing to play

### Fixed

- Regression: playback continues on default device when current one disappeared
- Sorting: natural order for file and folder names
- Fewer crashes in the PipeWire audio backend when an output device disappears
- Crash at startup when opening files or folders from the command line or file manager

### Misc

- AppImage: delta updates via zsync

## [2.1.4] - 2026-08-18

### Added

- ReplayGain: read/write peaks data into tags or separate file preserving the original audio files unchanged

### Fixed

- Crash on exit with PipeWire: audio is now released before the event loop stops
- FLAC files that don't play (stuck at 0:00, no waveform) when frame headers omit the sample rate

### Misc

- Gapless playback is always on; Settings toggle is gone. `ENABLE_GAPLESS` build option remains

## [2.1.3] - 2026-08-10

### Added

- Dynamic range analyzer (playlist context menu or track info dialog), in Foobar's text format
- Editable keyboard shortcuts

### Fixed

- Equalizer dialog no longer modal, can control player underneath it while open
- Seek while paused

### Misc

## [2.1.2] - 2026-08-01

### Added

- Seekbar can show the track waveform, off by default (Settings → Interface)
- Drag folders, radio stations and tracks between the library, playlist and playlists panels
- macOS: animated dock icon while playing, can be disabled in settings
- Settings: ability to turn off global media key grabbing. Only X11 and legacy Windows builds grab keys; elsewhere the OS integration (MPRIS, SMTC, macOS) handles them, and Wayland forbids grabs
- Output device button shows the selected device name
- Album artist and disc number tags: columns, sorting, tag editor. Default sort now respects disc number

### Fixed

- Playback follows cursor: removing the selected track no longer jumps to the first track or leaves playback silent
- Windows: duplicate Apps & Features entries after reinstall
- Linux: app icon shows again in PulseAudio/PipeWire volume mixers, broken by the .desktop rename in 2.1.1

### Misc

- update vendored TagLib to 2.3.1

## [2.1.1] - 2026-07-24

### Misc

- Linux: AppStream metainfo added
- Linux: mpz.desktop file rename to org.mpz_player.mpz.desktop - modern freedesktop's convention - may break pinned to favorites app, desktop link, etc, fix by re-pinning
- Linux: experimental Flatpak

## [2.1.0] - 2026-07-23

### Added

- Gapless playback: no silence at track boundaries. Toggle it and set its decoded-audio memory buffer (default 100 MB) under Settings → Advanced. Only Qt6
- Radio streams improvements: HTTPS support, new playlist row view, IceCast's new status-json.xsl support for stream title
- Dedicated "Radio" library with built-in stations. Raw playlists with streams can still be played directly, or imported into radio library
- Equalizer with 10-band and parametric modes, supports AutoEq presets. On/off and preset are per output device ("Default" counts as a device); presets themselves are shared. Follows the device actually in use, so unplugging one switches the EQ along with the audio

### Fixed

- Crash when deleting playlists

### Misc

- Build option `ENABLE_GAPLESS` (default on, Qt6 only) compiles the gapless engine in or out
- Native Linux aarch64 repositories

## [2.0.17] - 2026-07-16

### Added

- Controls bar (buttons, seekbar, menu) now spans the full window width, with cover and lyrics panels below it
- Controls bar can be moved to the top or bottom and locked in place from the menu
- macOS: optional menu bar icon
- Tray menu: "Show mpz"
- Track info: tabs with all tags, file and audio metadata
- Download missing album covers online (off by default)

### Fixed

- Unchecking all lyrics providers no longer re-enables them

- Tray click hides the window only if "close to tray" is enabled
- Linux: tray click switches to the window's desktop instead of hiding it
- Windows (legacy Qt5 build): the media play/pause key can now pause playback, not only start it
- Windows: media play/pause key now pauses while the window is minimized

### Misc

- Faster playlist creation: fewer tag reads per file, scanning runs on all cores
- Vendored libmpdclient updated to 2.26
- New build options: `ENABLE_QHOTKEY` (default on, off on macOS and Windows MSVC where the OS owns media keys), `USE_SYSTEM_QHOTKEY` (default off), `ENABLE_CRASH_HANDLER` (default on for Linux, macOS and MSVC), `USE_SYSTEM_CPPTRACE` (default off)

## [2.0.16] - 2026-07-13

### Added

- Dockable album cover and lyrics panels (hidden by default, toggled from the menu)
- Crash stack traces saved to a log file, openable from Settings (Linux, macOS, Windows)
- Opt-in automatic crash reporting

### Fixed

- Playback order combobox width truncation on some platforms/themes (https://github.com/olegantonyan/mpz/issues/202)

## [2.0.15] - 2026-07-10

### Added

- Drag-and-drop files/folders from the file manager into the playlists list (empty space creates a new playlist, dropping onto a playlist asks to create or append) and into the track list (inserts at the drop position)
- Bootstrap Icons for in-app icons (play/pause/context menus/etc)
- On systems without tray show warning under tray icon checkbox in settings
- macOS menu bar: live Playback menu, Jump to Playing Track, Full Screen
- macOS: show in-window hamburger menu again (alongside the native menu bar)
- Windows: "Uninstall mpz" Start Menu shortcut (Settings → Apps uninstall may not work)

### Fixed

- Windows installer: uninstalling/updating via the maintenance tool no longer tries to remove itself

### Misc

- experimental Linux AppImage build (x86_64 and arm64)

## [2.0.14] - 2026-07-07

### Added

- New icon (feat. @Hacker-Planet)
- Windows native media controls (SMTC): title/artist/album, cover art and play/pause/stop/next/prev in the system media overlay
- Windows taskbar: thumbnail buttons, progress bar and play/pause overlay

### Fixed

- Windows installer: removes the previous version automatically
- tray icon: left-click now shows/hides the window; the menu opens on right-click (previously left-click opened the menu)
- Windows Qt5 legacy build: high-DPI scaling (no longer tiny on scaled displays)

### Misc

- Windows Qt6 build switch to MSVC toolchain

## [2.0.13] - 2026-07-04

### Added

- macOS DMG contains link to /Applicaions for simplifying the installation
- hide hamburger icon on macOS in favor of native menubar
- on macOS closing the window hides it and keeps playing (Cmd+Q to quit); tray icon removed in favor of native Control Center/Dock controls

### Fixed

- on macOS "Show in Finder" for multiple selected tracks now opens a single Finder window per folder with all items selected, instead of one window per file

### Misc

- experimental Windows ARM64 build

## [2.0.12] - 2026-07-02

### Added

- macOS global media controls
- macOS dock menu
- update check on macOS and Windows;

### Fixed

- fix multi-file CUE (EAC gaps-appended) playing silence for every track after the first

## [2.0.11] - 2026-06-24

### Added

- Button to open tags editor dialog from track info

### Fixed

- fix multi-file CUE playback stopping after each track
- canceling library folder addition no longer adds empty line 

### Misc

## [2.0.10] - 2026-06-07

### Added

- New lyrics providers: NetEase, QQ Music, lyrics.ovh (have to be enabled in settings)

### Fixed

- Japanese translations corrected (@coolvitto)
- Fixed output device hotplug playback recovery on Linux Qt 6.11 with ffmpeg

### Misc

- Small bugfixes and minor imrovements

## [2.0.9] - 2026-05-30

### Added

- ability to sort and edit library folders (including mpd)
- option to make library filter only top-level folders

### Fixed

- fix macOS bundle name
- double-click on playlist starts playing this playlist (regression)
- fix radio streams with chunked proxied response 
- total playback time fixed

### Misc

- improved UI of changelog, about and settings dialogs
- improved macOS menu bar

## [2.0.8] - 2026-05-23

### Added

- CUE continious playback if next track is on the same file sequntially
- settings UI dialog
- better MPD server errors display
- tags editor dialog

### Fixed

- total and session playback time counter now works again
- in "sequential (no loop)" mode fixed playback state after the last track finished

### Misc

- minimize to tray option is now close to tray as more portable and reliable alternative

## [2.0.7] - 2026-05-19

### Added

- when showing track in file manager make it selected there (works on multiselection too)
- experimental build for macOS
- `stop_when_track_removed` global config option

### Fixed

- use album artist when artist tag is missing
- load m3u in playlists now correclty works on radio streams

### Misc

- replaced DeathHandler with cpptrace which is able to print meaningful stacktrace without debug symbols

## [2.0.6] - 2026-05-13

### Added

- Japanese language tanslations (@coolvitto)
- drag-n-drop rearrangement in playlists and playlist views

### Fixed

- minor bugfixes and potential crashes

### Misc

- update vendored taglib to 2.3

## [2.0.4] - 2026-05-07

### Added

- lyrics in track info dialog from embedded tag, sidecar and https://lrclib.net

### Fixed

- fix previous track in randon mode (now it's actual previously played track)
- CUE parsing is now more robust and handles partially broken CUEs

### Misc

- update vendored yaml-cpp to 0.9.0
- update vendored taglib to 2.2.1

## [2.0.3] - 2026-01-18

### Added

- DeathHandler library that prints stack trace upon crash (Linux only)
- Track info dialog shows file path with mpd server url for mpd tracks

### Fixed

- hide "show in file manager" menu items in mpd mode

### Misc

## [2.0.2] - 2025-12-21

### Added

- show mpd error message in sliding banner

### Fixed

- CUE no longer stops after current track

## [2.0.1] - 2025-12-15

### Fixed

- library switch not working upon first launch
- out-of-bounds crash when current_library is higher than number of library paths
- mpd playlist rename now works

### Misc

- Arch AUR packages build with system-wide libmpdclient

## [2.0.0] - 2025-12-13

### Added

- Experimental mpd (https://musicpd.org) client mode. MPD server can be added as a library

## [1.1.3] - 2025-10-08

### Fixed

- hotfix: segfault when creating playlist without configured library paths

## [1.1.2] - 2025-10-05

### Added

- when creating playlist from directory tree name it as full relative to library path
- mpris_blacklist global config option which allows to ignore certain MPRIS senders

### Fixed

- added optional hack for Linux PipeWire to avoid output streams duplication when unpausing, enabled at compile time via ENABLE_PIPEWIRE_STREAM_NAME_HACK macro 

### Misc

- update built-in Taglib to 2.1.1

## [1.1.1] - 2025-01-31

### Fixed
- fix current time on tray menu
- fix MPRIS "Stop" when playing radio stream
- fix MPRIX seek value

### Misc
- embedded covers use cache dir instead of tmp

## [1.1.0] - 2024-12-18

### BREAKING CHANGE
- Track duration is now in milliseconds. It will be converted from seconds to milliseconds upon loading playlists from local config. Previous versions won't be able to work with updated config. To use old version after launching the new one you'll have to remove all playlists, or manually divide duration by 1000 in local config

### Fixed
- improve radio streams in Qt6
- unpause after a long pause in Qt6 on Linux/ffmpeg sometimes caused no sound

### Misc
- switch to CMake
- update built-in Taglib to 2.0.2 and Yaml cpp to 0.8.0
- fix deprecation warnings
- C++17

## [1.0.26] - 2024-12-01
### Added
- Output device selector in Qt6

### Fixed
- Bug with radio streams in Qt6

### Misc

## [1.0.25] - 2024-08-19
### Added
- sequential (no loop) playback order

### Fixed
- minor fixes in translations

### Misc

## [1.0.24] - 2024-05-21

### Fixed
- start position of track with CUE
- filter playlists with long list view

### Misc
- no more crash under Wayland (disabled QHotKey registration)

## [1.0.23] - 2023-02-18
### Added
- ability to inhibit sleep on Windows
- "Open config directory" main menu option
- workaround for KDE Plasma 5.27 - playlist row height can be set in global config via "playlist_row_height"

## [1.0.22] - 2022-11-07
### Added
- track info window: context menu for cover art
- Serbian language translation
- scroll playlists view to bottom upon addind new playlist

### Misc
- update built-in Taglib to 1.13

## [1.0.21] - 2022-08-28
### Misc
- new endpoint for feedback form (Heroku no longer free)

## [1.0.20] - 2022-05-28
### Added
- keyboard shortcut to jump to playing track
- config files location in "about" dialog

### Fixed
- reduce stdout spam from sleep lock

### Misc
- ability to build against system taglib and yaml-cpp (used by default for AUR packages)

## [1.0.19] - 2021-12-08

### Fixed
- saving renamed playlist

### Added
- support embedded album covers
- show covers in track info dialog

## [1.0.18] - 2021-11-28

### Fixed
- build with older Qt versions fixed
- MPRIS track info updates with the stream metadata

## [1.0.17] - 2021-11-28
### Added
- expose album covers through MPRIS: show them in KDE media player widget

### Fixed
- MPRIS fix seek (was broken in KDE media player widget)

## [1.0.16] - 2021-11-24
### Added
- Ability to inhibit automatic sleep while playing on Linux

### Misc
- Qt6 support
- Update QHotKey to 1.5.0

## [1.0.15] - 2021-08-24
### Added
- "Save settings" main menu item to force saving settings and playlists to both config files
- Ability to select playlist via enter key
- Added "Search on web" track dialog menu item

### Misc
- Update yaml cpp to 0.7.0

## [1.0.14] - 2021-08-16
### Added
- "Play" context menu item in playlists view
- "Jump to current track" context menu item status bar
- "Keyboard shortcuts" menu item
- Ability to sort library tree by date

### Misc
- Update Taglib to 1.12
- Update QHotKey to 1.4.2

## [1.0.13] - 2021-03-13
### Added
- Sort by directory
- Stream keep alive

## [1.0.12] - 2021-03-13
### Skipped

## [1.0.11] - 2020-12-13
### Added
- Configurable playlist columns
- Playback log size config option

### Fixed
- Show in file manager works on stream playlists
- Single instance IPC port change to non-ephemeral (31341)

## [1.0.10] - 2020-11-07
### Added
- Option to reload playlist from filesystem
- Verbose title string in playback log
- Double click on playlist starts playing the first track

## [1.0.9] - 2020-11-01
### Added
- Option to keep only one instance

## [1.0.8] - 2020-10-31
### Added
- Support CUE with multiple files

## [1.0.7] - 2020-10-22
### Added
- Create new plylist from command line arguments
- MimeTypes support - able to open audio files in filemanager
- Icon of diffrent sizes for better desktop integration

## [1.0.6] - 2020-10-21
### Fixed
- Tracks rows height set to minimum regardless of distro default

### Added
- Context menu icons

## [1.0.5] - 2020-10-20
### Added
- Load and save m3u playlists

## [1.0.4] - 2020-10-19
### Added
- Playlist custom sort with UI

## [1.0.3] - 2020-10-16
### Added
- Ability to create playlist from multiple folders (multiselect)

## [1.0.2] - 2020-10-12
### Added
- Minimize to tray option
- Support opus files
- Double click on file in library creates a new playlist containing this file
- "Delete" key works in playlists and tracks view
- Added missing dependency on Debian and Ubuntu

## [1.0.1] - 2020-10-08
### Hotfixes
- Fix crash upon append to current playlist when there is no playlists
- Fixed typo in Russian translation

## [1.0.0] - 2020-10-08
### Initial public release
