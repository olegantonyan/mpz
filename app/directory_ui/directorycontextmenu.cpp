#include "directorycontextmenu.h"
#include "icons.h"
#include "move_to_trash.h"

#include <QMenu>
#include <QAction>
#include <QDesktopServices>
#include <QClipboard>
#include <QApplication>
#include <QUrl>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>

#include <algorithm>
#include <utility>

namespace {
  QStringList outermostPaths(QStringList paths) {
    paths.removeDuplicates();
    QStringList result;
    for (const auto &path : std::as_const(paths)) {
      const bool nested = std::any_of(paths.cbegin(), paths.cend(), [&path](const QString &other) {
        return path.startsWith(other + '/');
      });
      if (!nested) {
        result << path;
      }
    }
    return result;
  }

  QStringList fileNames(const QStringList &paths) {
    QStringList result;
    for (const auto &path : paths) {
      result << QFileInfo(path).fileName();
    }
    return result;
  }

  QKeySequence renameKeys() {
    return QKeySequence(Qt::Key_F2);
  }

  QKeySequence deleteKeys() {
#ifdef Q_OS_MACOS
    return QKeySequence(Qt::CTRL | Qt::Key_Backspace);
#else
    return QKeySequence(Qt::Key_Delete);
#endif
  }

  QKeySequence permanentDeleteKeys() {
#ifdef Q_OS_MACOS
    return QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Backspace);
#else
    return QKeySequence(Qt::SHIFT | Qt::Key_Delete);
#endif
  }

  QKeySequence pressedKeys(const QKeyEvent *event) {
    auto modifiers = event->modifiers();
    modifiers.setFlag(Qt::KeypadModifier, false);
    return QKeySequence(event->key() | static_cast<int>(modifiers));
  }
}

namespace DirectoryUi {
  DirectoryContextMenu::DirectoryContextMenu(DirectoryModel::Proxy *m, QTreeView *v, QLineEdit *s, Config::Global &global_cfg, QObject *parent) : QObject(parent), model(m), view(v), search(s), global_conf(global_cfg) {
    Q_ASSERT(model);
    Q_ASSERT(view);
    Q_ASSERT(search);
  }

  void DirectoryContextMenu::showRadioMenu(const QPoint &pos, const QModelIndex &index) {
    QModelIndexList selected = view->selectionModel()->selectedRows();
    if (!selected.contains(index)) {
      selected = QModelIndexList{index};
    }
    const auto tracks = model->tracksAt(selected);
    const auto homepage = index.data(DirectoryModel::RadioRole::Homepage).toString();

    QMenu menu;
    QAction clear_filter(tr("Clear filter"));
    clear_filter.setIcon(Icons::get(Icons::Icon::Cancel));
    QAction create_playlist(tr("Create new playlist"));
    create_playlist.setIcon(Icons::get(Icons::Icon::NewPlaylist));
    QAction append_to_playlist(tr("Append to current playlist"));
    append_to_playlist.setIcon(Icons::get(Icons::Icon::AddToPlaylist));
    QAction open_homepage(tr("Open station homepage"));
    open_homepage.setIcon(Icons::get(Icons::Icon::Info));
    QAction edit_stations(tr("Edit stations..."));
    edit_stations.setIcon(Icons::get(Icons::Icon::Edit));

    connect(&create_playlist, &QAction::triggered, this, [&]() {
      emit createNewPlaylistFromTracks(tracks, model->displayName(index));
    });
    connect(&append_to_playlist, &QAction::triggered, this, [&]() {
      emit appendTracksToCurrentPlaylist(tracks);
    });
    connect(&open_homepage, &QAction::triggered, this, [&]() {
      QDesktopServices::openUrl(QUrl(homepage));
    });
    connect(&edit_stations, &QAction::triggered, this, [&]() { emit editStations(); });

    if (!search->text().isEmpty()) {
      connect(&clear_filter, &QAction::triggered, this, [&]() { search->clear(); });
      menu.addAction(&clear_filter);
      menu.addSeparator();
    }

    create_playlist.setEnabled(!tracks.isEmpty());
    append_to_playlist.setEnabled(!tracks.isEmpty());
    menu.addAction(&create_playlist);
    menu.addAction(&append_to_playlist);
    if (!homepage.isEmpty()) {
      menu.addAction(&open_homepage);
    }
    menu.addSeparator();
    menu.addAction(&edit_stations);
    menu.exec(view->viewport()->mapToGlobal(pos));
  }

  void DirectoryContextMenu::show(const QPoint &pos) {
    auto index = view->indexAt(pos);
    if (!index.isValid()) {
      return;
    }
    if (model->isRadioActive()) {
      showRadioMenu(pos, index);
      return;
    }
    const QStringList selected_paths = selectedPaths();
    QList<QDir> selected_dirs;
    for (const auto &path : selected_paths) {
      selected_dirs << QDir(path);
    }

    auto filepath = QDir(model->filePath(index));

    QMenu menu;
    QAction clear_filter(tr("Clear filter"));
    clear_filter.setIcon(Icons::get(Icons::Icon::Cancel));
    QAction create_playlist(tr("Create new playlist"));
    create_playlist.setIcon(Icons::get(Icons::Icon::NewPlaylist));

    QAction append_to_playlist(tr("Append to current playlist"));
    append_to_playlist.setIcon(Icons::get(Icons::Icon::AddToPlaylist));
    QAction open_in_filemanager(tr("Open in file manager"));
    open_in_filemanager.setIcon(Icons::get(Icons::Icon::FolderReveal));
    QAction rename(tr("Rename…"));
    rename.setIcon(Icons::get(Icons::Icon::Edit));
    rename.setShortcut(renameKeys());
    QAction remove(deletesPermanently() ? tr("Delete permanently…") : tr("Move to trash"));
    remove.setIcon(Icons::get(Icons::Icon::Trash));
    remove.setShortcut(deleteKeys());

    connect(&create_playlist, &QAction::triggered, this, [&]() {
      emit createNewPlaylist(selected_dirs);
    });
    connect(&append_to_playlist, &QAction::triggered, this, [&]() {
      emit appendToCurrentPlaylist(selected_dirs);
    });
    connect(&open_in_filemanager, &QAction::triggered, [&]() {
      QDesktopServices::openUrl(QUrl::fromLocalFile(filepath.absolutePath()));
    });
    connect(&rename, &QAction::triggered, this, [&]() {
      renameEntry(selected_paths.first());
    });
    connect(&remove, &QAction::triggered, this, [&]() {
      deleteEntries(selected_paths, deletesPermanently());
    });
    if (!search->text().isEmpty()) {
      connect(&clear_filter, &QAction::triggered, this, [&]() {
        search->clear();
      });
      menu.addAction(&clear_filter);
      menu.addSeparator();
    }

    menu.addAction(&create_playlist);
    menu.addAction(&append_to_playlist);
    if (model->modus_operandi.get() == ModusOperandi::MODUS_LOCALFS) {
      menu.addAction(&open_in_filemanager);
    }
    if (model->fileOperationsAvailable() && !selected_paths.isEmpty()) {
      menu.addSeparator();
      if (selected_paths.size() == 1) {
        menu.addAction(&rename);
      }
      menu.addAction(&remove);
    }
    menu.exec(view->viewport()->mapToGlobal(pos));
  }

  bool DirectoryContextMenu::handleKeyPress(const QKeyEvent *event) {
    if (!model->fileOperationsAvailable()) {
      return false;
    }
    const QKeySequence keys = pressedKeys(event);
    if (keys == renameKeys()) {
      const QStringList paths = selectedPaths();
      if (paths.size() == 1) {
        renameEntry(paths.first());
      }
      return true;
    }
    if (keys == deleteKeys() || keys == permanentDeleteKeys()) {
      deleteEntries(selectedPaths(), keys == permanentDeleteKeys() || deletesPermanently());
      return true;
    }
    return false;
  }

  QStringList DirectoryContextMenu::selectedPaths() const {
    QStringList paths;
    for (const auto &i : view->selectionModel()->selectedRows()) {
      paths << model->filePath(i);
    }
    return paths;
  }

  bool DirectoryContextMenu::deletesPermanently() const {
    return !trashSupported() || global_conf.libraryDeletePermanently();
  }

  bool DirectoryContextMenu::confirmPermanentDelete(const QStringList &paths) const {
    const QStringList names = fileNames(paths);
    const QString question = names.size() == 1
      ? tr("Delete “%1” permanently?").arg(names.first())
      : tr("Delete %n items permanently?", nullptr, names.size());
    QMessageBox box(QMessageBox::Warning, tr("Delete permanently"), question, QMessageBox::NoButton, view);
    box.setInformativeText(tr("This cannot be undone."));
    if (names.size() > 1) {
      box.setDetailedText(names.join('\n'));
    }
    auto *confirm = box.addButton(tr("Delete"), QMessageBox::DestructiveRole);
    box.setDefaultButton(box.addButton(QMessageBox::Cancel));
    box.exec();
    return box.clickedButton() == confirm;
  }

  void DirectoryContextMenu::renameEntry(const QString &path) {
    const QFileInfo info(path);
    const QString old_name = info.fileName();
    bool ok = false;
    const QString name = QInputDialog::getText(view, tr("Rename"), tr("New name:"), QLineEdit::Normal, old_name, &ok).trimmed();
    if (!ok || name.isEmpty() || name == old_name) {
      return;
    }
    if (name.contains('/') || name.contains('\\')) {
      QMessageBox::warning(view, tr("Rename"), tr("A name cannot contain / or \\."));
      return;
    }
    const bool case_only = name.compare(old_name, Qt::CaseInsensitive) == 0;
    if (!case_only && QFileInfo::exists(info.dir().filePath(name))) {
      QMessageBox::warning(view, tr("Rename"), tr("“%1” already exists.").arg(name));
      return;
    }
    if (!model->renameFile(path, name)) {
      QMessageBox::warning(view, tr("Rename"), tr("Could not rename “%1”.").arg(old_name));
    }
  }

  void DirectoryContextMenu::deleteEntries(const QStringList &paths, bool permanent) {
    const QStringList targets = outermostPaths(paths);
    if (targets.isEmpty()) {
      return;
    }
    if (permanent && !confirmPermanentDelete(targets)) {
      return;
    }
    QStringList failed;
    for (const auto &path : targets) {
      const bool ok = permanent ? model->removeFile(path) : moveToTrash(path);
      if (!ok) {
        failed << path;
      }
    }
    if (failed.isEmpty()) {
      return;
    }
    const QString title = permanent ? tr("Delete permanently") : tr("Move to trash");
    const QString text = permanent ? tr("Could not delete:") : tr("Could not move to trash:");
    QMessageBox::warning(view, title, text + "\n\n" + fileNames(failed).join('\n'));
  }
}
