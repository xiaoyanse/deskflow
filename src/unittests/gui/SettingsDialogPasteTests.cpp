/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */
#include "gui/MainWindow.h"
#include "gui/config/ServerConfig.h"
#include "gui/dialogs/SettingsDialog.h"
#include "common/Settings.h"
#include "deskflow/clipboardpaste/PasteFetchSupport.h"
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QTest>
namespace {
//! The two answers the platform gives; the tests do not depend on where they run
bool supportedHere()
{
  return true;
}
bool notSupportedHere()
{
  return false;
}
QCheckBox *pasteCheckBox(SettingsDialog &dialog)
{
  return dialog.findChild<QCheckBox *>(QStringLiteral("cbPasteFetchFiles"));
}
QLabel *pasteHint(SettingsDialog &dialog)
{
  return dialog.findChild<QLabel *>(QStringLiteral("lblPasteFetchHint"));
}
QGroupBox *transferGroup(SettingsDialog &dialog)
{
  return dialog.findChild<QGroupBox *>(QStringLiteral("groupFileTransfer"));
}
//! A button of the box that holds save, cancel and defaults; null when there is none
QPushButton *dialogButton(SettingsDialog &dialog, QDialogButtonBox::StandardButton which)
{
  const auto buttons = dialog.findChildren<QDialogButtonBox *>();
  if (buttons.size() != 1) {
    return nullptr;
  }
  return buttons.constFirst()->button(which);
}
bool buttonEnabled(SettingsDialog &dialog, QDialogButtonBox::StandardButton which)
{
  // the tests that read this first check that the button is there
  const auto button = dialogButton(dialog, which);
  return button != nullptr && button->isEnabled();
}
void clickButton(SettingsDialog &dialog, QDialogButtonBox::StandardButton which)
{
  const auto button = dialogButton(dialog, which);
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
  void platformAnswer_isTheOneTheCoreIsBuiltWith();
  void supported_showsTheCheckBoxAndTheHint();
  void supported_showsTheDefaultOff();
  void supported_settingsAreSavedToTheFile();
  void supported_savedSettingsShowAfterTheDialogIsOpenedAgain();
  void supported_checkboxFollowsTheMasterSwitch();
  void supported_storedOnIsNotTheDefault();
  void unsupported_hidesTheCheckBoxAndTheHint();
  void unsupported_storedOnStaysHidden();
  void unsupported_hiddenKeyTakesNoPartInModifiedOrDefault();
  void unsupported_hiddenKeyIsLeftAsStoredOnSave();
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
void SettingsDialogPasteTests::platformAnswer_isTheOneTheCoreIsBuiltWith()
{
  // the file list reader and the safe opener are both needed, and nothing else is asked
  // the two macros are not names, so they are written without one
  QCOMPARE(
      deskflow::clipboardpaste::kPasteFetchSupported, DESKFLOW_PASTE_FILE_LIST_READER && DESKFLOW_PASTE_FILE_OPENER
  );
}
void SettingsDialogPasteTests::supported_showsTheCheckBoxAndTheHint()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, supportedHere);
  auto *checkbox = pasteCheckBox(dialog);
  auto *hint = pasteHint(dialog);
  QVERIFY(checkbox);
  QVERIFY(hint);
  QCOMPARE(checkbox->isHidden(), false);
  QCOMPARE(hint->isHidden(), false);
}
void SettingsDialogPasteTests::supported_showsTheDefaultOff()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, supportedHere);
  QCOMPARE(pasteCheckBox(dialog)->isChecked(), false);
}
void SettingsDialogPasteTests::supported_settingsAreSavedToTheFile()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, supportedHere);
  transferGroup(dialog)->setChecked(true);
  pasteCheckBox(dialog)->setChecked(true);
  QVERIFY(dialogButton(dialog, QDialogButtonBox::Save));
  clickButton(dialog, QDialogButtonBox::Save);
  QCOMPARE(Settings::value(Settings::FileTransfer::PasteEnabled).toBool(), true);
  // written through, not only held in memory: this is what a restart reads
  QCOMPARE(storedInFile(m_settingsFile, Settings::FileTransfer::PasteEnabled).toBool(), true);
}
void SettingsDialogPasteTests::supported_savedSettingsShowAfterTheDialogIsOpenedAgain()
{
  Settings::setValue(Settings::FileTransfer::Enabled, true);
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);
  // a new dialog stands for a restart: it shows what was saved before
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, supportedHere);
  QCOMPARE(transferGroup(dialog)->isChecked(), true);
  QCOMPARE(pasteCheckBox(dialog)->isChecked(), true);
}
void SettingsDialogPasteTests::supported_checkboxFollowsTheMasterSwitch()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, supportedHere);
  auto *group = transferGroup(dialog);
  QVERIFY(group);
  // off: the options under the master switch do nothing, so they are disabled
  QCOMPARE(pasteCheckBox(dialog)->isEnabled(), false);
  group->setChecked(true);
  QCOMPARE(pasteCheckBox(dialog)->isEnabled(), true);
  group->setChecked(false);
  QCOMPARE(pasteCheckBox(dialog)->isEnabled(), false);
}
void SettingsDialogPasteTests::supported_storedOnIsNotTheDefault()
{
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, supportedHere);
  // shown: the stored on differs from the default, so defaults can be asked for
  QCOMPARE(pasteCheckBox(dialog)->isChecked(), true);
  QVERIFY(dialogButton(dialog, QDialogButtonBox::RestoreDefaults));
  QCOMPARE(buttonEnabled(dialog, QDialogButtonBox::RestoreDefaults), true);
}
void SettingsDialogPasteTests::unsupported_hidesTheCheckBoxAndTheHint()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, notSupportedHere);
  auto *checkbox = pasteCheckBox(dialog);
  auto *hint = pasteHint(dialog);
  QVERIFY(checkbox);
  QVERIFY(hint);
  // hidden, not greyed out: there is nothing here that could work
  QCOMPARE(checkbox->isHidden(), true);
  QCOMPARE(hint->isHidden(), true);
}
void SettingsDialogPasteTests::unsupported_storedOnStaysHidden()
{
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, notSupportedHere);
  QCOMPARE(pasteCheckBox(dialog)->isHidden(), true);
  QCOMPARE(pasteHint(dialog)->isHidden(), true);
}
void SettingsDialogPasteTests::unsupported_hiddenKeyTakesNoPartInModifiedOrDefault()
{
  // the buttons with the key off: whatever they say, the hidden key must not change it
  bool saveEnabledWithKeyOff = true;
  bool defaultsEnabledWithKeyOff = false;
  {
    ServerConfig serverConfig;
    SettingsDialog dialog(nullptr, serverConfig, notSupportedHere);
    QVERIFY(dialogButton(dialog, QDialogButtonBox::Save));
    QVERIFY(dialogButton(dialog, QDialogButtonBox::RestoreDefaults));
    saveEnabledWithKeyOff = buttonEnabled(dialog, QDialogButtonBox::Save);
    defaultsEnabledWithKeyOff = buttonEnabled(dialog, QDialogButtonBox::RestoreDefaults);
  }
  // a key that is on, on a platform where it cannot work
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, notSupportedHere);
  QVERIFY(dialogButton(dialog, QDialogButtonBox::Save));
  QVERIFY(dialogButton(dialog, QDialogButtonBox::RestoreDefaults));
  QCOMPARE(buttonEnabled(dialog, QDialogButtonBox::Save), saveEnabledWithKeyOff);
  QCOMPARE(buttonEnabled(dialog, QDialogButtonBox::RestoreDefaults), defaultsEnabledWithKeyOff);
  // a change behind the curtain is no change
  pasteCheckBox(dialog)->setChecked(false);
  QCOMPARE(buttonEnabled(dialog, QDialogButtonBox::Save), saveEnabledWithKeyOff);
  QCOMPARE(buttonEnabled(dialog, QDialogButtonBox::RestoreDefaults), defaultsEnabledWithKeyOff);
}
void SettingsDialogPasteTests::unsupported_hiddenKeyIsLeftAsStoredOnSave()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig, notSupportedHere);
  transferGroup(dialog)->setChecked(true);
  pasteCheckBox(dialog)->setChecked(true);
  QVERIFY(dialogButton(dialog, QDialogButtonBox::Save));
  clickButton(dialog, QDialogButtonBox::Save);
  // what is hidden is not saved: the key keeps what it held
  QCOMPARE(Settings::value(Settings::FileTransfer::PasteEnabled).toBool(), false);
  QVERIFY(!storedInFile(m_settingsFile, Settings::FileTransfer::PasteEnabled).toBool());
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
