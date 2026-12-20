#ifndef DIRECTORYCONTEXTMENU_H
#define DIRECTORYCONTEXTMENU_H

#include "directorymodel/proxy.h"
#include "config/global.h"
#include "track.h"
#include "playlist/playlist.h"

#include <QObject>
#include <QPoint>
#include <QTreeView>
#include <QLineEdit>
#include <memory>
#include <QAction>
#include <QDir>
#include <QStringList>
#include <QKeyEvent>

namespace DirectoryUi {
  class DirectoryContextMenu : public QObject {
    Q_OBJECT
  public:
    explicit DirectoryContextMenu(DirectoryModel::Proxy *model, QTreeView *view, QLineEdit *seacrh, Config::Global &global_cfg, QObject *parent = nullptr);

    bool handleKeyPress(const QKeyEvent *event);

  public slots:
    void show(const QPoint &pos);

  signals:
    void createNewPlaylist(const QList<QDir> &filepaths);
    void appendToCurrentPlaylist(const QList<QDir> &filepaths);
    void createNewPlaylistFromTracks(const QVector<Track> &tracks, const QString &name);
    void appendTracksToCurrentPlaylist(const QVector<Track> &tracks);
    void editStations();

  private:
    void showRadioMenu(const QPoint &pos, const QModelIndex &index);
    QStringList selectedPaths() const;
    bool deletesPermanently() const;
    bool confirmPermanentDelete(const QStringList &paths) const;
    void renameEntry(const QString &path);
    void deleteEntries(const QStringList &paths, bool permanent);

    DirectoryModel::Proxy *model;
    QTreeView *view;
    QLineEdit *search;
    Config::Global &global_conf;
  };
}

#endif // DIRECTORYCONTEXTMENU_H
