/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/config/ServerConfig.h"
#include "gui/dialogs/SettingsDialog.h"

#include "common/Settings.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QSettings>
#include <QTest>

namespace {

using deskflow::gui::SettingsDialog;

QCheckBox *bidirectionalCheckBox(SettingsDialog &dialog)
{
  return dialog.findChild<QCheckBox *>(QStringLiteral("cbBidirectionalControl"));
}

void clickButton(SettingsDialog &dialog, QDialogButtonBox::StandardButton which)
{
  // the save, cancel and defaults buttons live in the button box of the dialog
  const auto buttons = dialog.findChildren<QDialogButtonBox *>();
  QCOMPARE(buttons.size(), 1);
  const auto button = buttons.constFirst()->button(which);
  QVERIFY(button);
  button->click();
}

bool storedInFile(const QString &settingsFile)
{
  const QSettings raw(settingsFile, QSettings::IniFormat);
  return raw.value(Settings::Core::BidirectionalControl).toBool();
}

} // namespace

class SettingsDialogBidirectionalTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();
  // Tests are run in order top to bottom
  void control_isOffByDefault();
  void control_isSavedWhenChecked();
  void control_isClearedWhenUnchecked();
  void control_followsTheSettingsFile();
  void control_isNotSavedOnCancel();

private:
  inline static const QString m_settingsPathTemp = QStringLiteral("tmp/test");
  inline static const QString m_settingsFile = QStringLiteral("%1/Deskflow.conf").arg(m_settingsPathTemp);
  inline static const QString m_stateFile = QStringLiteral("%1/Deskflow.state").arg(m_settingsPathTemp);
};

void SettingsDialogBidirectionalTests::init()
{
  Settings::setSettingsFile(m_settingsFile);
  Settings::setStateFile(m_stateFile);
  Settings::restoreDefaultSettings();
}

void SettingsDialogBidirectionalTests::control_isOffByDefault()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);

  const auto checkBox = bidirectionalCheckBox(dialog);
  QCOMPARE(checkBox->isChecked(), false);
  QCOMPARE(Settings::defaultValue(Settings::Core::BidirectionalControl).toBool(), false);
  QCOMPARE(Settings::value(Settings::Core::BidirectionalControl).toBool(), false);
}

void SettingsDialogBidirectionalTests::control_isSavedWhenChecked()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  auto checkBox = bidirectionalCheckBox(dialog);
  QVERIFY(checkBox);
  checkBox->setChecked(true);
  clickButton(dialog, QDialogButtonBox::Save);

  QCOMPARE(Settings::value(Settings::Core::BidirectionalControl).toBool(), true);
  QCOMPARE(storedInFile(m_settingsFile), true);
}

void SettingsDialogBidirectionalTests::control_isClearedWhenUnchecked()
{
  // the previous test saved the setting as on
  QCOMPARE(Settings::value(Settings::Core::BidirectionalControl).toBool(), true);

  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  const auto checkBox = bidirectionalCheckBox(dialog);
  QCOMPARE(checkBox->isChecked(), true);
  checkBox->setChecked(false);
  clickButton(dialog, QDialogButtonBox::Save);

  QCOMPARE(Settings::value(Settings::Core::BidirectionalControl).toBool(), false);
  QCOMPARE(storedInFile(m_settingsFile), false);
}

void SettingsDialogBidirectionalTests::control_followsTheSettingsFile()
{
  // the dialog is opened again after every save, so it must show what the file holds
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  {
    ServerConfig serverConfig;
    SettingsDialog dialog(nullptr, serverConfig);
    auto checkBox = bidirectionalCheckBox(dialog);
    QVERIFY(checkBox);
    QCOMPARE(checkBox->isChecked(), true);
  }

  Settings::setValue(Settings::Core::BidirectionalControl, false);
  {
    ServerConfig serverConfig;
    SettingsDialog dialog(nullptr, serverConfig);
    auto checkBox = bidirectionalCheckBox(dialog);
    QVERIFY(checkBox);
    QCOMPARE(checkBox->isChecked(), false);
  }

  // restoring the defaults in the dialog turns the control off as well
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  {
    ServerConfig serverConfig;
    SettingsDialog dialog(nullptr, serverConfig);
    clickButton(dialog, QDialogButtonBox::RestoreDefaults);
    auto checkBox = bidirectionalCheckBox(dialog);
    QVERIFY(checkBox);
    QCOMPARE(checkBox->isChecked(), false);
  }
}

void SettingsDialogBidirectionalTests::control_isNotSavedOnCancel()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  auto checkBox = bidirectionalCheckBox(dialog);
  QVERIFY(checkBox);
  checkBox->setChecked(true);
  clickButton(dialog, QDialogButtonBox::Cancel);

  QCOMPARE(Settings::value(Settings::Core::BidirectionalControl).toBool(), false);
}

QTEST_MAIN(SettingsDialogBidirectionalTests)

#include "SettingsDialogBidirectionalTests.moc"
