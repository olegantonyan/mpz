#include "fixture.h"
#include "server.h"
#include "../orderprecedence.h"

#include "backgroundtasks.h"
#include "config/global.h"
#include "config/local.h"
#include "modusoperandi.h"
#include "mpd_client/client.h"
#include "playback/dispatch.h"
#include "playback/mpd/playbackorder.h"
#include "playlists_ui/playlistscontroller.h"
#include "slidingbanner.h"

#include <QLineEdit>
#include <QListView>
#include <QSignalSpy>
#include <QtTest>

class TestMpdPlaybackOrder : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();

  void effectiveOrderReachesTheServer_data();
  void effectiveOrderReachesTheServer();
  void unknownTrackFallsBackToTheGlobalOrder();

private:
  void expectFlags(bool repeat, bool random, bool single);

  MpdTest::Server server;
  GuiTest::ConfigDir config;
  SlidingBanner banner;
  QListView view;
  QLineEdit search;
  std::unique_ptr<Config::Global> global;
  std::unique_ptr<Config::Local> local;
  std::unique_ptr<ModusOperandi> modus;
  std::unique_ptr<BackgroundTasks> tasks;
  std::unique_ptr<PlaylistsUi::Controller> playlists;
  std::unique_ptr<Playback::Dispatch> dispatch;
  std::unique_ptr<MpdClient::Client> client;
  std::unique_ptr<Playback::Mpd::PlaybackOrder> order;
  std::shared_ptr<Playlist::Playlist> playlist;
};

void TestMpdPlaybackOrder::initTestCase() {
  if (!MpdTest::Server::installed()) {
    QSKIP("mpd is not installed");
  }
  MpdTest::registerMetaTypes();
  QVERIFY2(server.start(), qPrintable(server.failReason()));
  QVERIFY(config.init());

  global = std::make_unique<Config::Global>();
  local = std::make_unique<Config::Local>();
  modus = std::make_unique<ModusOperandi>(*local, &banner);
  tasks = std::make_unique<BackgroundTasks>();
  playlists = std::make_unique<PlaylistsUi::Controller>(&view, &search, *local, tasks.get(), *modus);
  QSignalSpy ready(playlists.get(), &PlaylistsUi::Controller::asyncLoadFinished);
  QVERIFY(ready.wait());
  dispatch = std::make_unique<Playback::Dispatch>(*global, playlists.get());

  QSignalSpy created(playlists.get(), &PlaylistsUi::Controller::loaded);
  playlists->on_createPlaylistFromTracks({Track("/music/one.mp3", 0, "artist", "album", "one", 1, 2000, 1000, 2, 320, 44100)}, "ordered");
  QVERIFY(created.wait());
  playlist = playlists->currentPlaylist();
  QVERIFY(playlist != nullptr);

  client = std::make_unique<MpdClient::Client>();
  client->openConnection(server.url());
  QVERIFY(client->ping());
  order = std::make_unique<Playback::Mpd::PlaybackOrder>(*global, *client, playlists.get(), dispatch.get());
}

void TestMpdPlaybackOrder::cleanupTestCase() {
  order.reset();
  client.reset();
  dispatch.reset();
  playlists.reset();
  tasks.reset();
  modus.reset();
  local.reset();
  global.reset();
}

void TestMpdPlaybackOrder::expectFlags(bool repeat, bool random, bool single) {
  QTRY_COMPARE(client->status().repeat, repeat);
  QTRY_COMPARE(client->status().random, random);
  QTRY_COMPARE(client->status().single, single ? MpdClient::Status::SingleOn : MpdClient::Status::SingleOff);
}

void TestMpdPlaybackOrder::effectiveOrderReachesTheServer_data() {
  OrderPrecedence::addRows();
}

void TestMpdPlaybackOrder::effectiveOrderReachesTheServer() {
  QFETCH(QString, global_order);
  QFETCH(int, playlist_order);
  QFETCH(QString, effective);
  const bool repeat = effective != "sequential (no loop)";
  const bool random = effective == "random";
  const bool single = effective == "repeat one";
  client->setRepeat(!repeat);
  client->setRandom(!random);
  client->setSingle(!single);
  expectFlags(!repeat, !random, !single);

  global->savePlaybackOrder(global_order);
  playlist->setRandom(static_cast<Playlist::Playlist::PlaylistRandom>(playlist_order));
  order->updateByTrackUid(playlist->tracks().first().uid());

  expectFlags(repeat, random, single);
}

void TestMpdPlaybackOrder::unknownTrackFallsBackToTheGlobalOrder() {
  playlist->setRandom(Playlist::Playlist::Sequential);
  const quint64 unknown = playlist->tracks().first().uid() + 1;
  QVERIFY(playlists->playlistByTrackUid(unknown) == nullptr);

  global->savePlaybackOrder("repeat one");
  order->updateByTrackUid(unknown);
  expectFlags(true, false, true);

  global->savePlaybackOrder("sequential (no loop)");
  order->updateByTrackUid(unknown);
  expectFlags(false, false, false);

  global->savePlaybackOrder("random");
  order->updateByTrackUid(unknown);
  expectFlags(true, true, false);
}

MPZ_GUI_TEST_MAIN(TestMpdPlaybackOrder)

#include "tst_mpdplaybackorder.moc"
