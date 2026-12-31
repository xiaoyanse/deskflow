/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FakeAppUtil.h"
#include "RealServerFixture.h"

#include "arch/Arch.h"

#include "base/Log.h"
#include "server/ServerFileLayout.h"
#include "server/ServerFileTransferGlue.h"

#include <QTemporaryDir>
#include <QTest>

#include <string>

namespace {

using deskflow::server::Config;
using deskflow::server::localPlacesFrom;
using deskflow::server::placesFrom;
namespace payload = ::deskflow::ipc;
using deskflow::test::FakeEventQueue;
using deskflow::test::RealServerFixture;

//! Links \p from to \\p to on its whole \\p side, both computers made first.
void link(Config &config, const std::string &from, Direction side, const std::string &to)
{
  config.addComputer(from);
  config.addComputer(to);
  config.connect(from, side, 0.0f, 1.0f, to, 0.0f, 1.0f);
}

//! The places of \\p names as "name:col,row", with " self" where isSelf is set.
std::string line(const QList<payload::FileTargetPlace> &places)
{
  std::string text;
  for (const auto &place : places) {
    text += text.empty() ? "" : " ";
    text += place.name.toStdString() + ":" + std::to_string(place.col) + "," + std::to_string(place.row);
    if (place.isSelf) {
      text += " self";
    }
  }
  return text;
}

//! A layout of \\p columns by \\p rows, joined from the top left computer c0r0.
Config grid(FakeEventQueue &events, int columns, int rows)
{
  Config config(&events);
  const auto name = [](int column, int row) { return "c" + std::to_string(column) + "r" + std::to_string(row); };
  for (int row = 0; row < rows; ++row) {
    for (int column = 0; column < columns; ++column) {
      config.addComputer(name(column, row));
      if (column > 0) {
        config.connect(name(column - 1, row), Direction::Right, 0.0f, 1.0f, name(column, row), 0.0f, 1.0f);
      }
      if (row > 0) {
        config.connect(name(column, row - 1), Direction::Bottom, 0.0f, 1.0f, name(column, row), 0.0f, 1.0f);
      }
    }
  }
  return config;
}

} // namespace

class ServerFileLayoutTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void twoInALine_arePlacedFromThePrimary();
  void corner_threeComputersArePlacedAlongTheLinks();
  void fullGrid_fifteenComputersHaveTheirCells();
  void computerNotLinked_hasNoPlace();
  void computerBehindAnother_isPlacedToo();
  void leftAndUp_areNegative();
  void linkOnPartOfAnEdge_isFollowed();
  void conflict_oneOfTheTwoGetsNoPlace();
  void alias_isPlacedUnderTheNameGiven();
  void primaryNotInLayout_givesNoPlace();
  void localLayout_keepsOnlyOnlineTargetsAndOfflinePlaces();
  void localLayout_limitsIpcPlacesWithoutLosingValidOnlineCells();
  void glue_readsTheLayoutOfTheServerItIsAttachedTo();

private:
  // One per test program: the queue of the fixture needs the arch layer, and
  // the code under test logs through it. Declared before the slots, so the
  // arch and the log outlive every fixture.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerFileLayoutTests::initTestCase()
{
  m_arch.init();
}

void ServerFileLayoutTests::twoInALine_arePlacedFromThePrimary()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  link(config, "S", Direction::Right, "alpha");
  link(config, "alpha", Direction::Left, "S");

  QCOMPARE(line(placesFrom(config, "S", {"S", "alpha"})), std::string("S:0,0 self alpha:1,0"));
}

void ServerFileLayoutTests::corner_threeComputersArePlacedAlongTheLinks()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  link(config, "S", Direction::Right, "alpha");
  link(config, "alpha", Direction::Bottom, "beta");
  link(config, "beta", Direction::Top, "alpha");

  QCOMPARE(line(placesFrom(config, "S", {"S", "alpha", "beta"})), std::string("S:0,0 self alpha:1,0 beta:1,1"));
}

void ServerFileLayoutTests::fullGrid_fifteenComputersHaveTheirCells()
{
  RealServerFixture fixture;
  const Config config = grid(fixture.events(), 5, 3);

  QStringList names;
  std::string expected;
  for (int row = 0; row < 3; ++row) {
    for (int column = 0; column < 5; ++column) {
      const std::string name = "c" + std::to_string(column) + "r" + std::to_string(row);
      names.append(QString::fromStdString(name));
      expected += expected.empty() ? "" : " ";
      expected += name + ":" + std::to_string(column) + "," + std::to_string(row);
      if (column == 0 && row == 0) {
        expected += " self";
      }
    }
  }
  QCOMPARE(line(placesFrom(config, "c0r0", names)), expected);
}

void ServerFileLayoutTests::computerNotLinked_hasNoPlace()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  link(config, "S", Direction::Right, "alpha");
  config.addComputer("lost");

  // a computer of the layout that no link reaches is left out
  QCOMPARE(line(placesFrom(config, "S", {"alpha", "lost"})), std::string("alpha:1,0"));
}

void ServerFileLayoutTests::computerBehindAnother_isPlacedToo()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  // beta is reached through alpha only
  link(config, "S", Direction::Left, "alpha");
  link(config, "alpha", Direction::Left, "beta");

  QCOMPARE(line(placesFrom(config, "S", {"beta", "alpha", "S"})), std::string("beta:-2,0 alpha:-1,0 S:0,0 self"));
}

void ServerFileLayoutTests::leftAndUp_areNegative()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  link(config, "S", Direction::Left, "alpha");
  link(config, "alpha", Direction::Top, "beta");

  QCOMPARE(line(placesFrom(config, "S", {"beta"})), std::string("beta:-1,-1"));
}

void ServerFileLayoutTests::linkOnPartOfAnEdge_isFollowed()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  config.addComputer("S");
  config.addComputer("small");
  config.connect("S", Direction::Top, 0.0f, 0.25f, "small", 0.5f, 0.75f);

  QCOMPARE(line(placesFrom(config, "S", {"small"})), std::string("small:0,-1"));
}

void ServerFileLayoutTests::conflict_oneOfTheTwoGetsNoPlace()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  // both delta and epsilon land on the cell below alpha
  link(config, "S", Direction::Right, "alpha");
  link(config, "S", Direction::Bottom, "bravo");
  link(config, "bravo", Direction::Right, "delta");
  link(config, "alpha", Direction::Bottom, "epsilon");

  const auto places = placesFrom(config, "S", {"delta", "epsilon"});
  QCOMPARE(places.size(), 1);
  QVERIFY(places.first().col == 1 && places.first().row == 1);
  const auto local = localPlacesFrom(config, "S", {}, {"alpha", "bravo"});
  QCOMPARE(local.size(), 2);
  QCOMPARE(local.last().name, places.first().name);
}

void ServerFileLayoutTests::alias_isPlacedUnderTheNameGiven()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  link(config, "S", Direction::Right, "alpha");
  QVERIFY(config.addAlias("alpha", "a1"));

  // the place is given under the name that was asked for
  QCOMPARE(line(placesFrom(config, "S", {"a1"})), std::string("a1:1,0"));
  QVERIFY(!placesFrom(config, "a1", {"alpha"}).isEmpty());
}

void ServerFileLayoutTests::primaryNotInLayout_givesNoPlace()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  link(config, "S", Direction::Right, "alpha");

  // without the primary there is nothing to count the places from
  QVERIFY(placesFrom(config, "nowhere", {"alpha"}).isEmpty());
}

void ServerFileLayoutTests::localLayout_keepsOnlyOnlineTargetsAndOfflinePlaces()
{
  RealServerFixture fixture;
  Config config(&fixture.events());
  link(config, "S", Direction::Right, "online");
  link(config, "S", Direction::Left, "legacy");
  link(config, "S", Direction::Bottom, "offline");
  config.addComputer("unlinked");
  QVERIFY(config.addAlias("S", "host"));
  QVERIFY(config.addAlias("online", "online-alias"));
  QVERIFY(config.addAlias("legacy", "legacy-alias"));

  const QStringList targets{"online-alias", "online", "host"};
  QCOMPARE(
      line(localPlacesFrom(config, "S", targets, {"legacy-alias"})),
      std::string("S:0,0 self online-alias:1,0 offline:0,1")
  );
  QVERIFY(localPlacesFrom(config, "missing", targets, {}).isEmpty());

  QVERIFY(config.disconnect("S", Direction::Bottom));
  link(config, "S", Direction::Top, "offline");
  QCOMPARE(
      line(localPlacesFrom(config, "S", targets, {"legacy-alias"})),
      std::string("S:0,0 self online-alias:1,0 offline:0,-1")
  );
}

void ServerFileLayoutTests::localLayout_limitsIpcPlacesWithoutLosingValidOnlineCells()
{
  RealServerFixture fixture;
  const auto config = grid(fixture.events(), 10, 10);
  const auto places = localPlacesFrom(config, "c0r0", {"c9r0", "c8r8"}, {});
  QCOMPARE(places.size(), payload::MaxTargets + 1);
  QCOMPARE(places.at(1).name, QStringLiteral("c8r8"));
  for (const auto &place : places) {
    QVERIFY(place.col >= 0 && place.col <= payload::MaxPlaceOffset);
    QVERIFY(place.row >= 0 && place.row <= payload::MaxPlaceOffset);
  }
}

void ServerFileLayoutTests::glue_readsTheLayoutOfTheServerItIsAttachedTo()
{
  RealServerFixture fixture;
  QList<payload::FileTargetPlace> places;
  deskflow::server::ServerFileEnvironment environment;
  // the environment is the product's unless one of its reports is set
  environment.gui.transfer = [](const payload::FileTransferState &) {};
  environment.gui.targets = [&places](const payload::FileTargets &targets) { places = targets.places; };
  deskflow::server::ServerFileTransferGlue glue(fixture.events(), deskflow::test::kPrimaryName, std::move(environment));

  // attached to a server: this computer is where the layout has it
  glue.attach(fixture.server());
  QTemporaryDir receive;
  deskflow::filetransfer::FileSettings settings;
  settings.enabled = true;
  settings.receiveDir = receive.path();
  settings.maxSizeMb = 1;
  glue.applySettings(settings);
  glue.requestTargets();
  QCOMPARE(line(places), std::string("S:0,0 self"));

  // A connected legacy peer is not a transfer target, but it is not offline either.
  fixture.disconnectPeer(deskflow::test::Peer::B);
  QVERIFY(!fixture.isConnected(deskflow::test::Peer::B));
  QVERIFY(fixture.isConnected(deskflow::test::Peer::A));
  glue.requestTargets();
  QCOMPARE(line(places), std::string("S:0,0 self B:0,1"));

  // detached, there is no layout to read
  glue.detach();
  places.clear();
  glue.requestTargets();
  QVERIFY(places.isEmpty());
}

QTEST_MAIN(ServerFileLayoutTests)
#include "ServerFileLayoutTests.moc"
