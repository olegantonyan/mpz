#include "localfs.h"

#include <QDebug>

namespace DirectoryUi {
  namespace DirectoryModel {
    Localfs::Localfs(QObject *parent) : QFileSystemModel(parent) {
      setReadOnly(true);
      setNameFilterDisables(false);
      setFilter(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    }

    void Localfs::loadAsync(const QString &path) {
      if (rootPath() != path) {
        setRootPath(path);
      } else {
        emit directoryLoaded(path); // emit anyway to let view refresh
      }
    }

    QModelIndex Localfs::rootIndex() const {
      return index(rootPath());
    }

    bool Localfs::rename(const QModelIndex &index, const QString &name) {
      setReadOnly(false);
      const bool ok = setData(index, name, Qt::EditRole);
      setReadOnly(true);
      return ok;
    }

    int Localfs::columnCount(const QModelIndex &parent) const {
      Q_UNUSED(parent);
      return 1;
    }
  }
}



