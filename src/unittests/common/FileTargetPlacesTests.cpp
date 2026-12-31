/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "common/IpcPayload.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace deskflow::ipc;

namespace {

const QString kPlaces = QStringLiteral("places");
const QString kTargets = QStringLiteral("targets");
const QString kEdges = QStringLiteral("edges");
const QString kName = QStringLiteral("name");
const QString kCol = QStringLiteral("col");
const QString kRow = QStringLiteral("row");
const QString kSelf = QStringLiteral("isSelf");

//! The targets of every list here: the server, and another computer.
QStringList targets()
{
  return {QStringLiteral("host"), QStringLiteral("书房")};
}

//! A list with places: "host" is this computer, "书房" is down and to the left.
FileTargets listWithPlaces()
{
  return FileTargets{targets(), 5, {{"host", 0, 0, true}, {"书房", -1, 1, false}}};
}

/**
 * @brief place builds one place as a peer writes it. \p self is left out when
 * it is QJsonValue::Undefined; anything else is written as given.
 */
QJsonObject place(const QString &name, const QJsonValue &col, const QJsonValue &row, QJsonValue self)
{
  QJsonObject object;
  object.insert(kName, name);
  object.insert(kCol, col);
  object.insert(kRow, row);
  if (!self.isUndefined()) {
    object.insert(kSelf, self);
  }
  return object;
}

/**
 * @brief encodedWithPlaces encodes the targets with \p places, the way a peer
 * that is not the encoder would write it.
 */
QString encodedWithPlaces(const QJsonValue &places)
{
  QJsonObject object = toJson(FileTargets{targets(), 5});
  object.insert(kPlaces, places);
  return encodeBase64Url(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

//! encodedObject encodes a JSON object the way a peer would.
QString encodedObject(const QJsonObject &object)
{
  return encodeBase64Url(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

//! Whether \p argument reads as a list whose places are empty.
bool readsWithoutPlaces(const QString &argument)
{
  const auto decoded = decodePayload<FileTargets>(argument);
  return decoded.has_value() && decoded->places.isEmpty();
}

//! The places of \p argument, empty when it is no list.
QList<FileTargetPlace> placesOf(const QString &argument)
{
  const auto decoded = decodePayload<FileTargets>(argument);
  return decoded.has_value() ? decoded->places : QList<FileTargetPlace>{};
}

} // namespace

class FileTargetPlacesTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void withoutPlaces_aListReadsEmpty();
  void withoutPlaces_nothingIsWritten();
  void places_roundTrip();
  void selfLeftOut_isNotSelf();
  void invalidPlace_emptiesThePlaces();
  void placesOfAnotherType_readEmpty();
  void targetsOfAnotherType_areRejected();
};

void FileTargetPlacesTests::withoutPlaces_aListReadsEmpty()
{
  QJsonObject object;
  object.insert(kTargets, QJsonArray{QStringLiteral("a")});
  object.insert(kEdges, 3);

  // a list written before there were places reads as none
  const auto old = decodePayload<FileTargets>(encodeBase64Url(QJsonDocument(object).toJson(QJsonDocument::Compact)));
  QVERIFY(old.has_value());
  QCOMPARE(old->targets, QStringList{QStringLiteral("a")});
  QVERIFY(old->places.isEmpty());
}

void FileTargetPlacesTests::withoutPlaces_nothingIsWritten()
{
  QVERIFY(!toJson(FileTargets{targets(), 1}).contains(kPlaces));
  QVERIFY(!toJson(FileTargets{targets(), 1, {}}).contains(kPlaces));
}

void FileTargetPlacesTests::places_roundTrip()
{
  const FileTargets list = listWithPlaces();
  const auto decoded = decodePayload<FileTargets>(encodePayload(list));
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->targets, list.targets);
  QCOMPARE(decoded->edges, 5);
  QCOMPARE(decoded->places, list.places);
  QCOMPARE(decoded->places.last().name, QStringLiteral("书房"));
  QVERIFY(decoded->places.last().col == -1 && decoded->places.last().row == 1);
}

void FileTargetPlacesTests::selfLeftOut_isNotSelf()
{
  QCOMPARE(
      placesOf(encodedWithPlaces(QJsonArray{place(QStringLiteral("host"), 0, 0, QJsonValue::Undefined)})).size(), 1
  );
  QVERIFY(!placesOf(encodedWithPlaces(QJsonArray{place(QStringLiteral("host"), 0, 0, QJsonValue::Undefined)}))
               .first()
               .isSelf);

  // the limits of the distance are kept
  const QList<QJsonArray> kept{
      QJsonArray{place(QStringLiteral("host"), MaxPlaceOffset, -MaxPlaceOffset, false)},
      QJsonArray{place(QStringLiteral("host"), -MaxPlaceOffset, MaxPlaceOffset, true)}
  };
  for (const auto &places : kept) {
    QCOMPARE(placesOf(encodedWithPlaces(places)).size(), 1);
  }
}

void FileTargetPlacesTests::invalidPlace_emptiesThePlaces()
{
  // a list whose places are fine
  QCOMPARE(placesOf(encodePayload(listWithPlaces())).size(), 2);

  const QList<QJsonArray> broken{
      // a name twice, a name that is empty
      QJsonArray{place(QStringLiteral("host"), 0, 0, false), place(QStringLiteral("host"), 1, 0, false)},
      QJsonArray{place(QString(), 0, 0, false)},
      // a place too far from the primary, in either direction
      QJsonArray{place(QStringLiteral("host"), MaxPlaceOffset + 1, 0, false)},
      QJsonArray{place(QStringLiteral("host"), 0, -MaxPlaceOffset - 1, false)},
      // this computer twice
      QJsonArray{place(QStringLiteral("host"), 0, 0, true), place(QStringLiteral("书房"), 1, 0, true)},
      // the name, the column or isSelf of another type
      QJsonArray{place(QStringLiteral("host"), QStringLiteral("0"), 0, false)},
      QJsonArray{place(QStringLiteral("host"), 0, 0.5, false)}, QJsonArray{place(QStringLiteral("host"), 0, 0, 1)},
      QJsonArray{place(QStringLiteral("host"), 0, QJsonValue(), false)},
      // an entry that is no object
      QJsonArray{QStringLiteral("host")}
  };
  for (const auto &places : broken) {
    // the list itself still reads: only its places are dropped
    QVERIFY2(readsWithoutPlaces(encodedWithPlaces(places)), "an invalid place must empty the places");
  }
}

void FileTargetPlacesTests::placesOfAnotherType_readEmpty()
{
  QVERIFY(readsWithoutPlaces(encodedWithPlaces(QStringLiteral("host"))));
  QVERIFY(readsWithoutPlaces(encodedWithPlaces(2)));
  QVERIFY(readsWithoutPlaces(encodedWithPlaces(QJsonValue())));
}

void FileTargetPlacesTests::targetsOfAnotherType_areRejected()
{
  // targets or edges of another type make no list at all, whatever the places
  QJsonObject object = toJson(listWithPlaces());
  object.insert(kTargets, QJsonArray{QStringLiteral("host"), 1});
  QVERIFY(!decodePayload<FileTargets>(encodedObject(object)));
  object = toJson(listWithPlaces());
  object.insert(kTargets, 5);
  QVERIFY(!decodePayload<FileTargets>(encodedObject(object)));
  object = toJson(listWithPlaces());
  object.insert(kEdges, QStringLiteral("1"));
  QVERIFY(!decodePayload<FileTargets>(encodedObject(object)));
  object = toJson(listWithPlaces());
  object.remove(kTargets);
  QVERIFY(!decodePayload<FileTargets>(encodedObject(object)));
}

QTEST_GUILESS_MAIN(FileTargetPlacesTests)
#include "FileTargetPlacesTests.moc"
