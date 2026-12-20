#include <QtTest>
#include <QTemporaryDir>
#include <QFile>

#include "config/global.h"
#include "radio/station.h"

class TestGlobalConfig : public QObject {
  Q_OBJECT
private slots:
  void init();
  void cleanup();
  void stopWhenTrackRemoved_defaultsFalse();
  void stopWhenTrackRemoved_readsTrue();
  void stopWhenTrackRemoved_readsFalse();
  void gaplessCacheSizeMb_defaultsZero();
  void gaplessCacheSizeMb_roundTrips();
  void crossfade_defaultsOff();
  void crossfade_roundTrips();
  void libraryDeletePermanently_defaultsOff();
  void libraryDeletePermanently_roundTrips();
  void lyricsProviders_defaultsToEmpty();
  void lyricsProviders_ignoresMalformedValue();
  void lyricsProviders_keepsLegacyBuiltinEntries();
  void lyricsProviders_explicitEmptyStaysEmpty();
  void lyricsProviders_emptyListRoundTrips();
  void coverProviders_defaultsToEmpty();
  void coverProviders_readsOrder();
  void coverProviders_roundTrips();
  void radioStations_absentByDefault();
  void radioStations_roundTrips();
  void radioStations_emptyListRoundTrips();
  void shortcuts_absentByDefault();
  void shortcuts_roundTrips();
  void shortcuts_emptyStringIsAnUnbind();
  void shortcuts_survivesScalarTypeSniffing();
  void shortcuts_ignoresNonScalarValues();
  void shortcuts_ignoresNonMapValue();
  void shortcuts_emptyMapRemovesTheKey();

private:
  QTemporaryDir tempDir;
  void writeGlobalYaml(const QByteArray &body);
};

void TestGlobalConfig::init() {
  tempDir.setAutoRemove(true);
  QVERIFY(tempDir.isValid());
  qputenv("MPZ_CONFIG_DIR_OVERRIDE", tempDir.path().toUtf8());
}

void TestGlobalConfig::cleanup() {
  qunsetenv("MPZ_CONFIG_DIR_OVERRIDE");
}

void TestGlobalConfig::writeGlobalYaml(const QByteArray &body) {
  QFile f(tempDir.filePath(QStringLiteral("global.yml")));
  QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
  f.write(body);
}

void TestGlobalConfig::stopWhenTrackRemoved_defaultsFalse() {
  Config::Global g;
  QCOMPARE(g.stopWhenTrackRemoved(), false);
}

void TestGlobalConfig::stopWhenTrackRemoved_readsTrue() {
  writeGlobalYaml("stop_when_track_removed: true\n");
  Config::Global g;
  QCOMPARE(g.stopWhenTrackRemoved(), true);
}

void TestGlobalConfig::stopWhenTrackRemoved_readsFalse() {
  writeGlobalYaml("stop_when_track_removed: false\n");
  Config::Global g;
  QCOMPARE(g.stopWhenTrackRemoved(), false);
}

// Absent key reads 0, which call sites treat as "use the default".
void TestGlobalConfig::gaplessCacheSizeMb_defaultsZero() {
  Config::Global g;
  QCOMPARE(g.gaplessCacheSizeMb(), 0);
}

void TestGlobalConfig::gaplessCacheSizeMb_roundTrips() {
  {
    Config::Global g;
    g.saveGaplessCacheSizeMb(250);
    g.sync();
  }
  Config::Global reloaded;
  QCOMPARE(reloaded.gaplessCacheSizeMb(), 250);
}

void TestGlobalConfig::crossfade_defaultsOff() {
  Config::Global g;
  QCOMPARE(g.crossfadeSeconds(), 0);
  QCOMPARE(g.crossfadeSkipAlbum(), false);
  QCOMPARE(g.mixRamp(), false);
  QCOMPARE(g.mixRampDb(), std::optional<int>());
}

void TestGlobalConfig::libraryDeletePermanently_defaultsOff() {
  Config::Global g;
  QCOMPARE(g.libraryDeletePermanently(), false);
}

void TestGlobalConfig::libraryDeletePermanently_roundTrips() {
  {
    Config::Global g;
    g.saveLibraryDeletePermanently(true);
    g.sync();
  }
  Config::Global reloaded;
  QCOMPARE(reloaded.libraryDeletePermanently(), true);
}

void TestGlobalConfig::crossfade_roundTrips() {
  {
    Config::Global g;
    g.saveCrossfadeSeconds(7);
    g.saveCrossfadeSkipAlbum(true);
    g.saveMixRamp(true);
    g.saveMixRampDb(-23);
    g.sync();
  }
  Config::Global reloaded;
  QCOMPARE(reloaded.crossfadeSeconds(), 7);
  QCOMPARE(reloaded.crossfadeSkipAlbum(), true);
  QCOMPARE(reloaded.mixRamp(), true);
  QCOMPARE(reloaded.mixRampDb(), std::optional<int>(-23));
}

// No online provider is enabled until the user picks one; built-in lyrics sources are always on and never appear in the config.
void TestGlobalConfig::lyricsProviders_defaultsToEmpty() {
  Config::Global g;
  QVERIFY(g.lyricsProviders().isEmpty());
}

void TestGlobalConfig::lyricsProviders_ignoresMalformedValue() {
  writeGlobalYaml("lyrics: nonsense\n");
  Config::Global g;
  QVERIFY(g.lyricsProviders().isEmpty());
}

// Configs written before built-in sources became always-on still name them. They are returned verbatim here and dropped by ProviderChain::filterKnown.
void TestGlobalConfig::lyricsProviders_keepsLegacyBuiltinEntries() {
  writeGlobalYaml("lyrics:\n  providers:\n    - embedded\n    - sidecar\n    - lrclib\n");
  Config::Global g;
  const QStringList expected{ QStringLiteral("embedded"), QStringLiteral("sidecar"), QStringLiteral("lrclib") };
  QCOMPARE(g.lyricsProviders(), expected);
}

// An explicitly empty list means the user turned everything off. It must not fall back to the defaults.
void TestGlobalConfig::lyricsProviders_explicitEmptyStaysEmpty() {
  writeGlobalYaml("lyrics:\n  providers: []\n");
  Config::Global g;
  QVERIFY(g.lyricsProviders().isEmpty());
}

void TestGlobalConfig::lyricsProviders_emptyListRoundTrips() {
  {
    Config::Global g;
    QVERIFY(g.saveLyricsProviders({}));
    g.sync();
  }
  Config::Global reloaded;
  QVERIFY(reloaded.lyricsProviders().isEmpty());
}

void TestGlobalConfig::coverProviders_defaultsToEmpty() {
  Config::Global g;
  QVERIFY(g.coverProviders().isEmpty());
}

void TestGlobalConfig::coverProviders_readsOrder() {
  writeGlobalYaml("covers:\n  providers:\n    - itunes\n    - deezer\n");
  Config::Global g;
  const QStringList expected{ QStringLiteral("itunes"), QStringLiteral("deezer") };
  QCOMPARE(g.coverProviders(), expected);
}

void TestGlobalConfig::coverProviders_roundTrips() {
  const QStringList saved{ QStringLiteral("deezer"), QStringLiteral("coverartarchive") };
  {
    Config::Global g;
    QVERIFY(g.saveCoverProviders(saved));
    g.sync();
  }
  Config::Global reloaded;
  QCOMPARE(reloaded.coverProviders(), saved);
}

void TestGlobalConfig::radioStations_absentByDefault() {
  Config::Global g;
  QVERIFY(g.radioStations().isEmpty());
}

void TestGlobalConfig::radioStations_roundTrips() {
  Radio::Station a;
  a.id = "somafm-groovesalad";
  a.name = "Groove Salad";
  a.group = "SomaFM";
  a.url = "https://ice.somafm.com/groovesalad-256-mp3";
  a.codec = "mp3";
  a.bitrate = 256;
  a.homepage = "https://somafm.com/groovesalad/";
  Radio::Station b;
  b.id = "slay";
  b.name = "SLAY Radio";
  b.url = "http://relay4.slayradio.org:8300/";
  b.codec = "aac";
  b.bitrate = 128;

  {
    Config::Global g;
    QVERIFY(g.saveRadioStations({a, b}));
    g.sync();
  }

  Config::Global reloaded;
  const auto stations = reloaded.radioStations();
  QCOMPARE(stations.size(), 2);
  QCOMPARE(stations.at(0).id, a.id);
  QCOMPARE(stations.at(0).name, a.name);
  QCOMPARE(stations.at(0).group, a.group);
  QCOMPARE(stations.at(0).url, a.url);
  QCOMPARE(stations.at(0).codec, a.codec);
  QCOMPARE(stations.at(0).bitrate, a.bitrate);
  QCOMPARE(stations.at(0).homepage, a.homepage);
  QCOMPARE(stations.at(1).id, b.id);
  QCOMPARE(stations.at(1).url, b.url);
  QCOMPARE(stations.at(1).bitrate, b.bitrate);
}

void TestGlobalConfig::radioStations_emptyListRoundTrips() {
  {
    Config::Global g;
    QVERIFY(g.saveRadioStations({}));
    g.sync();
  }
  Config::Global reloaded;
  QVERIFY(reloaded.radioStations().isEmpty());
}

void TestGlobalConfig::shortcuts_absentByDefault() {
  Config::Global g;
  QVERIFY(g.shortcuts().isEmpty());
}

void TestGlobalConfig::shortcuts_roundTrips() {
  QMap<QString, QString> saved;
  saved.insert("next", "Ctrl+Alt+N");
  saved.insert("not_an_action", "Ctrl+K");
  {
    Config::Global g;
    QVERIFY(g.saveShortcuts(saved));
    g.sync();
  }
  Config::Global reloaded;
  QCOMPARE(reloaded.shortcuts(), saved);
}

void TestGlobalConfig::shortcuts_emptyStringIsAnUnbind() {
  writeGlobalYaml("shortcuts:\n  open_sort_menu: ''\n");
  Config::Global g;
  const auto sc = g.shortcuts();
  QVERIFY(sc.contains("open_sort_menu"));
  QVERIFY(sc.value("open_sort_menu").isEmpty());
}

void TestGlobalConfig::shortcuts_survivesScalarTypeSniffing() {
  QMap<QString, QString> saved;
  saved.insert("next", "Y");
  saved.insert("prev", "N");
  saved.insert("stop", "5");
  {
    Config::Global g;
    QVERIFY(g.saveShortcuts(saved));
    g.sync();
  }
  Config::Global reloaded;
  QCOMPARE(reloaded.shortcuts(), saved);
}

void TestGlobalConfig::shortcuts_ignoresNonScalarValues() {
  writeGlobalYaml("shortcuts:\n  next: Ctrl+K\n  prev:\n    nested: nonsense\n");
  Config::Global g;
  const auto sc = g.shortcuts();
  QCOMPARE(sc.value("next"), QString("Ctrl+K"));
  QVERIFY(!sc.contains("prev"));
}

void TestGlobalConfig::shortcuts_ignoresNonMapValue() {
  writeGlobalYaml("shortcuts:\n  - Ctrl+K\n");
  Config::Global g;
  QVERIFY(g.shortcuts().isEmpty());
}

void TestGlobalConfig::shortcuts_emptyMapRemovesTheKey() {
  {
    Config::Global g;
    QVERIFY(g.saveShortcuts({{"next", "Ctrl+K"}}));
    g.sync();
  }
  {
    Config::Global g;
    QVERIFY(g.saveShortcuts({}));
    g.sync();
  }
  QFile f(tempDir.filePath(QStringLiteral("global.yml")));
  QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
  QVERIFY(!f.readAll().contains("shortcuts"));

  Config::Global reloaded;
  QVERIFY(reloaded.shortcuts().isEmpty());
}

QTEST_GUILESS_MAIN(TestGlobalConfig)
#include "tst_globalconfig.moc"
