/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "client/FileTransferCoreBinding.h"
#include "client/FileTransferIpcBridge.h"
#include "client/ServerProxy1_10.h"
#include "client/ServerProxy1_11.h"
#include "common/Settings.h"

#include "ClientTestFakes.h"
#include "FileTransferIpcWire.h"
#include "../shared/FileDiskTestUtil.h"

#include <arch/Arch.h>
#include <base/Log.h>

#include <QStringList>
#include <QTest>

#include <string>

using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

namespace client = ::deskflow::client;
namespace payload = ::deskflow::ipc;
using client::FileTransferCoreBinding;

//! testAppUtil is the app util the input module reads through; one per program.
TestAppUtil &testAppUtil()
{
  static TestAppUtil util;
  return util;
}

} // namespace

/**
 * @brief FileTargetQueryTests covers what a request for the target list, as
 *        the drop window sends whenever it is shown, puts on the wire: a
 *        server of 1.11 is asked where the computers are, an older one is
 *        left alone.
 */
class FileTargetQueryTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();

  void guiRequest_asksAServerOf111Once();
  void guiRequest_asksNothingOfAServerOf110();

private:
  // The settings of the run live in a scratch folder, so the client never reads
  // the settings of the user who runs the test. Declared before the slots, so
  // the log, the arch and the folder outlive every harness.
  deskflow::test::TestTempDir m_scratch{QStringLiteral("FileTargetQueryTests")};
  Arch m_arch;
  Log m_log;
};

void FileTargetQueryTests::initTestCase()
{
  m_arch.init();

  // The settings of this run live in a scratch folder of their own, a unique
  // sub-folder of PM_TMP_ROOT that goes away with the test object. They are
  // pointed there before anything touches the settings, so the client never
  // reads or writes the settings of the user who runs the test. The folders
  // of the configuration take the environment variables on platforms that
  // honour them; the files take the explicit path everywhere.
  QVERIFY(m_scratch.isValid());
  qputenv("XDG_CONFIG_HOME", m_scratch.path().toUtf8());
  qputenv("XDG_STATE_HOME", m_scratch.path().toUtf8());
  Settings::setSettingsFile(m_scratch.filePath(QStringLiteral("Deskflow.conf")));
  Settings::setStateFile(m_scratch.filePath(QStringLiteral("Deskflow.state")));
  (void)testAppUtil();
}

void FileTargetQueryTests::guiRequest_asksAServerOf111Once()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);

  // A connection of 1.11 is asked where the computers are as soon as the
  // server is its target.
  ServerProxy1_11 modern(&wire.client, &wire.stream, &wire.events);
  wire.binding->proxyBound(&modern);
  wire.handshake(modern);
  QVERIFY(wire.enable());
  QVERIFY(wire.until([&] { return wire.drain() == std::string(kMsgFFileQuery, 4); }));

  // The GUI asks for the list, as the drop window does whenever it is shown:
  // one query goes out and the list is told again.
  const auto lists = wire.targetLists.size();
  wire.gui.requestFileTargets();
  QVERIFY(wire.until([&] { return wire.drain() == std::string(kMsgFFileQuery, 4); }));
  QVERIFY(wire.until([&] { return wire.targetLists.size() == lists + 1; }));
  for (int round = 0; round < 3; round++) {
    QTest::qWait(kRoundMs);
    wire.pump();
  }
  QCOMPARE(wire.drain(), std::string());
  QCOMPARE(wire.targetLists.size(), lists + 1);

  // What the server answers is told on with the places it carries.
  wire.feed(listWithCellsBytes(0x05, {{0, 8, 8}, {1, 9, 7}, {2, 7, 8}}, {"host", "gamma"}));
  QVERIFY(wire.until([&] { return wire.targetPlaces.back().size() == 3; }));
  QCOMPARE(wire.targetLists.back(), QStringList{QStringLiteral("host")});
}

void FileTargetQueryTests::guiRequest_asksNothingOfAServerOf110()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);

  // A server of 1.10 does not know the query: nothing is sent to it, before
  // and after the GUI asks for the list, which is told all the same.
  wire.ready();
  QVERIFY(wire.enable());
  QCOMPARE(wire.drain(), std::string());

  const auto lists = wire.targetLists.size();
  wire.gui.requestFileTargets();
  QVERIFY(wire.until([&] { return wire.targetLists.size() > lists; }));
  for (int round = 0; round < 3; round++) {
    QTest::qWait(kRoundMs);
    wire.pump();
  }
  QCOMPARE(wire.drain(), std::string());
  QVERIFY(wire.targetPlaces.back().isEmpty());
  QCOMPARE(wire.targetLists.back(), (QStringList{QStringLiteral("host")}));
}

QTEST_GUILESS_MAIN(FileTargetQueryTests)

#include "FileTargetQueryTests.moc"
