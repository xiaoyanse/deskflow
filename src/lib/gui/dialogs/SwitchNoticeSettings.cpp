/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "SwitchNoticeSettings.h"

#include "common/Settings.h"
#include "ui_SettingsDialog.h"

#include <QCheckBox>
#include <QGroupBox>
#include <QSpinBox>
#include <QVariant>

namespace deskflow::gui {

namespace {

// bounds of the hold time in seconds; the controller bounds the value it reads the same way
constexpr int kDurationMinSeconds = 1;
constexpr int kDurationMaxSeconds = 10;

/**
 * @brief NoticeSettings is the four settings as the dialog shows them; the dialog
 *        and the settings file are compared through it.
 */
struct NoticeSettings
{
  bool enabled;
  int durationSeconds;
  bool sound;
  bool showName;

  bool operator==(const NoticeSettings &) const = default;
};

NoticeSettings dialogSettings(const Ui::SettingsDialog &ui)
{
  return {
      ui.groupSwitchNotice->isChecked(), ui.sbSwitchNoticeDuration->value(), ui.cbSwitchNoticeSound->isChecked(),
      ui.cbSwitchNoticeShowName->isChecked()
  };
}

template <typename Read> NoticeSettings storedSettings(Read read)
{
  return {
      read(Settings::Gui::SwitchNoticeEnabled).toBool(), read(Settings::Gui::SwitchNoticeDurationSeconds).toInt(),
      read(Settings::Gui::SwitchNoticeSound).toBool(), read(Settings::Gui::SwitchNoticeShowName).toBool()
  };
}

// a checkable group box does not enable and disable its controls by itself
void setControlsEnabled(Ui::SettingsDialog &ui, bool on)
{
  ui.cbSwitchNoticeSound->setEnabled(on);
  ui.cbSwitchNoticeShowName->setEnabled(on);
  ui.lblSwitchNoticeDuration->setEnabled(on);
  ui.sbSwitchNoticeDuration->setEnabled(on);
}

} // namespace

void initSwitchNoticeSettings(Ui::SettingsDialog &ui)
{
  ui.sbSwitchNoticeDuration->setRange(kDurationMinSeconds, kDurationMaxSeconds);

  QObject::connect(ui.groupSwitchNotice, &QGroupBox::toggled, ui.groupSwitchNotice, [&ui](bool on) {
    setControlsEnabled(ui, on);
  });
  setControlsEnabled(ui, ui.groupSwitchNotice->isChecked());
}

void loadSwitchNoticeSettings(const Ui::SettingsDialog &ui)
{
  const auto stored = storedSettings(Settings::value);
  ui.groupSwitchNotice->setChecked(stored.enabled);
  ui.sbSwitchNoticeDuration->setValue(stored.durationSeconds);
  ui.cbSwitchNoticeSound->setChecked(stored.sound);
  ui.cbSwitchNoticeShowName->setChecked(stored.showName);
}

void saveSwitchNoticeSettings(const Ui::SettingsDialog &ui)
{
  Settings::setValue(Settings::Gui::SwitchNoticeEnabled, ui.groupSwitchNotice->isChecked());
  Settings::setValue(Settings::Gui::SwitchNoticeDurationSeconds, ui.sbSwitchNoticeDuration->value());
  Settings::setValue(Settings::Gui::SwitchNoticeSound, ui.cbSwitchNoticeSound->isChecked());
  Settings::setValue(Settings::Gui::SwitchNoticeShowName, ui.cbSwitchNoticeShowName->isChecked());
}

bool switchNoticeSettingsModified(const Ui::SettingsDialog &ui)
{
  return dialogSettings(ui) != storedSettings(Settings::value);
}

bool switchNoticeSettingsDefault(const Ui::SettingsDialog &ui)
{
  return dialogSettings(ui) == storedSettings(Settings::defaultValue);
}

void resetSwitchNoticeSettings(Ui::SettingsDialog &ui)
{
  // written through the dialog so the controls follow the on and off setting
  ui.groupSwitchNotice->setChecked(Settings::defaultValue(Settings::Gui::SwitchNoticeEnabled).toBool());
  ui.sbSwitchNoticeDuration->setValue(Settings::defaultValue(Settings::Gui::SwitchNoticeDurationSeconds).toInt());
  ui.cbSwitchNoticeSound->setChecked(Settings::defaultValue(Settings::Gui::SwitchNoticeSound).toBool());
  ui.cbSwitchNoticeShowName->setChecked(Settings::defaultValue(Settings::Gui::SwitchNoticeShowName).toBool());
}

} // namespace deskflow::gui
