/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */
#include "gui/MainWindow.h"
#include "gui/config/ServerConfig.h"
#include "gui/dialogs/SettingsDialog.h"
#include "common/Settings.h"
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QPushButton>
#include <QSettings>
#include <QTest>
namespace {
QCheckBox *pasteCheckBox(SettingsDialog &dialog)
{
  return dialog.findChild<QCheckBox *>(QStringLiteral("cbPasteFetchFiles"));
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
QVariant storedInFile(const QString &settingsFile, const QString &key)
{
  const QSettings raw(settingsFile, QSettings::IniFormat);
  return raw.value(key);
}
} // namespace
class SettingsDialogPasteTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void init();
  void defaults_pasteIsOffAndTheKeyIsKnown();
  void dialog_showsTheDefaultOff();
  void settings_areSavedToTheFile();
  void savedSettings_showAfterTheDialogIsOpenedAgain();
  void checkbox_followsTheMasterSwitch();
  void pasteChange_needsRestartOnlyWhenTheValueChanges();
private:
  inline static const QString m_settingsPathTemp = QStringLiteral("tmp/test");
  inline static const QString m_settingsFile = QStringLiteral("%1/Deskflow.conf").arg(m_settingsPathTemp);
  inline static const QString m_stateFile = QStringLiteral("%1/Deskflow.state").arg(m_settingsPathTemp);
};
void SettingsDialogPasteTests::init()
{
  Settings::setSettingsFile(m_settingsFile);
  Settings::setStateFile(m_stateFile);
  Settings::restoreDefaultSettings();
}
void SettingsDialogPasteTests::defaults_pasteIsOffAndTheKeyIsKnown()
{
  QCOMPARE(Settings::defaultValue(Settings::FileTransfer::PasteEnabled).toBool(), false);
  QCOMPARE(Settings::value(Settings::FileTransfer::PasteEnabled).toBool(), false);
  // the key is known to the settings, so a value set on it is kept
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);
  QCOMPARE(Settings::value(Settings::FileTransfer::PasteEnabled).toBool(), true);
  QVERIFY(Settings::validKeys().contains(Settings::FileTransfer::PasteEnabled));
}
void SettingsDialogPasteTests::dialog_showsTheDefaultOff()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  auto *checkbox = pasteCheckBox(dialog);
  QVERIFY(checkbox);
  QCOMPARE(checkbox->isChecked(), false);
}
void SettingsDialogPasteTests::settings_areSavedToTheFile()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  auto *group = dialog.findChild<QGroupBox *>(QStringLiteral("groupFileTransfer"));
  QVERIFY(group);
  group->setChecked(true);
  pasteCheckBox(dialog)->setChecked(true);
  clickButton(dialog, QDialogButtonBox::Save);
  QCOMPARE(Settings::value(Settings::FileTransfer::PasteEnabled).toBool(), true);
  // written through, not only held in memory: this is what a restart reads
  QCOMPARE(storedInFile(m_settingsFile, Settings::FileTransfer::PasteEnabled).toBool(), true);
}
void SettingsDialogPasteTests::savedSettings_showAfterTheDialogIsOpenedAgain()
{
  Settings::setValue(Settings::FileTransfer::Enabled, true);
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);
  // a new dialog stands for a restart: it shows what was saved before
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  QCOMPARE(dialog.findChild<QGroupBox *>(QStringLiteral("groupFileTransfer"))->isChecked(), true);
  QCOMPARE(pasteCheckBox(dialog)->isChecked(), true);
}
void SettingsDialogPasteTests::checkbox_followsTheMasterSwitch()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  auto *group = dialog.findChild<QGroupBox *>(QStringLiteral("groupFileTransfer"));
  QVERIFY(group);
  // off: the options under the master switch do nothing, so they are disabled
  QCOMPARE(pasteCheckBox(dialog)->isEnabled(), false);
  group->setChecked(true);
  QCOMPARE(pasteCheckBox(dialog)->isEnabled(), true);
  group->setChecked(false);
  QCOMPARE(pasteCheckBox(dialog)->isEnabled(), false);
}
void SettingsDialogPasteTests::pasteChange_needsRestartOnlyWhenTheValueChanges()
{
  QCOMPARE(MainWindow::pasteChangeNeedsRestart(false, false), false);
  QCOMPARE(MainWindow::pasteChangeNeedsRestart(false, true), true);
  QCOMPARE(MainWindow::pasteChangeNeedsRestart(true, false), true);
  QCOMPARE(MainWindow::pasteChangeNeedsRestart(true, true), false);
}
QTEST_MAIN(SettingsDialogPasteTests)
#include "SettingsDialogPasteTests.moc"
