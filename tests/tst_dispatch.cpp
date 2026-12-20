#include <QtTest>
#include <QLineEdit>
#include <QListView>
#include <QTemporaryDir>

#include "backgroundtasks.h"
#include "config/global.h"
#include "config/local.h"
#include "modusoperandi.h"
#include "orderprecedence.h"
#include "playback/dispatch.h"
#include "playlists_ui/playlistscontroller.h"
#include "slidingbanner.h"

namespace {
  Track mk(const QString &title) {
    return Track("/music/" + title + ".mp3", 0, "artist", "album", title, 1, 2000, 1000, 2, 320, 44100);
  }

  QString playedTitle(const QSignalSpy &spy, int at = 0) {
    return spy.at(at).first().value<Track>().title();
  }
}

class TestDispatch : public QObject {
  Q_OBJECT
private slots:
  void initTestCase();
  void cleanupTestCase();
  void init();
  void startRequested_playsTheSelectedTrack();
  void startRequested_fallsBackToTheCurrentPlaylist();
  void startRequested_emitsNoTrackToStartWhenEmpty();
  void next_walksSequentiallyAndWrapsAround();
  void next_stopsAtTheEndInNoLoopMode();
  void next_honoursThePerPlaylistNoLoopOverride();
  void next_stopsWhenNothingIsPlaying();
  void prev_wrapsToTheLastTrack();
  void randomMode_isEnabledByThePlaylistOverride();
  void aboutToFinish_prearmsTheNextTrack();
  void aboutToFinish_clearsWhenNoLoopEnds();
  void repeatOne_replaysOnlyOnNaturalEnd();
  void repeatOne_preservesTheCursorUntilNext();
  void repeatOne_disablingPreparesAMissedBoundary();
  void noProgress_stopsAfterOneUnsuccessfulPass();
  void playlistContentChanged_dropsAStalePreparedPick();
  void playlistContentChanged_stopsWhenThePlayingTrackIsGone();
  void followCursor_jumpsToTheSelectionOnce();
  void stopAfterCurrent_stopsOnNaturalEnd();
  void stopAfterCurrent_beatsRepeatOne();
  void stopAfterCurrent_skipsPreparingTheNextTrack();
  void stopAfterCurrent_armingClearsAPreparedPick();
  void stopAfterCurrent_disarmingRearmsTheBoundary();
  void stopAfterCurrent_resetsWhenPlaybackStops();
  void stopAfterCurrent_manualNextStillPlays();
  void precedence_resolvesTheEffectiveOrder_data();
  void precedence_resolvesTheEffectiveOrder();
  void precedence_nextFromTheLastTrack_data();
  void precedence_nextFromTheLastTrack();
  void precedence_trackEndOnTheLastTrack_data();
  void precedence_trackEndOnTheLastTrack();
  void repeatOne_followsThePlayingPlaylistOverride();
  void repeatOne_playingPlaylistOverrideBeatsGlobal();
  void repeatOne_ignoresTheSelectedPlaylistOverride();
  void noLoop_followsTheSelectedPlaylistOverride();
  void noLoop_selectedPlaylistOverrideBeatsGlobal();

private:
  QTemporaryDir dir;
  SlidingBanner banner;
  QListView view;
  QLineEdit search;
  std::unique_ptr<Config::Global> global;
  std::unique_ptr<Config::Local> local;
  std::unique_ptr<ModusOperandi> modus;
  std::unique_ptr<BackgroundTasks> tasks;
  std::unique_ptr<PlaylistsUi::Controller> playlists;
  std::unique_ptr<Playback::Dispatch> dispatch;
  std::shared_ptr<Playlist::Playlist> playlist;

  void loadPlaylist(const QStringList &titles);
  std::shared_ptr<Playlist::Playlist> createPlaylist(const QStringList &titles, const QString &name);
  void loadPrecedenceRow(const QStringList &titles);
  void startWith(int index);
};

void TestDispatch::initTestCase() {
  QVERIFY(dir.isValid());
  qputenv("MPZ_CONFIG_DIR_OVERRIDE", dir.path().toUtf8());
}

void TestDispatch::cleanupTestCase() {
  qunsetenv("MPZ_CONFIG_DIR_OVERRIDE");
}

void TestDispatch::init() {
  dispatch.reset();
  playlists.reset();
  tasks.reset();
  modus.reset();
  local.reset();
  global.reset();
  QFile::remove(dir.filePath("local.yml"));
  QFile::remove(dir.filePath("global.yml"));

  global = std::make_unique<Config::Global>();
  local = std::make_unique<Config::Local>();
  modus = std::make_unique<ModusOperandi>(*local, &banner);
  tasks = std::make_unique<BackgroundTasks>();
  playlists = std::make_unique<PlaylistsUi::Controller>(&view, &search, *local, tasks.get(), *modus);
  QSignalSpy loaded(playlists.get(), &PlaylistsUi::Controller::asyncLoadFinished);
  QVERIFY(loaded.wait());

  dispatch = std::make_unique<Playback::Dispatch>(*global, playlists.get());
}

void TestDispatch::loadPlaylist(const QStringList &titles) {
  playlist = createPlaylist(titles, "test");
  QVERIFY(playlist != nullptr);
}

std::shared_ptr<Playlist::Playlist> TestDispatch::createPlaylist(const QStringList &titles, const QString &name) {
  QVector<Track> tracks;
  for (const auto &t : titles) {
    tracks << mk(t);
  }
  QSignalSpy created(playlists.get(), &PlaylistsUi::Controller::loaded);
  playlists->on_createPlaylistFromTracks(tracks, name);
  if (!created.wait()) {
    return nullptr;
  }
  return playlists->currentPlaylist();
}

void TestDispatch::loadPrecedenceRow(const QStringList &titles) {
  QFETCH(QString, global_order);
  QFETCH(int, playlist_order);
  global->savePlaybackOrder(global_order);
  loadPlaylist(titles);
  playlist->setRandom(static_cast<Playlist::Playlist::PlaylistRandom>(playlist_order));
}

void TestDispatch::startWith(int index) {
  const Track &t = playlist->tracks().at(index);
  dispatch->state().setSelected(t.uid());
  dispatch->on_started(t);
}

void TestDispatch::startRequested_playsTheSelectedTrack() {
  loadPlaylist({"one", "two", "three"});
  dispatch->state().setSelected(playlist->tracks().at(1).uid());
  QSignalSpy spy(dispatch.get(), &Playback::Dispatch::play);

  dispatch->on_startRequested();

  QCOMPARE(spy.count(), 1);
  QCOMPARE(playedTitle(spy), QString("two"));
}

void TestDispatch::startRequested_fallsBackToTheCurrentPlaylist() {
  loadPlaylist({"one", "two"});
  QSignalSpy spy(dispatch.get(), &Playback::Dispatch::play);

  dispatch->on_startRequested();

  QCOMPARE(spy.count(), 1);
  QCOMPARE(playedTitle(spy), QString("one"));
}

void TestDispatch::startRequested_emitsNoTrackToStartWhenEmpty() {
  QSignalSpy spy(dispatch.get(), &Playback::Dispatch::noTrackToStart);

  dispatch->on_startRequested();

  QCOMPARE(spy.count(), 1);
}

void TestDispatch::next_walksSequentiallyAndWrapsAround() {
  loadPlaylist({"one", "two", "three"});
  startWith(0);
  QSignalSpy spy(dispatch.get(), &Playback::Dispatch::play);

  dispatch->on_nextRequested();
  QCOMPARE(playedTitle(spy), QString("two"));

  dispatch->on_started(playlist->tracks().at(2));
  dispatch->on_nextRequested();
  QCOMPARE(playedTitle(spy, 1), QString("one"));
}

void TestDispatch::next_stopsAtTheEndInNoLoopMode() {
  global->savePlaybackOrder("sequential (no loop)");
  loadPlaylist({"one", "two"});
  startWith(1);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_nextRequested();

  QCOMPARE(played.count(), 0);
  QCOMPARE(stopped.count(), 1);
}

void TestDispatch::next_honoursThePerPlaylistNoLoopOverride() {
  loadPlaylist({"one", "two"});
  playlist->setRandom(Playlist::Playlist::SequentialNoLoop);
  startWith(1);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_nextRequested();

  QCOMPARE(stopped.count(), 1);
}

void TestDispatch::next_stopsWhenNothingIsPlaying() {
  loadPlaylist({"one"});
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_nextRequested();

  QCOMPARE(stopped.count(), 1);
}

void TestDispatch::prev_wrapsToTheLastTrack() {
  loadPlaylist({"one", "two", "three"});
  startWith(0);
  QSignalSpy spy(dispatch.get(), &Playback::Dispatch::play);

  dispatch->on_prevRequested();

  QCOMPARE(playedTitle(spy), QString("three"));
}

void TestDispatch::randomMode_isEnabledByThePlaylistOverride() {
  loadPlaylist({"one", "two", "three", "four"});
  playlist->setRandom(Playlist::Playlist::Random);
  startWith(0);
  QSignalSpy spy(dispatch.get(), &Playback::Dispatch::play);

  dispatch->on_nextRequested();

  QCOMPARE(spy.count(), 1);
  // Random never repeats the current track when the playlist has more than one.
  QVERIFY(playedTitle(spy) != QString("one"));
}

void TestDispatch::aboutToFinish_prearmsTheNextTrack() {
  loadPlaylist({"one", "two", "three"});
  startWith(0);
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);

  dispatch->on_aboutToFinish();
  QCOMPARE(prepared.count(), 1);
  QCOMPARE(prepared.first().first().value<Track>().title(), QString("two"));

  dispatch->on_nextRequested();
  QCOMPARE(playedTitle(played), QString("two"));
}

void TestDispatch::aboutToFinish_clearsWhenNoLoopEnds() {
  global->savePlaybackOrder("sequential (no loop)");
  loadPlaylist({"one", "two"});
  startWith(1);
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);

  dispatch->on_aboutToFinish();

  QCOMPARE(prepared.count(), 1);
  QVERIFY(!prepared.first().first().value<Track>().isValid());
}

void TestDispatch::repeatOne_replaysOnlyOnNaturalEnd() {
  loadPlaylist({"one", "two", "three"});
  startWith(0);
  dispatch->on_aboutToFinish();
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);

  global->savePlaybackOrder("repeat one");
  dispatch->on_repeatOneEnabled();
  QCOMPARE(prepared.count(), 1);
  QCOMPARE(prepared.first().first().value<Track>().uid(), quint64(0));

  dispatch->on_aboutToFinish();
  QCOMPARE(prepared.count(), 1);
  dispatch->on_trackFinished();
  QCOMPARE(played.count(), 1);
  QCOMPARE(playedTitle(played), QString("one"));

  dispatch->on_nextRequested();
  QCOMPARE(played.count(), 2);
  QCOMPARE(playedTitle(played, 1), QString("two"));
  dispatch->on_started(playlist->tracks().at(1));

  global->savePlaybackOrder("sequential");
  dispatch->on_trackFinished();
  QCOMPARE(played.count(), 3);
  QCOMPARE(playedTitle(played, 2), QString("three"));
}

void TestDispatch::repeatOne_preservesTheCursorUntilNext() {
  global->savePlaybackFollowCursor(true);
  global->savePlaybackOrder("repeat one");
  loadPlaylist({"one", "two", "three"});
  startWith(0);
  dispatch->state().setSelected(playlist->tracks().at(2).uid());
  dispatch->state().resetFolowedCursor();
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);

  for (int i = 0; i < 2; ++i) {
    dispatch->on_trackFinished();
    QCOMPARE(played.count(), i + 1);
    QCOMPARE(playedTitle(played, i), QString("one"));
    dispatch->on_started(playlist->tracks().first());
  }
  dispatch->on_nextRequested();
  QCOMPARE(played.count(), 3);
  QCOMPARE(playedTitle(played, 2), QString("three"));
  dispatch->on_started(playlist->tracks().at(2));
  QVERIFY(dispatch->state().followedCursor());
}

void TestDispatch::repeatOne_disablingPreparesAMissedBoundary() {
  global->savePlaybackOrder("repeat one");
  loadPlaylist({"one", "two", "three"});
  startWith(0);
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);

  // Before aboutToFinish there is nothing to restore.
  global->savePlaybackOrder("sequential");
  dispatch->on_repeatOneDisabled();
  QCOMPARE(prepared.count(), 0);
  global->savePlaybackOrder("repeat one");

  // A replay starts a new pass, so the engine will ask again.
  dispatch->on_aboutToFinish();
  dispatch->on_trackFinished();
  QCOMPARE(played.count(), 1);
  dispatch->on_started(playlist->tracks().first());
  global->savePlaybackOrder("sequential");
  dispatch->on_repeatOneDisabled();
  QCOMPARE(prepared.count(), 0);
  global->savePlaybackOrder("repeat one");

  // Resuming after a pause keeps the missed request.
  dispatch->on_aboutToFinish();
  QCOMPARE(prepared.count(), 0);
  dispatch->on_started(playlist->tracks().first());
  global->savePlaybackOrder("sequential");
  dispatch->on_repeatOneDisabled();
  QCOMPARE(prepared.count(), 1);
  QCOMPARE(prepared.first().first().value<Track>().title(), QString("two"));

  dispatch->on_nextRequested();
  QCOMPARE(played.count(), 2);
  QCOMPARE(playedTitle(played, 1), QString("two"));
}

void TestDispatch::noProgress_stopsAfterOneUnsuccessfulPass() {
  global->savePlaybackOrder("repeat one");
  loadPlaylist({"one", "two"});
  startWith(0);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_nextRequested(true);
  QCOMPARE(played.count(), 1);
  QCOMPARE(playedTitle(played), QString("two"));
  dispatch->on_started(playlist->tracks().at(1));
  dispatch->on_nextRequested(true);
  QCOMPARE(stopped.count(), 1);
  QCOMPARE(played.count(), 1);

  dispatch->on_stopped();
  playlist->removeTrack(1);
  startWith(0);
  dispatch->on_nextRequested(true);
  QCOMPARE(stopped.count(), 2);
  QCOMPARE(played.count(), 1);
}

void TestDispatch::playlistContentChanged_dropsAStalePreparedPick() {
  loadPlaylist({"one", "two", "three"});
  startWith(0);
  dispatch->on_aboutToFinish();

  playlist->removeTrack(1);
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);

  dispatch->on_playlistContentChanged();

  // Cleared, then re-armed with a pick that still exists.
  QCOMPARE(prepared.count(), 2);
  QVERIFY(!prepared.at(0).first().value<Track>().isValid());
  QCOMPARE(prepared.at(1).first().value<Track>().title(), QString("three"));
}

void TestDispatch::playlistContentChanged_stopsWhenThePlayingTrackIsGone() {
  global->savePlaybackOrder("sequential");
  loadPlaylist({"one", "two"});
  startWith(0);
  global->saveStopWhenTrackRemoved(true);
  playlist->removeTrack(0);

  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);
  QSignalSpy unloaded(dispatch.get(), &Playback::Dispatch::unloadPlaylistView);

  dispatch->on_playlistContentChanged();

  QCOMPARE(stopped.count(), 1);
  QCOMPARE(unloaded.count(), 1);
}

void TestDispatch::followCursor_jumpsToTheSelectionOnce() {
  global->savePlaybackFollowCursor(true);
  loadPlaylist({"one", "two", "three"});
  startWith(0);
  dispatch->state().setSelected(playlist->tracks().at(2).uid());
  dispatch->state().resetFolowedCursor();
  QSignalSpy spy(dispatch.get(), &Playback::Dispatch::play);

  dispatch->on_nextRequested();

  QCOMPARE(playedTitle(spy), QString("three"));
}

void TestDispatch::precedence_resolvesTheEffectiveOrder_data() {
  OrderPrecedence::addRows();
}

void TestDispatch::precedence_resolvesTheEffectiveOrder() {
  QFETCH(QString, global_order);
  QFETCH(QString, effective);
  loadPrecedenceRow({"one", "two"});
  startWith(0);

  QCOMPARE(dispatch->playbackOrder(playlist), effective);
  QCOMPARE(dispatch->playbackOrder(nullptr), global_order);
  QCOMPARE(dispatch->repeatOne(), effective == "repeat one");
}

void TestDispatch::precedence_nextFromTheLastTrack_data() {
  OrderPrecedence::addRows();
}

void TestDispatch::precedence_nextFromTheLastTrack() {
  QFETCH(QString, effective);
  loadPrecedenceRow({"one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"});
  startWith(9);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  for (int i = 0; i < 5; ++i) {
    dispatch->on_nextRequested();
  }

  if (effective == "sequential (no loop)") {
    QCOMPARE(played.count(), 0);
    QCOMPARE(stopped.count(), 5);
    return;
  }
  QCOMPARE(stopped.count(), 0);
  QCOMPARE(played.count(), 5);
  QSet<QString> titles;
  for (int i = 0; i < played.count(); ++i) {
    titles << playedTitle(played, i);
  }
  if (effective == "random") {
    QVERIFY(!titles.contains("ten"));
    QVERIFY2(titles.size() > 1, qPrintable(QStringList(titles.values()).join(", ")));
  } else {
    QCOMPARE(titles, QSet<QString>{"one"});
  }
}

void TestDispatch::precedence_trackEndOnTheLastTrack_data() {
  OrderPrecedence::addRows();
}

void TestDispatch::precedence_trackEndOnTheLastTrack() {
  QFETCH(QString, effective);
  loadPrecedenceRow({"one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"});
  startWith(9);
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_aboutToFinish();
  dispatch->on_trackFinished();

  if (effective == "repeat one") {
    QCOMPARE(prepared.count(), 0);
    QCOMPARE(stopped.count(), 0);
    QCOMPARE(played.count(), 1);
    QCOMPARE(playedTitle(played), QString("ten"));
  } else if (effective == "sequential (no loop)") {
    QCOMPARE(prepared.count(), 1);
    QVERIFY(!prepared.first().first().value<Track>().isValid());
    QCOMPARE(played.count(), 0);
    QCOMPARE(stopped.count(), 1);
  } else if (effective == "sequential") {
    QCOMPARE(prepared.count(), 1);
    QCOMPARE(prepared.first().first().value<Track>().title(), QString("one"));
    QCOMPARE(stopped.count(), 0);
    QCOMPARE(played.count(), 1);
    QCOMPARE(playedTitle(played), QString("one"));
  } else {
    QCOMPARE(effective, QString("random"));
    QCOMPARE(prepared.count(), 1);
    const QString pick = prepared.first().first().value<Track>().title();
    QVERIFY(!pick.isEmpty());
    QVERIFY(pick != QString("ten"));
    QCOMPARE(stopped.count(), 0);
    QCOMPARE(played.count(), 1);
    QCOMPARE(playedTitle(played), pick);
  }
}

void TestDispatch::repeatOne_followsThePlayingPlaylistOverride() {
  global->savePlaybackOrder("sequential");
  loadPlaylist({"one", "two"});
  auto other = createPlaylist({"three", "four"}, "other");
  QVERIFY(other != nullptr);
  playlist->setRandom(Playlist::Playlist::RepeatOne);
  other->setRandom(Playlist::Playlist::Sequential);
  dispatch->on_started(playlist->tracks().at(0));
  dispatch->state().setSelected(other->tracks().at(0).uid());
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);

  QVERIFY(dispatch->repeatOne());
  dispatch->on_aboutToFinish();
  QCOMPARE(prepared.count(), 0);
  dispatch->on_trackFinished();
  QCOMPARE(played.count(), 1);
  QCOMPARE(playedTitle(played), QString("one"));
}

void TestDispatch::repeatOne_playingPlaylistOverrideBeatsGlobal() {
  global->savePlaybackOrder("repeat one");
  loadPlaylist({"one", "two"});
  auto other = createPlaylist({"three", "four"}, "other");
  QVERIFY(other != nullptr);
  playlist->setRandom(Playlist::Playlist::Sequential);
  dispatch->on_started(playlist->tracks().at(0));
  dispatch->state().setSelected(other->tracks().at(0).uid());
  dispatch->state().setFollowedCursor();
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);

  QVERIFY(!dispatch->repeatOne());
  dispatch->on_aboutToFinish();
  QCOMPARE(prepared.count(), 1);
  QCOMPARE(prepared.first().first().value<Track>().title(), QString("two"));
  dispatch->on_trackFinished();
  QCOMPARE(played.count(), 1);
  QCOMPARE(playedTitle(played), QString("two"));
}

void TestDispatch::repeatOne_ignoresTheSelectedPlaylistOverride() {
  global->savePlaybackOrder("sequential");
  loadPlaylist({"one", "two"});
  auto other = createPlaylist({"three", "four"}, "other");
  QVERIFY(other != nullptr);
  other->setRandom(Playlist::Playlist::RepeatOne);
  dispatch->on_started(playlist->tracks().at(0));
  dispatch->state().setSelected(other->tracks().at(0).uid());
  dispatch->state().setFollowedCursor();
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);

  QVERIFY(!dispatch->repeatOne());
  dispatch->on_aboutToFinish();
  QCOMPARE(prepared.count(), 1);
  QCOMPARE(prepared.first().first().value<Track>().title(), QString("two"));
  dispatch->on_trackFinished();
  QCOMPARE(played.count(), 1);
  QCOMPARE(playedTitle(played), QString("two"));
}

void TestDispatch::noLoop_followsTheSelectedPlaylistOverride() {
  global->savePlaybackOrder("sequential");
  loadPlaylist({"one", "two"});
  auto other = createPlaylist({"three", "four"}, "other");
  QVERIFY(other != nullptr);
  other->setRandom(Playlist::Playlist::SequentialNoLoop);
  dispatch->on_started(playlist->tracks().at(1));
  dispatch->state().setSelected(other->tracks().at(0).uid());
  dispatch->state().setFollowedCursor();
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_nextRequested();

  QCOMPARE(played.count(), 0);
  QCOMPARE(stopped.count(), 1);
}

void TestDispatch::noLoop_selectedPlaylistOverrideBeatsGlobal() {
  global->savePlaybackOrder("sequential (no loop)");
  loadPlaylist({"one", "two"});
  auto other = createPlaylist({"three", "four"}, "other");
  QVERIFY(other != nullptr);
  other->setRandom(Playlist::Playlist::Sequential);
  dispatch->on_started(playlist->tracks().at(1));
  dispatch->state().setSelected(other->tracks().at(0).uid());
  dispatch->state().setFollowedCursor();
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_nextRequested();

  QCOMPARE(stopped.count(), 0);
  QCOMPARE(played.count(), 1);
  QCOMPARE(playedTitle(played), QString("one"));
}

void TestDispatch::stopAfterCurrent_stopsOnNaturalEnd() {
  loadPlaylist({"one", "two"});
  startWith(0);
  dispatch->setStopAfterCurrent(true);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_trackFinished();

  QCOMPARE(stopped.count(), 1);
  QCOMPARE(played.count(), 0);
}

void TestDispatch::stopAfterCurrent_beatsRepeatOne() {
  global->savePlaybackOrder("repeat one");
  loadPlaylist({"one", "two"});
  startWith(0);
  dispatch->setStopAfterCurrent(true);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_trackFinished();

  QCOMPARE(stopped.count(), 1);
  QCOMPARE(played.count(), 0);
}

void TestDispatch::stopAfterCurrent_skipsPreparingTheNextTrack() {
  loadPlaylist({"one", "two"});
  startWith(0);
  dispatch->setStopAfterCurrent(true);
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);

  dispatch->on_aboutToFinish();

  QCOMPARE(prepared.count(), 0);
}

void TestDispatch::stopAfterCurrent_armingClearsAPreparedPick() {
  loadPlaylist({"one", "two"});
  startWith(0);
  dispatch->on_aboutToFinish();
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->setStopAfterCurrent(true);
  QCOMPARE(prepared.count(), 1);
  QVERIFY(!prepared.first().first().value<Track>().isValid());

  dispatch->on_trackFinished();
  QCOMPARE(stopped.count(), 1);
}

void TestDispatch::stopAfterCurrent_disarmingRearmsTheBoundary() {
  loadPlaylist({"one", "two"});
  startWith(0);
  QSignalSpy prepared(dispatch.get(), &Playback::Dispatch::prepareNext);

  // Before aboutToFinish there is nothing to restore.
  dispatch->setStopAfterCurrent(true);
  dispatch->setStopAfterCurrent(false);
  QCOMPARE(prepared.count(), 1);

  dispatch->setStopAfterCurrent(true);
  dispatch->on_aboutToFinish();
  QCOMPARE(prepared.count(), 2);
  dispatch->setStopAfterCurrent(false);
  QCOMPARE(prepared.count(), 3);
  QCOMPARE(prepared.last().first().value<Track>().title(), QString("two"));
}

void TestDispatch::stopAfterCurrent_resetsWhenPlaybackStops() {
  loadPlaylist({"one", "two"});
  startWith(0);
  QSignalSpy changed(dispatch.get(), &Playback::Dispatch::stopAfterCurrentChanged);

  dispatch->setStopAfterCurrent(true);
  dispatch->setStopAfterCurrent(true);
  QCOMPARE(changed.count(), 1);
  QCOMPARE(changed.last().first().toBool(), true);

  dispatch->on_stopped();
  QVERIFY(!dispatch->stopAfterCurrent());
  QCOMPARE(changed.count(), 2);
  QCOMPARE(changed.last().first().toBool(), false);

  dispatch->on_stopped();
  QCOMPARE(changed.count(), 2);
}

void TestDispatch::stopAfterCurrent_manualNextStillPlays() {
  loadPlaylist({"one", "two", "three"});
  startWith(0);
  dispatch->setStopAfterCurrent(true);
  QSignalSpy played(dispatch.get(), &Playback::Dispatch::play);
  QSignalSpy stopped(dispatch.get(), &Playback::Dispatch::stop);

  dispatch->on_nextRequested();
  QCOMPARE(played.count(), 1);
  QCOMPARE(playedTitle(played), QString("two"));
  dispatch->on_started(playlist->tracks().at(1));
  QVERIFY(dispatch->stopAfterCurrent());

  dispatch->on_trackFinished();
  QCOMPARE(stopped.count(), 1);
  QCOMPARE(played.count(), 1);
}

QTEST_MAIN(TestDispatch)
#include "tst_dispatch.moc"
