#include "fixture.h"

#include "directory_ui/directorycontroller.h"
#include "directory_ui/directorysettings.h"
#include "directory_ui/radiolibrary.h"
#include "modusoperandi.h"
#include "slidingbanner.h"

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>

#include <functional>

// Adding a folder is not reachable here: it opens QFileDialog, so the "add" path is covered by seeding library_paths and asserting the UI picks it up.
class TestLibrary : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void init();
  void cleanup();
  void seededLibraryPopulatesTheComboAndTree();
  void radioIsAlwaysTheLastComboEntry();
  void switchingLibraryPersistsTheSelection();
  void switchingToRadioActivatesTheRadioTree();
  void filteringHidesTopLevelMisses();
  void selectionCreatesAPlaylistWithTheLibraryRoot();
  void emptySelectionCreatesNothing();
  void settingsRemoveDropsTheSelectedPath();
  void settingsRefusesToRemoveRadio();
  void settingsMoveButtonsReorderAndBound();
  void permanentDeleteKeysAskThenDelete();
  void cancellingThePermanentDeleteKeepsTheFolder();
  void deleteKeyHonorsThePermanentSetting();
  void renameKeyRenamesTheSelection();

private:
  GuiTest::ConfigDir config;
  SlidingBanner banner;
  QTreeView view;
  QLineEdit search;
  QComboBox libswitch;
  QToolButton libcfg;
  QToolButton libsort;
  std::unique_ptr<Config::Global> global;
  std::unique_ptr<Config::Local> local;
  std::unique_ptr<ModusOperandi> modus;
  std::unique_ptr<DirectoryUi::Controller> library;
  QString rock, jazz;
  QTimer dialog_answerer;
  int dialogs_answered = 0;

  void build();
  // QFileSystemModel populates on its own thread, so rows arrive after the load signal.
  void awaitRows(int expected);
  QModelIndex childNamed(const QString &name) const;
  void selectNewFolder(const QString &name);
  void pressDelete(bool permanent);
  void answerModal(const std::function<void(QDialog *)> &answer);
  void answerConfirmation(QMessageBox::ButtonRole role);
  void answerRename(const QString &name);
};

void TestLibrary::initTestCase() {
  rock = config.path() + "/rock";
  jazz = config.path() + "/jazz";
  QVERIFY(config.init({rock, jazz}));
  QVERIFY(GuiTest::copyAudioFixtures(rock + "/album"));
  QVERIFY(QDir().mkpath(rock + "/live"));
  QVERIFY(QDir().mkpath(jazz));
}

void TestLibrary::init() {
  build();
}

void TestLibrary::cleanup() {
  dialog_answerer.stop();
  dialog_answerer.disconnect();
  dialogs_answered = 0;
  QDir(rock + "/doomed").removeRecursively();
  QDir(rock + "/renamed").removeRecursively();
  if (global) {
    global->saveLibraryDeletePermanently(false);
  }
  library.reset();
  modus.reset();
  local.reset();
  global.reset();
  libswitch.clear();
  // Tests that switch libraries persist current_library; start every test on rock.
  QFile::remove(config.path() + "/local.yml");
  QVERIFY(config.init({rock, jazz}));
}

void TestLibrary::build() {
  // Config::Global, Config::Local and ModusOperandi are single-instance guarded.
  library.reset();
  modus.reset();
  local.reset();
  global.reset();
  libswitch.clear();

  global = std::make_unique<Config::Global>();
  local = std::make_unique<Config::Local>();
  modus = std::make_unique<ModusOperandi>(*local, &banner);
  library = std::make_unique<DirectoryUi::Controller>(&view, &search, &libswitch, &libcfg, &libsort,
                                                      *local, *global, *modus);
  QTRY_VERIFY(view.model() != nullptr);
}

void TestLibrary::awaitRows(int expected) {
  QTRY_COMPARE(view.model()->rowCount(view.rootIndex()), expected);
}

QModelIndex TestLibrary::childNamed(const QString &name) const {
  const QModelIndex root = view.rootIndex();
  for (int i = 0; i < view.model()->rowCount(root); i++) {
    const QModelIndex idx = view.model()->index(i, 0, root);
    if (idx.data().toString() == name) {
      return idx;
    }
  }
  return QModelIndex();
}

void TestLibrary::selectNewFolder(const QString &name) {
  QVERIFY(QDir().mkpath(rock + "/" + name + "/inner"));
  awaitRows(3);
  view.selectionModel()->select(childNamed(name), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
}

void TestLibrary::pressDelete(bool permanent) {
#ifdef Q_OS_MACOS
  QTest::keyClick(&view, Qt::Key_Backspace, permanent ? Qt::KeyboardModifiers(Qt::ControlModifier | Qt::AltModifier) : Qt::KeyboardModifiers(Qt::ControlModifier));
#else
  QTest::keyClick(&view, Qt::Key_Delete, permanent ? Qt::ShiftModifier : Qt::NoModifier);
#endif
}

void TestLibrary::answerModal(const std::function<void(QDialog *)> &answer) {
  dialog_answerer.disconnect();
  connect(&dialog_answerer, &QTimer::timeout, this, [this, answer]() {
    if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
      dialog_answerer.stop();
      dialogs_answered++;
      answer(dialog);
    }
  });
  dialog_answerer.start(10);
}

void TestLibrary::answerConfirmation(QMessageBox::ButtonRole role) {
  answerModal([role](QDialog *dialog) {
    if (auto *box = qobject_cast<QMessageBox *>(dialog)) {
      for (auto *button : box->buttons()) {
        if (box->buttonRole(button) == role) {
          button->click();
          return;
        }
      }
    }
    dialog->reject();
  });
}

void TestLibrary::answerRename(const QString &name) {
  answerModal([name](QDialog *dialog) {
    if (auto *input = qobject_cast<QInputDialog *>(dialog)) {
      input->setTextValue(name);
      input->accept();
      return;
    }
    dialog->reject();
  });
}

void TestLibrary::seededLibraryPopulatesTheComboAndTree() {
  QCOMPARE(libswitch.itemData(0).toString(), rock);
  QCOMPARE(libswitch.itemData(1).toString(), jazz);
  QCOMPARE(libswitch.currentIndex(), 0);

  awaitRows(2);
  QVERIFY(childNamed("album").isValid());
  QVERIFY(childNamed("live").isValid());
}

void TestLibrary::radioIsAlwaysTheLastComboEntry() {
  QCOMPARE(libswitch.count(), 3);
  QCOMPARE(libswitch.itemData(2).toString(), DirectoryUi::radioLibraryPath());
}

void TestLibrary::switchingLibraryPersistsTheSelection() {
  libswitch.setCurrentIndex(1);

  QCOMPARE(local->currentLibraryPath(), 1);
  awaitRows(0);

  build();
  QCOMPARE(libswitch.currentIndex(), 1);
}

void TestLibrary::switchingToRadioActivatesTheRadioTree() {
  libswitch.setCurrentIndex(2);

  QCOMPARE(local->currentLibraryPath(), 2);
  QCOMPARE(modus->get(), ModusOperandi::MODUS_LOCALFS);
  QVERIFY(!libsort.isEnabled());
  QTRY_VERIFY(view.model()->rowCount(view.rootIndex()) > 0);
}

void TestLibrary::filteringHidesTopLevelMisses() {
  awaitRows(2);

  search.setText("alb");
  awaitRows(1);
  QVERIFY(childNamed("album").isValid());

  search.clear();
  awaitRows(2);
}

void TestLibrary::selectionCreatesAPlaylistWithTheLibraryRoot() {
  awaitRows(2);
  QSignalSpy spy(library.get(), &DirectoryUi::Controller::createNewPlaylist);
  view.selectionModel()->select(childNamed("album"),
                                QItemSelectionModel::Select | QItemSelectionModel::Rows);

  QVERIFY(library->createPlaylistFromSelection());

  QCOMPARE(spy.count(), 1);
  const auto dirs = spy.first().first().value<QList<QDir>>();
  QCOMPARE(dirs.size(), 1);
  QCOMPARE(dirs.first().absolutePath(), QDir(rock + "/album").absolutePath());
  QCOMPARE(spy.first().at(1).toString(), rock);
}

void TestLibrary::emptySelectionCreatesNothing() {
  QSignalSpy spy(library.get(), &DirectoryUi::Controller::createNewPlaylist);

  QVERIFY(!library->createPlaylistFromSelection());

  QCOMPARE(spy.count(), 0);
}

void TestLibrary::settingsRemoveDropsTheSelectedPath() {
  DirectorySettings dlg({rock, jazz}, *modus, *global, *local);
  auto *list = dlg.findChild<QListView *>(QStringLiteral("listView"));
  auto *remove = dlg.findChild<QPushButton *>(QStringLiteral("pushButtonRemove"));
  QVERIFY(list != nullptr && remove != nullptr);

  list->setCurrentIndex(list->model()->index(0, 0));
  QVERIFY(remove->isEnabled());
  remove->click();

  QCOMPARE(dlg.libraryPaths(), QStringList({jazz}));
}

void TestLibrary::settingsRefusesToRemoveRadio() {
  DirectorySettings dlg({rock, DirectoryUi::radioLibraryPath()}, *modus, *global, *local);
  auto *list = dlg.findChild<QListView *>(QStringLiteral("listView"));
  auto *remove = dlg.findChild<QPushButton *>(QStringLiteral("pushButtonRemove"));

  list->setCurrentIndex(list->model()->index(1, 0));

  QVERIFY(!remove->isEnabled());
  remove->click();
  QCOMPARE(dlg.libraryPaths().size(), 2);
}

void TestLibrary::settingsMoveButtonsReorderAndBound() {
  DirectorySettings dlg({rock, jazz}, *modus, *global, *local);
  auto *list = dlg.findChild<QListView *>(QStringLiteral("listView"));
  auto *up = dlg.findChild<QPushButton *>(QStringLiteral("pushButtonUp"));
  auto *down = dlg.findChild<QPushButton *>(QStringLiteral("pushButtonDown"));

  list->setCurrentIndex(list->model()->index(0, 0));
  QVERIFY(!up->isEnabled());
  QVERIFY(down->isEnabled());

  down->click();
  QCOMPARE(dlg.libraryPaths(), QStringList({jazz, rock}));
  QVERIFY(up->isEnabled());
  QVERIFY(!down->isEnabled());

  up->click();
  QCOMPARE(dlg.libraryPaths(), QStringList({rock, jazz}));
}

void TestLibrary::permanentDeleteKeysAskThenDelete() {
  selectNewFolder("doomed");
  answerConfirmation(QMessageBox::DestructiveRole);

  pressDelete(true);

  QVERIFY(!QFileInfo::exists(rock + "/doomed"));
  awaitRows(2);
}

void TestLibrary::cancellingThePermanentDeleteKeepsTheFolder() {
  selectNewFolder("doomed");
  answerConfirmation(QMessageBox::RejectRole);

  pressDelete(true);

  QCOMPARE(dialogs_answered, 1);
  QVERIFY(QFileInfo::exists(rock + "/doomed/inner"));
}

void TestLibrary::deleteKeyHonorsThePermanentSetting() {
  global->saveLibraryDeletePermanently(true);
  selectNewFolder("doomed");
  answerConfirmation(QMessageBox::DestructiveRole);

  pressDelete(false);

  QVERIFY(!QFileInfo::exists(rock + "/doomed"));
}

void TestLibrary::renameKeyRenamesTheSelection() {
  selectNewFolder("doomed");
  answerRename("renamed");

  QTest::keyClick(&view, Qt::Key_F2);

  QVERIFY(QFileInfo::exists(rock + "/renamed/inner"));
  QVERIFY(!QFileInfo::exists(rock + "/doomed"));
  QTRY_VERIFY(childNamed("renamed").isValid());
}

MPZ_GUI_TEST_MAIN(TestLibrary)
#include "tst_library.moc"
