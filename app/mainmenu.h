#ifndef MAINMENU_H
#define MAINMENU_H

#include "config/global.h"
#include "config/local.h"
#include "modusoperandi.h"

#include <QAction>
#include <QObject>
#include <QToolButton>
#include <QList>
#include <QAction>

class MainMenu : public QObject {
  Q_OBJECT
public:
  explicit MainMenu(QToolButton *btn, Config::Global &global_c, Config::Local &local_c, ModusOperandi &modus);

  void setPlaybackActions(const QList<QAction *> &actions);
  void setViewActions(const QList<QAction *> &actions);

signals:
  void exit();
  void openSettings();
  void openPlaybackLog();
  void openEqualizer();
  void openReplayGain();

public slots:
  void on_open();

private:
  QToolButton *button;
  QList<QAction *> playback_actions;
  QList<QAction *> view_actions;

  Config::Global &global_conf;
  Config::Local &local_conf;
  ModusOperandi &modus_operandi;
};

#endif // MAINMENU_H
