#ifndef ORDERPRECEDENCE_H
#define ORDERPRECEDENCE_H

#include "playlist/playlist.h"

#include <QtTest>

namespace OrderPrecedence {
  inline void addRows() {
    QTest::addColumn<QString>("global_order");
    QTest::addColumn<int>("playlist_order");
    QTest::addColumn<QString>("effective");

    const QStringList globals = {"sequential", "random", "sequential (no loop)", "repeat one"};
    const QList<QPair<int, QString>> overrides = {
      {Playlist::Playlist::None, "(use global)"},
      {Playlist::Playlist::Random, "random"},
      {Playlist::Playlist::Sequential, "sequential"},
      {Playlist::Playlist::SequentialNoLoop, "sequential (no loop)"},
      {Playlist::Playlist::RepeatOne, "repeat one"},
    };
    for (const auto &global : globals) {
      for (const auto &over : overrides) {
        const QString effective = over.first == Playlist::Playlist::None ? global : over.second;
        QTest::addRow("global %s, playlist %s", qPrintable(global), qPrintable(over.second)) << global << over.first << effective;
      }
    }
  }
}

#endif // ORDERPRECEDENCE_H
