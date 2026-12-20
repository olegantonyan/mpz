#include "directorycontroller.h"
#include "directorysettings.h"
#include "directorysortmenu.h"
#include "icons.h"
#include "modusoperandi.h"
#include "radiodelegate.h"
#include "radiolibrary.h"
#include "radiostationsdialog.h"

#include <QAction>
#include <QDebug>
#include <QMenu>
#include <QHeaderView>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QScrollBar>
#include <QDesktopServices>
#include <QApplication>
#include <QUrl>
#include <QTimer>
#include <QtGlobal>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QStyledItemDelegate>

#include <algorithm>

namespace DirectoryUi {
  Controller::Controller(QTreeView *v, QLineEdit *s, QComboBox *_libswitch, QToolButton *libcfg, QToolButton *_libsort, Config::Local &local_cfg, Config::Global &global_cfg, ModusOperandi &modus, QObject *parent) :
    QObject(parent),
    view(v),
    search(s),
    local_conf(local_cfg),
    global_conf(global_cfg),
    libswitch(_libswitch),
    libsort(_libsort),
    modus_operandi(modus)
    {
    Q_ASSERT(search);
    Q_ASSERT(view);

    view->setSelectionMode(QTreeView::ExtendedSelection);
    view->setDragDropMode(QTreeView::DragOnly);
    view->setDefaultDropAction(Qt::CopyAction);

    restore_scroll_once = true;

    model = new DirectoryModel::Proxy(modus_operandi, global_conf, this);
    view->setItemDelegate(new RadioDelegate(this));

    connect(model, &DirectoryUi::DirectoryModel::Proxy::directoryLoaded, this, [=] {
      view->setModel(model);
      view->setRootIndex(model->rootIndex());
      view->setHeaderHidden(true);
      view->setContextMenuPolicy(Qt::CustomContextMenu);
    });

    auto stored_paths = local_conf.libraryPaths();
    const int paths_before = stored_paths.size();
    stored_paths.erase(std::remove_if(stored_paths.begin(), stored_paths.end(),
                                      [](const QString &p) { return isRadioLibraryPath(p); }),
                       stored_paths.end());
    if (stored_paths.size() != paths_before) {
      local_conf.saveLibraryPaths(stored_paths);
      local_conf.sync();
    }

    if (local_conf.libraryPaths().empty()) {
      libswitch->addItem(QDir::homePath(), QDir::homePath());
    }
    populateLibrarySwitch();
    int current_index = qBound(0, local_conf.currentLibraryPath(), libswitch->count() - 1);
    libswitch->setCurrentIndex(current_index);
    selectLibrary(libswitch->itemData(current_index).toString());

    connect(libswitch, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [=](int idx) {
      const QString item_path = libswitch->itemData(idx).toString();
      if (isRadioLibraryPath(item_path)) {
        modus_operandi.onLibraryPathChange(item_path);
        local_conf.saveCurrentLibraryPath(idx);
        selectLibrary(item_path);
        return;
      }
      auto path = modus_operandi.onLibraryPathChange(idx);
      selectLibrary(path.isEmpty() ? item_path : path);
    });

    connect(search, &QLineEdit::textChanged, this, &DirectoryUi::Controller::on_search);

    search->setClearButtonEnabled(true);

    context_menu = new DirectoryContextMenu(model, view, search, global_conf, this);
    connect(context_menu, &DirectoryContextMenu::createNewPlaylist, this, &Controller::on_createNewPlaylist);
    connect(context_menu, &DirectoryContextMenu::appendToCurrentPlaylist, this, &Controller::appendToCurrentPlaylist);
    connect(context_menu, &DirectoryContextMenu::createNewPlaylistFromTracks, this, &Controller::createNewPlaylistFromTracks);
    connect(context_menu, &DirectoryContextMenu::appendTracksToCurrentPlaylist, this, &Controller::appendTracksToCurrentPlaylist);
    connect(context_menu, &DirectoryContextMenu::editStations, this, &Controller::editStations);
    connect(view, &QTreeView::customContextMenuRequested, context_menu, &DirectoryContextMenu::show);

    view->viewport()->installEventFilter(this); // viewport for mouse events, doesn't work otherwise
    view->installEventFilter(this);

    connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, [=](int val) {
      local_conf.saveLibraryViewScrollPosition(val);
    });

    connect(libcfg, &QToolButton::clicked, this, [=]() {
      settingsDialog(_libswitch);
    });

    connect(view, &QTreeView::doubleClicked, this, &Controller::on_doubleclick);

    sort_menu = new DirectoryUi::SortMenu(libsort);
    connect(sort_menu, &DirectoryUi::SortMenu::triggered, model, &DirectoryUi::DirectoryModel::Proxy::sortBy);
  }

  void Controller::on_search(const QString &term) {
    if (term.isEmpty()) {
      QTimer::singleShot(20, this, [=]() {
        if (view->selectionModel() == nullptr) {
          return;
        }
        if (!view->selectionModel()->selectedRows().isEmpty()) {
          view->scrollTo(view->selectionModel()->selectedRows().first(), QAbstractItemView::PositionAtCenter);
        }
      });
    }
    model->filter(term);
    if (radioMode()) {
      term.isEmpty() ? view->collapseAll() : view->expandAll();
    }
  }

  bool Controller::radioMode() const {
    return model->isRadioActive();
  }

  void Controller::selectLibrary(const QString &path) {
    const bool radio = isRadioLibraryPath(path);
    model->setRadioActive(radio);
    libsort->setEnabled(!radio);
    model->loadAsync(path);
  }

  bool Controller::emitRadioTracks(const QModelIndexList &indexes, bool append) {
    if (!radioMode()) {
      return false;
    }
    auto tracks = model->tracksAt(indexes);
    if (tracks.isEmpty()) {
      return true;
    }
    if (append) {
      emit appendTracksToCurrentPlaylist(tracks);
    } else {
      emit createNewPlaylistFromTracks(tracks, model->displayName(indexes.first()));
    }
    return true;
  }

  void Controller::on_doubleclick(const QModelIndex &index) {
    if (!index.isValid()) {
      return;
    }
    if (emitRadioTracks({index}, false)) {
      return;
    }
    auto filepath = model->filePath(index);
    QFileInfo fi(filepath);
    if (fi.exists() && fi.isFile()) {
      on_createNewPlaylist({ QDir(filepath) });
    }
  }

  bool Controller::eventFilter(QObject *obj, QEvent *event) {
    if (obj == view) {
      if (event->type() == QEvent::KeyPress && context_menu->handleKeyPress(static_cast<QKeyEvent *>(event))) {
        return true;
      }
      return QObject::eventFilter(obj, event);
    }
    if (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress) {
      QMouseEvent *me = dynamic_cast<QMouseEvent *>(event);
      if (me->button() == Qt::MiddleButton) {
        auto index = view->indexAt(me->pos());
        if (index.isValid() && !emitRadioTracks({index}, false)) {
          auto filepath = QDir(model->filePath(index));
          on_createNewPlaylist({filepath});
        }
      }
      if (me->button() == Qt::BackButton) {
        search->clear();
      }
      if (event->type() == QEvent::MouseButtonPress && me->button() == Qt::LeftButton) {
        const auto index = view->indexAt(me->pos());
        auto *selection = view->selectionModel();
        view->setDragEnabled(index.isValid() && selection != nullptr && selection->isSelected(index));
      }
    } else if (event->type() == QEvent::MouseButtonRelease) {
      QMouseEvent *me = dynamic_cast<QMouseEvent *>(event);
      if (me->button() == Qt::LeftButton) {
        view->setDragEnabled(true);
      }
    } else if (event->type() == QEvent::WindowActivate) {
      if (restore_scroll_once) {
        restore_scroll_once = false;
        view->verticalScrollBar()->setValue(local_conf.libraryViewScrollPosition());
      }
    }

    return QObject::eventFilter(obj, event);
  }

  void Controller::settingsDialog(QComboBox *libswitch) {
    DirectorySettings dlg(local_conf.libraryPaths(), modus_operandi, global_conf, local_conf);
    auto old_paths = local_conf.libraryPaths();
    if(dlg.exec() == QDialog::Accepted) {
      if (old_paths != dlg.libraryPaths()) {
        local_conf.saveLibraryPaths(dlg.libraryPaths());
        local_conf.sync();
        libswitch->clear();
        populateLibrarySwitch();
        const int real = local_conf.libraryPaths().size();
        libswitch->setCurrentIndex(real > 0 ? real - 1 : libswitch->count() - 1);
      }
      if (dlg.radioStationsEdited() && radioMode()) {
        model->loadAsync(radioLibraryPath());
      }
    }
  }

  void Controller::populateLibrarySwitch() {
    for (const auto &i : local_conf.libraryPaths()) {
      if (isRadioLibraryPath(i)) {
        continue;
      }
      libswitch->addItem(libraryPathLabel(i), i);
    }
    libswitch->addItem(Icons::get(Icons::Icon::Radio), libraryPathLabel(radioLibraryPath()), radioLibraryPath());
  }

  void Controller::editStations() {
    RadioStationsDialog dlg(global_conf.radioStations(), view);
    if (dlg.exec() == QDialog::Accepted) {
      global_conf.saveRadioStations(dlg.stations());
      global_conf.sync();
      if (radioMode()) {
        model->loadAsync(radioLibraryPath());
      }
    }
  }

  bool Controller::createPlaylistFromSelection() {
    if (view->selectionModel() == nullptr) {
      return false;
    }
    const auto selected = view->selectionModel()->selectedRows();
    if (selected.isEmpty()) {
      return false;
    }

    if (radioMode()) {
      const auto tracks = model->tracksAt(selected);
      if (tracks.isEmpty()) {
        return false;
      }
      emit createNewPlaylistFromTracks(tracks, model->displayName(selected.first()));
      return true;
    }

    QList<QDir> dirs;
    for (const auto &i : selected) {
      dirs << QDir(model->filePath(i));
    }
    on_createNewPlaylist(dirs);
    return true;
  }

  void Controller::on_createNewPlaylist(const QList<QDir> &filepaths) {
    QString libraryDir = "";
    if (local_conf.libraryPaths().size() > 0 && libswitch->currentIndex() < local_conf.libraryPaths().size()) {
      libraryDir = local_conf.libraryPaths()[libswitch->currentIndex()];
    }
    emit createNewPlaylist(filepaths, libraryDir);
  }
}
