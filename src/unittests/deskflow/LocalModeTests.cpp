/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/Computer.h"

#include <QTest>

namespace {

using deskflow::Computer;

// Every mode but Off makes a secondary computer watch its jump zone.
constexpr LocalMode kLocalModes[] = {LocalMode::Watch, LocalMode::Relay, LocalMode::Suppress};

} // namespace

class LocalModeTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void usesJumpZone_primary_alwaysUsesZone();
  void usesJumpZone_secondaryOff_noZone();
  void usesJumpZone_secondaryNotOff_usesZone();
};

void LocalModeTests::usesJumpZone_primary_alwaysUsesZone()
{
  QVERIFY(Computer::usesJumpZone(true, LocalMode::Off));

  for (const auto mode : kLocalModes) {
    QVERIFY(Computer::usesJumpZone(true, mode));
  }
}

void LocalModeTests::usesJumpZone_secondaryOff_noZone()
{
  QVERIFY(!Computer::usesJumpZone(false, LocalMode::Off));
}

void LocalModeTests::usesJumpZone_secondaryNotOff_usesZone()
{
  for (const auto mode : kLocalModes) {
    QVERIFY(Computer::usesJumpZone(false, mode));
  }
}

QTEST_GUILESS_MAIN(LocalModeTests)
#include "LocalModeTests.moc"
