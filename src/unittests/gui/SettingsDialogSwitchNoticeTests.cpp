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
#include <QGroupBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTest>

namespace {

QGroupBox *noticeGroup(SettingsDialog &dialog)
{
  return dialog.findChild<QGroupBox *>(QStringLiteral("groupSwitchNotice"));
}

QSpinBox *durationBox(SettingsDialog &dialog)
{
  return dialog.findChild<QSpinBox *>(QStringLiteral("sbSwitchNoticeDuration"));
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

class SettingsDialogSwitchNoticeTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();

  void defaults_areOffTwoSecondsNoSoundAndName();
  void dialog_showsTheDefaults();
  void settings_areSavedToTheFile();
  void savedSettings_showAfterTheDialogIsOpenedAgain();
  void controls_followTheOnAndOffSetting();
  void defaultsButton_restoresTheControls();
  void settings_areNotSavedOnCancel();

private:
  inline static const QString m_settingsPathTemp = QStringLiteral("tmp/test");
  inline static const QString m_settingsFile = QStringLiteral("%1/Deskflow.conf").arg(m_settingsPathTemp);
  inline static const QString m_stateFile = QStringLiteral("%1/Deskflow.state").arg(m_settingsPathTemp);
};

void SettingsDialogSwitchNoticeTests::init()
{
  Settings::setSettingsFile(m_settingsFile);
  Settings::setStateFile(m_stateFile);
  Settings::restoreDefaultSettings();
}

void SettingsDialogSwitchNoticeTests::defaults_areOffTwoSecondsNoSoundAndName()
{
  QCOMPARE(Settings::defaultValue(Settings::Gui::SwitchNoticeEnabled).toBool(), false);
  QCOMPARE(Settings::defaultValue(Settings::Gui::SwitchNoticeDurationSeconds).toInt(), 2);
  QCOMPARE(Settings::defaultValue(Settings::Gui::SwitchNoticeSound).toBool(), false);
  QCOMPARE(Settings::defaultValue(Settings::Gui::SwitchNoticeShowName).toBool(), true);

  // the keys are known to the settings, so a value set on them is kept
  Settings::setValue(Settings::Gui::SwitchNoticeDurationSeconds, 4);
  QCOMPARE(Settings::value(Settings::Gui::SwitchNoticeDurationSeconds).toInt(), 4);
  QVERIFY(Settings::validKeys().contains(Settings::Gui::SwitchNoticeEnabled));
  QVERIFY(Settings::validKeys().contains(Settings::Gui::SwitchNoticeDurationSeconds));
  QVERIFY(Settings::validKeys().contains(Settings::Gui::SwitchNoticeSound));
  QVERIFY(Settings::validKeys().contains(Settings::Gui::SwitchNoticeShowName));
}

void SettingsDialogSwitchNoticeTests::dialog_showsTheDefaults()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);

  auto *group = noticeGroup(dialog);
  QVERIFY(group);
  QCOMPARE(group->isChecked(), false);

  auto *duration = durationBox(dialog);
  QVERIFY(duration);
  QCOMPARE(duration->value(), 2);
  QCOMPARE(duration->minimum(), 1);
  QCOMPARE(duration->maximum(), 10);

  auto *sound = dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeSound"));
  auto *showName = dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeShowName"));
  QVERIFY(sound);
  QVERIFY(showName);
  QCOMPARE(sound->isChecked(), false);
  QCOMPARE(showName->isChecked(), true);
}

void SettingsDialogSwitchNoticeTests::settings_areSavedToTheFile()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  noticeGroup(dialog)->setChecked(true);
  durationBox(dialog)->setValue(5);
  dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeSound"))->setChecked(true);
  dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeShowName"))->setChecked(false);
  clickButton(dialog, QDialogButtonBox::Save);

  QCOMPARE(Settings::value(Settings::Gui::SwitchNoticeEnabled).toBool(), true);
  QCOMPARE(Settings::value(Settings::Gui::SwitchNoticeDurationSeconds).toInt(), 5);
  QCOMPARE(Settings::value(Settings::Gui::SwitchNoticeSound).toBool(), true);
  QCOMPARE(Settings::value(Settings::Gui::SwitchNoticeShowName).toBool(), false);

  // written through, not only held in memory: this is what a restart reads
  QCOMPARE(storedInFile(m_settingsFile, Settings::Gui::SwitchNoticeEnabled).toBool(), true);
  QCOMPARE(storedInFile(m_settingsFile, Settings::Gui::SwitchNoticeDurationSeconds).toInt(), 5);
  QCOMPARE(storedInFile(m_settingsFile, Settings::Gui::SwitchNoticeSound).toBool(), true);
  QCOMPARE(storedInFile(m_settingsFile, Settings::Gui::SwitchNoticeShowName).toBool(), false);
}

void SettingsDialogSwitchNoticeTests::savedSettings_showAfterTheDialogIsOpenedAgain()
{
  Settings::setValue(Settings::Gui::SwitchNoticeEnabled, true);
  Settings::setValue(Settings::Gui::SwitchNoticeDurationSeconds, 7);
  Settings::setValue(Settings::Gui::SwitchNoticeSound, true);
  Settings::setValue(Settings::Gui::SwitchNoticeShowName, false);

  // a new dialog stands for a restart: it shows what was saved before
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);

  QCOMPARE(noticeGroup(dialog)->isChecked(), true);
  QCOMPARE(durationBox(dialog)->value(), 7);
  QCOMPARE(dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeSound"))->isChecked(), true);
  QCOMPARE(dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeShowName"))->isChecked(), false);
}

void SettingsDialogSwitchNoticeTests::controls_followTheOnAndOffSetting()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);

  // off: the options under the switch do nothing, so they are disabled
  QCOMPARE(dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeSound"))->isEnabled(), false);
  QCOMPARE(dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeShowName"))->isEnabled(), false);
  QCOMPARE(durationBox(dialog)->isEnabled(), false);

  noticeGroup(dialog)->setChecked(true);

  QCOMPARE(dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeSound"))->isEnabled(), true);
  QCOMPARE(dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeShowName"))->isEnabled(), true);
  QCOMPARE(durationBox(dialog)->isEnabled(), true);
}

void SettingsDialogSwitchNoticeTests::defaultsButton_restoresTheControls()
{
  Settings::setValue(Settings::Gui::SwitchNoticeEnabled, true);
  Settings::setValue(Settings::Gui::SwitchNoticeDurationSeconds, 7);
  Settings::setValue(Settings::Gui::SwitchNoticeSound, true);
  Settings::setValue(Settings::Gui::SwitchNoticeShowName, false);

  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  clickButton(dialog, QDialogButtonBox::RestoreDefaults);

  QCOMPARE(noticeGroup(dialog)->isChecked(), false);
  QCOMPARE(durationBox(dialog)->value(), 2);
  QCOMPARE(dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeSound"))->isChecked(), false);
  QCOMPARE(dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeShowName"))->isChecked(), true);
  QCOMPARE(dialog.findChild<QCheckBox *>(QStringLiteral("cbSwitchNoticeSound"))->isEnabled(), false);
}

void SettingsDialogSwitchNoticeTests::settings_areNotSavedOnCancel()
{
  ServerConfig serverConfig;
  SettingsDialog dialog(nullptr, serverConfig);
  noticeGroup(dialog)->setChecked(true);
  clickButton(dialog, QDialogButtonBox::Cancel);

  QCOMPARE(Settings::value(Settings::Gui::SwitchNoticeEnabled).toBool(), false);
}

QTEST_MAIN(SettingsDialogSwitchNoticeTests)

#include "SettingsDialogSwitchNoticeTests.moc"
