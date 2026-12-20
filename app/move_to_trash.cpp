#include "move_to_trash.h"

#include <QFile>
#include <QtGlobal>

bool trashSupported() {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
  return true;
#else
  return false;
#endif
}

bool moveToTrash(const QString &absolute_path) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
  return QFile::moveToTrash(absolute_path);
#else
  Q_UNUSED(absolute_path)
  return false;
#endif
}
