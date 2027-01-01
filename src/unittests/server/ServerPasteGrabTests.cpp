/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

//! When the server has the platform watch the paste keys of the local user.

#include "FakeAppUtil.h"
#include "FakePlatformComputer.h"
#include "RealServerFixture.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/filetransfer/FileSettings.h"
#include "server/Server.h"
#include "server/ServerFileTransferGlue.h"

#include <QTemporaryDir>
#include <QTest>

namespace {

using deskflow::test::kPrimaryName;
using deskflow::test::RealServerFixture;
namespace paste = deskflow::clipboardpaste;

//! The width of A, right of S
constexpr int32_t kPeerAWidth = 1024;
//! The shape of S
constexpr int32_t kPrimaryWidth = 1920;
constexpr int32_t kPrimaryHeight = 1080;

//! True while the platform is asked to watch the paste keys
bool s_held = false;

//! The platform of the primary computer, as the fixture wants it: the one call
//! that is under test is recorded.
class GrabPlatform : public deskflow::test::FakePlatformComputer
{
public:
  GrabPlatform() : FakePlatformComputer(nullptr) {}
  void setPasteKeyGrab(bool enable) override { s_held = enable; }
};

//! Puts the cursor on A, which is right of S.
void switchToA(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
}

class ServerPasteGrabTests : public QObject
{
  Q_OBJECT

private:
  deskflow::test::FakeAppUtil m_appUtil; // before anything that asks the app
  Arch m_arch;
  Log m_log;

  //! A server whose paste is told to a manager, as the product wires it.
  RealServerFixture::Options wiredOptions()
  {
    RealServerFixture::Options options;
    options.primaryPlatform = new GrabPlatform();
    return options;
  }

  void wire(RealServerFixture &fixture)
  {
    paste::setEnabled(true);
    fixture.server().setPasteKeyObserver([](KeyID, KeyModifierMask, bool) {});
  }

private Q_SLOTS:
  void initTestCase();
  void cleanup();

  void pasteOn_withSomeoneToTell_watchesTheKeys();
  void nobodyToTell_watchesNothing();
  void pasteOff_watchesNothing();
  void cursorOnASecondary_watchesNothing_andBackOnThisComputerAgain();

  // the switches, put by the settings while this computer has its own keyboard
  void settings_pasteTurnedOn_watchesTheKeys();
  void settings_pasteTurnedOff_watchesNothing();
};

void ServerPasteGrabTests::initTestCase()
{
  paste::setEnabled(false);
}

void ServerPasteGrabTests::cleanup()
{
  paste::setEnabled(false);
  s_held = false;
}

void ServerPasteGrabTests::pasteOn_withSomeoneToTell_watchesTheKeys()
{
  RealServerFixture fixture(wiredOptions());
  wire(fixture);

  QVERIFY(s_held);
}

void ServerPasteGrabTests::nobodyToTell_watchesNothing()
{
  RealServerFixture fixture(wiredOptions());
  wire(fixture);
  QVERIFY(s_held);

  fixture.server().setPasteKeyObserver(nullptr);

  QVERIFY(!s_held);
}

void ServerPasteGrabTests::pasteOff_watchesNothing()
{
  RealServerFixture fixture(wiredOptions());
  paste::setEnabled(false);
  fixture.server().setPasteKeyObserver([](KeyID, KeyModifierMask, bool) {});
  QVERIFY(!s_held);

  paste::setEnabled(true);
  wire(fixture);
  QVERIFY(s_held);

  // the switch is read when the position changes: off is put in effect on the way out
  paste::setEnabled(false);
  switchToA(fixture);
  QVERIFY(!s_held);
}

void ServerPasteGrabTests::cursorOnASecondary_watchesNothing_andBackOnThisComputerAgain()
{
  RealServerFixture fixture(wiredOptions());
  wire(fixture);
  QVERIFY(s_held);
  QCOMPARE(fixture.activeComputer(), std::string(kPrimaryName));

  switchToA(fixture);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QVERIFY(!s_held);

  // A walks its cursor home to S
  QVERIFY(fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QCOMPARE(fixture.activeComputer(), std::string(kPrimaryName));
  QVERIFY(s_held);
}

void ServerPasteGrabTests::settings_pasteTurnedOn_watchesTheKeys()
{
  RealServerFixture fixture(wiredOptions());
  QTemporaryDir receive;
  deskflow::server::ServerFileTransferGlue glue(fixture.events(), kPrimaryName);
  glue.attach(fixture.server());
  // the cursor stays on this computer the whole time
  QVERIFY(!s_held);

  deskflow::filetransfer::FileSettings settings;
  settings.enabled = true;
  settings.pasteEnabled = true;
  settings.receiveDir = receive.path();
  settings.maxSizeMb = 1;
  glue.applySettings(settings);

  QVERIFY(s_held);
}

void ServerPasteGrabTests::settings_pasteTurnedOff_watchesNothing()
{
  RealServerFixture fixture(wiredOptions());
  QTemporaryDir receive;
  deskflow::server::ServerFileTransferGlue glue(fixture.events(), kPrimaryName);
  glue.attach(fixture.server());
  deskflow::filetransfer::FileSettings settings;
  settings.enabled = true;
  settings.pasteEnabled = true;
  settings.receiveDir = receive.path();
  settings.maxSizeMb = 1;
  glue.applySettings(settings);
  QVERIFY(s_held);

  // the user turns the paste off in the settings, without leaving the computer
  settings.pasteEnabled = false;
  glue.applySettings(settings);

  QVERIFY(!s_held);
}

} // namespace

QTEST_GUILESS_MAIN(ServerPasteGrabTests)
#include "ServerPasteGrabTests.moc"
