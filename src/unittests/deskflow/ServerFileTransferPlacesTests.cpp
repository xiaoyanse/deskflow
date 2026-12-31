/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "ServerFileTransferManagerFixture.h"

#include "base/Log.h"
#include "deskflow/filetransfer/FileMessages.h"

#include <QTest>

#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace deskflow;
using namespace deskflow::filetransfer;
using namespace deskflow::server;
using namespace deskflow::test;

namespace {

//! The minor version from which a peer reads the cells of a list.
constexpr int kMinor11 = 11;

//! The layout the manager is told of in the tests of a query: this computer,
//! alpha to its left, gamma below it.
const QList<ipc::FileTargetPlace> kLayout{{"s", 0, 0, true}, {"alpha", -1, 0, false}, {"gamma", 0, 1, false}};

/**
 * @brief ListSink is a recording sink that keeps every list it is handed as
 * it was, cells included: the bytes of the wire carry cells for 1.11 only.
 */
class ListSink : public RecordingSink
{
public:
  void sendFileList(const FileListMsg &msg) override
  {
    lists.push_back(msg);
  }

  std::vector<FileListMsg> lists;
};

//! A port whose lists are kept as they were handed over.
class ListPort : public FilePeerPort
{
public:
  void attach(ClientProxyFileMessages &receiver) override
  {
    router = &receiver;
  }
  void detach() override
  {
    router = nullptr;
  }
  FileMessageSink &out() override
  {
    return sink;
  }

  ListSink sink;
  ClientProxyFileMessages *router = nullptr;
};

//! Adds a peer called \p name that negotiated \p minor; its port outlives.
ListPort *peerPort(ManagerWorld &world, const void *key, const QString &name, int minor)
{
  auto *port = new ListPort;
  world.manager->addPeer(key, name, minor, std::unique_ptr<FilePeerPort>(port));
  return port;
}

//! "col,row" for each name of the \p list, "-" where it has no cell, then
//! the cell of the peer that asked.
std::string cellsOf(const FileListMsg &list)
{
  std::string line;
  const size_t count = list.names.size();
  for (size_t i = 0; i < count; ++i) {
    const FileCell cell = i < list.cells.size() ? list.cells[i] : FileCell();
    line += i == 0 ? "" : " ";
    line += cell.located ? std::to_string(cell.col) + "," + std::to_string(cell.row) : "-";
  }
  return line + " | " +
         (list.selfCell.located ? std::to_string(list.selfCell.col) + "," + std::to_string(list.selfCell.row) : "-");
}

//! "name:col,row" for each place, with " self" where isSelf is set.
std::string placesOf(const QList<ipc::FileTargetPlace> &places)
{
  std::string line;
  for (const auto &place : places) {
    line += line.empty() ? "" : " ";
    line += place.name.toStdString() + ":" + std::to_string(place.col) + "," + std::to_string(place.row);
    if (place.isSelf) {
      line += " self";
    }
  }
  return line;
}

} // namespace

class ServerFileTransferPlacesTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void targetList_ofTheGuiCarriesThisComputerAndTheTargets();
  void targetList_withoutALayoutCarriesNoPlace();
  void localPlaceIsNotSentToThePeer();
  void targetList_whileOffCarriesNoPlace();
  void query_ofAn11PeerCarriesTheCells();
  void query_ofA110PeerCarriesNoCells();
  void query_withoutALayoutCarriesNoCells();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void ServerFileTransferPlacesTests::initTestCase()
{
}

void ServerFileTransferPlacesTests::targetList_ofTheGuiCarriesThisComputerAndTheTargets()
{
  ManagerWorld world;
  world.enable();
  world.layout = {{"s", 0, 0, true}, {"alpha", 1, 0, false}, {"gamma", 1, 1, false}, {"far", 3, 0, false}};
  world.connect(&world.a, QString("alpha"));
  world.connect(&world.c, QString("gamma"));

  world.manager->requestTargets();
  QCOMPARE(world.gui.back(), std::string("targets alpha gamma 0"));
  // this computer comes first and is the one the others are placed from; what
  // is not a target has no entry
  QCOMPARE(placesOf(world.guiPlaces.back()), std::string("s:0,0 self alpha:1,0 gamma:1,1"));
}

void ServerFileTransferPlacesTests::targetList_withoutALayoutCarriesNoPlace()
{
  ManagerWorld world;
  world.enable();
  world.connect(&world.a, QString("alpha"));

  // nothing told the manager of a layout: the list is what it was
  world.manager->requestTargets();
  QCOMPARE(world.gui.back(), std::string("targets alpha 0"));
  QVERIFY(world.guiPlaces.back().isEmpty());
}

void ServerFileTransferPlacesTests::localPlaceIsNotSentToThePeer()
{
  QList<ipc::FileTargetPlace> localPlaces;
  QStringList localTargets;
  ServerFileEnvironment env;
  env.gui.targets = [&](const ipc::FileTargets &list) {
    localPlaces = list.places;
    localTargets = list.targets;
  };
  env.localPlacesOf = [](const QStringList &) {
    return QList<ipc::FileTargetPlace>{{"s", 0, 0, true}, {"alpha", -1, 0, false}, {"offline", 1, 0, false}};
  };
  env.placesOf = [](const QStringList &) {
    return QList<ipc::FileTargetPlace>{{"s", 0, 0, true}, {"alpha", -1, 0, false}};
  };
  ServerFileTransferManager manager(QStringLiteral("s"), std::move(env));
  FileSettings settings;
  settings.enabled = true;
  settings.receiveDir = QStringLiteral("receive");
  settings.maxSizeMb = 1;
  manager.applySettings(settings);
  int key = 0;
  auto port = std::make_unique<ListPort>();
  auto *peer = port.get();
  manager.addPeer(&key, QStringLiteral("alpha"), kMinor11, std::move(port));

  manager.requestTargets();
  QCOMPARE(localTargets, QStringList{QStringLiteral("alpha")});
  QCOMPARE(placesOf(localPlaces), std::string("s:0,0 self alpha:-1,0 offline:1,0"));
  manager.peerMessages(&key)->fileQuery(FileQueryMsg{});
  QCOMPARE(peer->sink.lists.size(), size_t{1});
  const auto &list = peer->sink.lists.back();
  QCOMPARE(list.count, uint16_t{1});
  QCOMPARE(list.names, (std::vector<std::string>{"s"}));
  QCOMPARE(cellsOf(list), std::string("0,0 | -1,0"));
}

void ServerFileTransferPlacesTests::targetList_whileOffCarriesNoPlace()
{
  ManagerWorld world;
  world.layout = {{"s", 0, 0, true}};

  world.manager->requestTargets();
  QCOMPARE(world.gui.back(), std::string("targets 0"));
  QVERIFY(world.guiPlaces.back().isEmpty());
}

void ServerFileTransferPlacesTests::query_ofAn11PeerCarriesTheCells()
{
  ManagerWorld world;
  world.enable();
  world.layout = kLayout;
  auto *alpha = peerPort(world, &world.a, QString("alpha"), kMinor11);

  // the peer that asks is left out of the names and gets a cell of its own
  world.manager->peerMessages(&world.a)->fileQuery(FileQueryMsg{});
  QCOMPARE(alpha->sink.lists.size(), static_cast<size_t>(1));
  QCOMPARE(alpha->sink.lists.back().count, static_cast<uint16_t>(1));
  QVERIFY(!alpha->sink.lists.back().cells.empty());
  QCOMPARE(cellsOf(alpha->sink.lists.back()), std::string("0,0 | -1,0"));

  // a name the layout does not place has no cell, the others keep theirs
  peerPort(world, &world.c, QString("far"), kMinor11);
  auto *gamma = peerPort(world, &world.b, QString("gamma"), kMinor11);
  world.manager->peerMessages(&world.b)->fileQuery(FileQueryMsg{});
  QCOMPARE(cellsOf(gamma->sink.lists.back()), std::string("0,0 -1,0 - | 0,1"));
}

void ServerFileTransferPlacesTests::query_ofA110PeerCarriesNoCells()
{
  ManagerWorld world;
  world.enable();
  world.layout = kLayout;
  peerPort(world, &world.c, QString("gamma"), kMinor11);
  auto *alpha = peerPort(world, &world.a, QString("alpha"), 10);

  // a peer of 1.10 reads a list it does not know to the end of the stream:
  // it is sent none, whatever the layout is
  world.manager->peerMessages(&world.a)->fileQuery(FileQueryMsg{});
  QCOMPARE(alpha->sink.lists.size(), static_cast<size_t>(1));
  const auto &list = alpha->sink.lists.back();
  QCOMPARE(list.count, static_cast<uint16_t>(2));
  QVERIFY(list.cells.empty());
  QVERIFY(!list.selfCell.located);
}

void ServerFileTransferPlacesTests::query_withoutALayoutCarriesNoCells()
{
  ManagerWorld world;
  world.enable();
  auto *alpha = peerPort(world, &world.a, QString("alpha"), kMinor11);

  world.manager->peerMessages(&world.a)->fileQuery(FileQueryMsg{});
  QCOMPARE(cellsOf(alpha->sink.lists.back()), std::string("- | -"));
}

QTEST_MAIN(ServerFileTransferPlacesTests)
#include "ServerFileTransferPlacesTests.moc"
