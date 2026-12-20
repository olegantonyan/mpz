#include "fixture.h"

#include "config/global.h"
#include "config/local.h"
#include "ipc/instance.h"
#include "mainwindow.h"
#include "playback/playbackcontroller.h"
#include "playlist_ui/playlistcontroller.h"
#include "playlists_ui/playlistscontroller.h"
#include "shortcuts.h"
#include "trayicon.h"

#include <QAction>
#include <QComboBox>
#include <QDockWidget>
#include <QToolBar>
#include <QLineEdit>
#include <QListView>
#include <QStatusBar>
#include <QTableView>
#include <QToolButton>
#include <QTreeView>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  #include <QMediaDevices>
#endif

namespace {
  void addPerPlaylistOrderRows() {
    QTest::addColumn<int>("order");
    QTest::newRow("use global") << int(Playlist::Playlist::None);
    QTest::newRow("random") << int(Playlist::Playlist::Random);
    QTest::newRow("sequential") << int(Playlist::Playlist::Sequential);
    QTest::newRow("sequential (no loop)") << int(Playlist::Playlist::SequentialNoLoop);
    QTest::newRow("repeat one") << int(Playlist::Playlist::RepeatOne);
  }

}

// One window for the whole binary: Config::Global, Config::Local and ModusOperandi are single-instance guarded, and CoverArt::Covers is a
// process-wide singleton that captures the first window's ModusOperandi. The window is never close()d either -- closeEvent ends in qApp->quit().
class TestMainWindow : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();
  void buildsWithControlsAndViews();
  void followCursorClickWritesConfig();
  void stopAfterCurrentUnchecksWhenPlaybackStops();
  void stopAfterCurrentStopsAtTheTrackEnd();
  void orderComboBoxKeyboardWritesConfig();
  void perPlaylistOrderListsEveryOrder();
  void perPlaylistOrderFollowsTheSelectedPlaylist_data();
  void perPlaylistOrderFollowsTheSelectedPlaylist();
  void perPlaylistOrderActivationStoresTheOverride_data();
  void perPlaylistOrderActivationStoresTheOverride();
  void focusShortcutsReachTheThreeViews();
  void volumeShortcutsStepByFiveAndClamp();
  void controlsToolbarIsNamedAndLockable();
  void dockWidgetsExistAndStartHidden();
  void windowTitleFollowsPlayback();
  void windowTitleIsElidedForLongTracks();
  void streamBufferDefaultIsPersisted();
  void trayIconStaysOffWhenDisabled();
  void repeatOneReplaysAnOddLengthFileAndStillAllowsNext();
  void perPlaylistRepeatOneReplaysAndStillAllowsNext();
#ifdef ENABLE_GAPLESS
  void leavingRepeatOneRestoresPreloading();
  void leavingPerPlaylistRepeatOneRestoresPreloading();
#else
  void repeatOneStopsWhenOnlyCueIsPastEof();
#endif

private:
  GuiTest::ConfigDir config;
  std::unique_ptr<Config::Global> global;
  std::unique_ptr<Config::Local> local;
  std::unique_ptr<IPC::Instance> instance;
  std::unique_ptr<MainWindow> window;

  std::shared_ptr<Playlist::Playlist> createSelectedPlaylist(const QVector<Track> &tracks, const QString &name);
  void setPerPlaylistOrder(Playlist::Playlist::PlaylistRandom order);
};

std::shared_ptr<Playlist::Playlist> TestMainWindow::createSelectedPlaylist(const QVector<Track> &tracks, const QString &name) {
  auto *playlists = window->findChild<PlaylistsUi::Controller *>();
  auto *tracks_view = window->findChild<PlaylistUi::Controller *>();
  if (playlists == nullptr || tracks_view == nullptr) {
    return nullptr;
  }
  QSignalSpy loaded(playlists, &PlaylistsUi::Controller::loaded);
  playlists->on_createPlaylistFromTracks(tracks, name);
  if (!loaded.wait()) {
    return nullptr;
  }
  auto playlist = playlists->currentPlaylist();
  if (playlist != nullptr) {
    emit tracks_view->selected(playlist->tracks().first());
  }
  return playlist;
}

void TestMainWindow::setPerPlaylistOrder(Playlist::Playlist::PlaylistRandom order) {
  auto *combo = window->findChild<QComboBox *>(QStringLiteral("perPlaylistOrdercomboBox"));
  QVERIFY(combo != nullptr);
  combo->setCurrentIndex(order);
  emit combo->activated(order);
}

void TestMainWindow::initTestCase() {
  QVERIFY(config.init({config.path() + "/library"}));
  QVERIFY(QDir().mkpath(config.path() + "/library"));

  global = std::make_unique<Config::Global>();
  local = std::make_unique<Config::Local>();
  instance = std::make_unique<IPC::Instance>();
  window = std::make_unique<MainWindow>(QStringList(), instance.get(), *local, *global);
  window->show();
  QVERIFY(QTest::qWaitForWindowExposed(window.get()));
}

void TestMainWindow::cleanupTestCase() {
  window.reset();
  instance.reset();
  local.reset();
  global.reset();
}

void TestMainWindow::buildsWithControlsAndViews() {
  for (const char *name : {"playButton", "pauseButton", "stopButton", "prevButton", "nextButton"}) {
    auto *button = window->findChild<QToolButton *>(QString::fromLatin1(name));
    QVERIFY2(button != nullptr, name);
    QVERIFY2(button->isVisible(), name);
  }

  QVERIFY(window->findChild<QTreeView *>(QStringLiteral("treeView")) != nullptr);
  QVERIFY(window->findChild<QListView *>(QStringLiteral("listView")) != nullptr);
  QVERIFY(window->findChild<QTableView *>(QStringLiteral("tableView")) != nullptr);
  QVERIFY(window->findChild<QComboBox *>(QStringLiteral("comboBoxLibraries")) != nullptr);
  QVERIFY(window->findChild<QLineEdit *>(QStringLiteral("treeViewSearch")) != nullptr);
  QVERIFY(window->statusBar() != nullptr);
}

void TestMainWindow::followCursorClickWritesConfig() {
  auto *button = window->findChild<QToolButton *>(QStringLiteral("followCursorButton"));
  QVERIFY(button != nullptr);
  const bool expected = !button->isChecked();

  QTest::mouseClick(button, Qt::LeftButton);

  QCOMPARE(button->isChecked(), expected);
  QCOMPARE(global->playbackFollowCursor(), expected);
}

void TestMainWindow::stopAfterCurrentUnchecksWhenPlaybackStops() {
  auto *button = window->findChild<QToolButton *>(QStringLiteral("stopAfterCurrentButton"));
  auto *player = window->findChild<Playback::Controller *>();
  QVERIFY(button != nullptr);
  QVERIFY(!button->isChecked());

  QTest::mouseClick(button, Qt::LeftButton);
  QVERIFY(button->isChecked());

  emit player->stopped();
  QVERIFY(!button->isChecked());
}

void TestMainWindow::stopAfterCurrentStopsAtTheTrackEnd() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  if (QMediaDevices::defaultAudioOutput().isNull()) {
    QSKIP("Requires an audio output device");
  }
#endif

  constexpr quint32 rate = 44100;
  const QString path = config.path() + "/stop-after-current.wav";
  QVERIFY(GuiTest::writeSilence(path, 19846));

  auto *order = window->findChild<QComboBox *>("orderComboBox");
  auto *playlists = window->findChild<PlaylistsUi::Controller *>();
  auto *player = window->findChild<Playback::Controller *>();
  auto *button = window->findChild<QToolButton *>(QStringLiteral("stopAfterCurrentButton"));
  const Track first(path, 0, "test", "test", "first", 1, 2000, 450, 1, 0, rate);
  const Track second(QStringLiteral(AUDIO_FIXTURES_DIR "/silence.flac"), 0,
                     "test", "test", "second", 2, 2000, 200, 1, 0, rate);
  order->setCurrentText("sequential");
  auto playlist = createSelectedPlaylist({first, second}, "stop-after-current");
  QVERIFY(playlist);

  player->setVolume(0);
  QSignalSpy started(player, &Playback::Controller::started);
  QSignalSpy stopped(player, &Playback::Controller::stopped);
  button->click();
  QVERIFY(button->isChecked());
  emit playlists->doubleclicked(playlist);

  QTRY_VERIFY_WITH_TIMEOUT(stopped.count() >= 1, 5000);
  QCOMPARE(started.count(), 1);
  QCOMPARE(started.at(0).first().value<Track>().uid(), first.uid());
  QVERIFY(!button->isChecked());
  QVERIFY(player->isStopped());
}

void TestMainWindow::orderComboBoxKeyboardWritesConfig() {
  auto *combo = window->findChild<QComboBox *>(QStringLiteral("orderComboBox"));
  QVERIFY(combo != nullptr);
  combo->setCurrentIndex(0);

  QTest::keyClick(combo, Qt::Key_Down);

  QCOMPARE(combo->currentIndex(), 1);
  QCOMPARE(global->playbackOrder(), QString("random"));

  QTest::keyClick(combo, Qt::Key_End);

  QCOMPARE(combo->currentText(), QString("repeat one"));
  QCOMPARE(global->playbackOrder(), QString("repeat one"));
  combo->setCurrentIndex(0);
}

void TestMainWindow::perPlaylistOrderListsEveryOrder() {
  auto *combo = window->findChild<QComboBox *>(QStringLiteral("perPlaylistOrdercomboBox"));
  QVERIFY(combo != nullptr);
  QCOMPARE(combo->count(), 5);
  QCOMPARE(combo->itemText(Playlist::Playlist::None), QString("(use global)"));
  QCOMPARE(combo->itemText(Playlist::Playlist::Random), QString("random"));
  QCOMPARE(combo->itemText(Playlist::Playlist::Sequential), QString("sequential"));
  QCOMPARE(combo->itemText(Playlist::Playlist::SequentialNoLoop), QString("sequential (no loop)"));
  QCOMPARE(combo->itemText(Playlist::Playlist::RepeatOne), QString("repeat one"));
}

void TestMainWindow::perPlaylistOrderFollowsTheSelectedPlaylist_data() {
  addPerPlaylistOrderRows();
}

void TestMainWindow::perPlaylistOrderFollowsTheSelectedPlaylist() {
  QFETCH(int, order);
  auto *combo = window->findChild<QComboBox *>(QStringLiteral("perPlaylistOrdercomboBox"));
  QVERIFY(combo != nullptr);
  auto *playlists = window->findChild<PlaylistsUi::Controller *>();
  QVERIFY(playlists != nullptr);
  QSignalSpy created(playlists, &PlaylistsUi::Controller::loaded);
  playlists->on_createPlaylistFromTracks(GuiTest::tracks({"one", "two"}), "ordered");
  QVERIFY(created.wait());
  auto playlist = playlists->currentPlaylist();
  QVERIFY(playlist != nullptr);
  combo->setCurrentIndex(order == 0 ? 1 : 0);

  playlist->setRandom(static_cast<Playlist::Playlist::PlaylistRandom>(order));
  playlists->on_jumpTo(playlist);

  QTRY_COMPARE(combo->currentIndex(), order);
}

void TestMainWindow::perPlaylistOrderActivationStoresTheOverride_data() {
  addPerPlaylistOrderRows();
}

void TestMainWindow::perPlaylistOrderActivationStoresTheOverride() {
  QFETCH(int, order);
  auto playlist = createSelectedPlaylist(GuiTest::tracks({"one", "two"}), "activated");
  QVERIFY(playlist != nullptr);
  playlist->setRandom(order == 0 ? Playlist::Playlist::Random : Playlist::Playlist::None);

  setPerPlaylistOrder(static_cast<Playlist::Playlist::PlaylistRandom>(order));

  QCOMPARE(int(playlist->random()), order);
}

void TestMainWindow::focusShortcutsReachTheThreeViews() {
  auto *shortcuts = window->findChild<Shortcuts *>();
  QVERIFY(shortcuts != nullptr);

  emit shortcuts->focusLibrary();
  QVERIFY(window->findChild<QTreeView *>(QStringLiteral("treeView"))->hasFocus());

  emit shortcuts->focusPlaylists();
  QVERIFY(window->findChild<QListView *>(QStringLiteral("listView"))->hasFocus());

  emit shortcuts->focusPlaylist();
  QVERIFY(window->findChild<QTableView *>(QStringLiteral("tableView"))->hasFocus());

  emit shortcuts->focusFilterLibrary();
  QVERIFY(window->findChild<QLineEdit *>(QStringLiteral("treeViewSearch"))->hasFocus());
}

void TestMainWindow::volumeShortcutsStepByFiveAndClamp() {
  auto *shortcuts = window->findChild<Shortcuts *>();
  auto *player = window->findChild<Playback::Controller *>();
  QVERIFY(player != nullptr);

  player->setVolume(50);
  emit shortcuts->volumeUp();
  QCOMPARE(player->volume(), 55);

  emit shortcuts->volumeDown();
  QCOMPARE(player->volume(), 50);

  player->setVolume(98);
  emit shortcuts->volumeUp();
  QCOMPARE(player->volume(), 100);

  player->setVolume(3);
  emit shortcuts->volumeDown();
  QCOMPARE(player->volume(), 0);
}

void TestMainWindow::controlsToolbarIsNamedAndLockable() {
  // The object name is what makes saveState()/restoreState() find it again.
  auto *toolbar = window->findChild<QToolBar *>(QStringLiteral("controlsToolBar"));
  QVERIFY(toolbar != nullptr);
  QCOMPARE(toolbar->isMovable(), local->toolbarMovable());

  QAction *lock = nullptr;
  for (auto *action : window->findChildren<QAction *>()) {
    if (action->text() == "Lock toolbar") {
      lock = action;
    }
  }
  QVERIFY(lock != nullptr);
  QVERIFY(lock->isCheckable());

  lock->setChecked(false);
  QVERIFY(toolbar->isMovable());
  QVERIFY(local->toolbarMovable());

  lock->setChecked(true);
  QVERIFY(!toolbar->isMovable());
  QVERIFY(!local->toolbarMovable());
}

void TestMainWindow::dockWidgetsExistAndStartHidden() {
  auto *cover = window->findChild<QDockWidget *>(QStringLiteral("coverArtDock"));
  auto *lyrics = window->findChild<QDockWidget *>(QStringLiteral("lyricsDock"));
  QVERIFY(cover != nullptr && lyrics != nullptr);

  // Hidden on a first run; restoreState() brings them back afterwards.
  QVERIFY(cover->isHidden());
  QVERIFY(lyrics->isHidden());
  QVERIFY(!cover->toggleViewAction()->isChecked());
}

void TestMainWindow::windowTitleFollowsPlayback() {
  auto *player = window->findChild<Playback::Controller *>();
  const QString idle = qApp->applicationDisplayName();
  QCOMPARE(window->windowTitle(), idle);

  const Track track = GuiTest::track("song");
  emit player->started(track);
  QCOMPARE(window->windowTitle(), "[" + track.shortText() + "] " + idle);

  emit player->stopped();
  QCOMPARE(window->windowTitle(), idle);
}

void TestMainWindow::windowTitleIsElidedForLongTracks() {
  auto *player = window->findChild<Playback::Controller *>();
  const int status_bar_width = window->statusBar()->minimumSizeHint().width();

  emit player->started(GuiTest::track(QString("title").repeated(40), "album", QString("artist").repeated(40)));

  QVERIFY(window->windowTitle().size() < 128);
  QVERIFY(window->windowTitle().endsWith(QString(QChar(0x2026)) + "] " + qApp->applicationDisplayName()));
  QCOMPARE(window->statusBar()->minimumSizeHint().width(), status_bar_width);
}

void TestMainWindow::streamBufferDefaultIsPersisted() {
  QCOMPARE(global->streamBufferSize(), 262144);
}

void TestMainWindow::trayIconStaysOffWhenDisabled() {
  QVERIFY(!global->trayIconEnabled());
  QVERIFY(window->findChild<TrayIcon *>() == nullptr);
}

void TestMainWindow::repeatOneReplaysAnOddLengthFileAndStillAllowsNext() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  if (QMediaDevices::defaultAudioOutput().isNull()) {
    QSKIP("Requires an audio output device");
  }
#endif

  // At 44.1 kHz, 19846 frames do not round-trip through whole microseconds.
  constexpr quint32 rate = 44100;
  const QString path = config.path() + "/repeat.wav";
  QVERIFY(GuiTest::writeSilence(path, 19846));

  auto *combo = window->findChild<QComboBox *>("orderComboBox");
  auto *playlists = window->findChild<PlaylistsUi::Controller *>();
  auto *player = window->findChild<Playback::Controller *>();
  const Track first(path, 0, "test", "test", "first", 1, 2000, 450, 1, 0, rate);
  const Track second(QStringLiteral(AUDIO_FIXTURES_DIR "/silence.flac"), 0,
                     "test", "test", "second", 2, 2000, 200, 1, 0, rate);
  QSignalSpy loaded(playlists, &PlaylistsUi::Controller::loaded);
  playlists->on_createPlaylistFromTracks({first, second}, "repeat-one");
  QVERIFY(loaded.wait());
  auto playlist = playlists->currentPlaylist();
  QVERIFY(playlist);

  combo->setCurrentText("repeat one");
  player->setVolume(0);
  QSignalSpy started(player, &Playback::Controller::started);
  emit playlists->doubleclicked(playlist);

  QTRY_VERIFY_WITH_TIMEOUT(started.count() >= 2, 5000);
  QCOMPARE(started.at(0).first().value<Track>().uid(), first.uid());
  QCOMPARE(started.at(1).first().value<Track>().uid(), first.uid());
  player->controls().next->click();
  QCOMPARE(player->currentTrack().uid(), second.uid());
  player->stop();
}

void TestMainWindow::perPlaylistRepeatOneReplaysAndStillAllowsNext() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  if (QMediaDevices::defaultAudioOutput().isNull()) {
    QSKIP("Requires an audio output device");
  }
#endif

  constexpr quint32 rate = 44100;
  const QString path = config.path() + "/per-playlist-repeat.wav";
  QVERIFY(GuiTest::writeSilence(path, 19846));

  auto *order = window->findChild<QComboBox *>("orderComboBox");
  auto *playlists = window->findChild<PlaylistsUi::Controller *>();
  auto *player = window->findChild<Playback::Controller *>();
  const Track first(path, 0, "test", "test", "first", 1, 2000, 450, 1, 0, rate);
  const Track second(QStringLiteral(AUDIO_FIXTURES_DIR "/silence.flac"), 0,
                     "test", "test", "second", 2, 2000, 200, 1, 0, rate);
  order->setCurrentText("sequential");
  auto playlist = createSelectedPlaylist({first, second}, "per-playlist-repeat-one");
  QVERIFY(playlist);
  setPerPlaylistOrder(Playlist::Playlist::RepeatOne);
  QCOMPARE(playlist->random(), Playlist::Playlist::RepeatOne);

  player->setVolume(0);
  QSignalSpy started(player, &Playback::Controller::started);
  emit playlists->doubleclicked(playlist);

  QTRY_VERIFY_WITH_TIMEOUT(started.count() >= 2, 5000);
  QCOMPARE(started.at(0).first().value<Track>().uid(), first.uid());
  QCOMPARE(started.at(1).first().value<Track>().uid(), first.uid());
  player->controls().next->click();
  QCOMPARE(player->currentTrack().uid(), second.uid());
  player->stop();
}

#ifdef ENABLE_GAPLESS
void TestMainWindow::leavingRepeatOneRestoresPreloading() {
  if (QMediaDevices::defaultAudioOutput().isNull()) {
    QSKIP("Requires an audio output device");
  }

  const QString path = config.path() + "/preload.wav";
  QVERIFY(GuiTest::writeSilence(path, 2 * 44100));
  Track first(path, 0);
  first.setCue();
  first.setDuration(1000);
  Track second(path, 1000);
  second.setCue();
  second.setDuration(1000);
  auto *order = window->findChild<QComboBox *>("orderComboBox");
  auto *playlists = window->findChild<PlaylistsUi::Controller *>();
  auto *player = window->findChild<Playback::Controller *>();
  QSignalSpy loaded(playlists, &PlaylistsUi::Controller::loaded);
  playlists->on_createPlaylistFromTracks({first, second}, "preload");
  QVERIFY(loaded.wait());
  order->setCurrentText("repeat one");
  player->setVolume(0);
  QSignalSpy near_end(player, &Playback::Controller::aboutToFinish);
  QSignalSpy next(player, &Playback::Controller::nextRequested);
  QSignalSpy finished(player, &Playback::Controller::trackFinished);
  emit playlists->doubleclicked(playlists->currentPlaylist());
  QTRY_COMPARE_WITH_TIMEOUT(near_end.count(), 1, 5000);
  player->controls().pause->click();
  order->setCurrentText("sequential");
  player->controls().play->click();

  // A prepared boundary advances directly. An unprepared EOF emits trackFinished.
  QTRY_VERIFY_WITH_TIMEOUT(!next.isEmpty() || !finished.isEmpty(), 3000);
  QVERIFY(finished.isEmpty());
  QCOMPARE(next.count(), 1);
  QCOMPARE(player->currentTrack().uid(), second.uid());
  player->stop();
}

void TestMainWindow::leavingPerPlaylistRepeatOneRestoresPreloading() {
  if (QMediaDevices::defaultAudioOutput().isNull()) {
    QSKIP("Requires an audio output device");
  }

  const QString path = config.path() + "/per-playlist-preload.wav";
  QVERIFY(GuiTest::writeSilence(path, 2 * 44100));
  Track first(path, 0);
  first.setCue();
  first.setDuration(1000);
  Track second(path, 1000);
  second.setCue();
  second.setDuration(1000);
  auto *order = window->findChild<QComboBox *>("orderComboBox");
  auto *playlists = window->findChild<PlaylistsUi::Controller *>();
  auto *player = window->findChild<Playback::Controller *>();
  order->setCurrentText("sequential");
  auto playlist = createSelectedPlaylist({first, second}, "per-playlist-preload");
  QVERIFY(playlist);
  setPerPlaylistOrder(Playlist::Playlist::RepeatOne);
  player->setVolume(0);
  QSignalSpy near_end(player, &Playback::Controller::aboutToFinish);
  QSignalSpy next(player, &Playback::Controller::nextRequested);
  QSignalSpy finished(player, &Playback::Controller::trackFinished);
  emit playlists->doubleclicked(playlist);
  QTRY_COMPARE_WITH_TIMEOUT(near_end.count(), 1, 5000);
  player->controls().pause->click();
  setPerPlaylistOrder(Playlist::Playlist::None);
  player->controls().play->click();

  QTRY_VERIFY_WITH_TIMEOUT(!next.isEmpty() || !finished.isEmpty(), 3000);
  QVERIFY(finished.isEmpty());
  QCOMPARE(next.count(), 1);
  QCOMPARE(player->currentTrack().uid(), second.uid());
  player->stop();
}
#else
void TestMainWindow::repeatOneStopsWhenOnlyCueIsPastEof() {
  const QString path = config.path() + "/invalid-cue.wav";
  QVERIFY(GuiTest::writeSilence(path, 44100));
  Track track(path, 2000);
  track.setCue();
  track.setDuration(500);

  auto *playlists = window->findChild<PlaylistsUi::Controller *>();
  auto *player = window->findChild<Playback::Controller *>();
  QSignalSpy loaded(playlists, &PlaylistsUi::Controller::loaded);
  playlists->on_createPlaylistFromTracks({track}, "invalid-cue");
  QVERIFY(loaded.wait());
  window->findChild<QComboBox *>("orderComboBox")->setCurrentText("repeat one");
  player->setVolume(0);
  QSignalSpy started(player, &Playback::Controller::started);
  QSignalSpy stopped(player, &Playback::Controller::stopped);
  emit playlists->doubleclicked(playlists->currentPlaylist());
  QTRY_VERIFY_WITH_TIMEOUT(!stopped.isEmpty() || started.count() > 1, 5000);
  QCOMPARE(started.count(), 1);
  QCOMPARE(stopped.count(), 1);
}
#endif

MPZ_GUI_TEST_MAIN(TestMainWindow)
#include "tst_mainwindow.moc"
