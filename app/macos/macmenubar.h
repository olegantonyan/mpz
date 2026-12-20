#ifndef MACMENUBAR_H
#define MACMENUBAR_H

#include "config/global.h"
#include "config/local.h"
#include "playback/playbackcontroller.h"
#include "sort_ui/sortmenu.h"
#include "shortcuts.h"
#include "modusoperandi.h"

#include <QAction>
#include <QObject>
#include <QVector>
#include <QPair>
#include <QAction>

// Cyclic: mainwindow.h includes this header.
class MainWindow;

// Builds the native macOS menu bar (mpz / Playback / View / Window / Help) for the given window. All items live
// here rather than in the in-window hamburger menu, which is hidden on macOS (see MainWindow::setupMainMenu).
class MacMenuBar : public QObject {
  Q_OBJECT
public:
  MacMenuBar(MainWindow *window, Config::Global &global_c, Config::Local &local_c,
             Shortcuts *shortcuts, Playback::Controller *player, ModusOperandi &modus,
             SortUi::SortMenu *sort_menu, QAction *cover_toggle, QAction *lyrics_toggle, QAction *lock_toggle, QAction *follow_cursor_toggle, QAction *stop_after_current_toggle);

private:
  MainWindow *window;
  Config::Global &global_conf;
  Config::Local &local_conf;
  ModusOperandi &modus_operandi;

  QVector<QPair<Shortcuts::Action, QAction *>> shortcut_actions;
  void applyShortcuts(const Shortcuts *shortcuts);
};

#endif // MACMENUBAR_H
