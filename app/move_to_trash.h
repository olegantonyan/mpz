#ifndef MOVE_TO_TRASH_H
#define MOVE_TO_TRASH_H

#include <QString>

bool trashSupported();
bool moveToTrash(const QString &absolute_path);

#endif // MOVE_TO_TRASH_H
