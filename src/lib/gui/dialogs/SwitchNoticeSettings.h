/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

namespace Ui {
class SettingsDialog;
}

namespace deskflow::gui {

/**
 * @file SwitchNoticeSettings.h
 * @brief The switch notice controls of the settings dialog, kept out of the
 *        dialog class itself so the dialog only calls one line per step.
 *
 * The group box of the dialog is the on and off setting; its controls are
 * enabled only while the group is checked.
 */
void initSwitchNoticeSettings(Ui::SettingsDialog &ui);
void loadSwitchNoticeSettings(const Ui::SettingsDialog &ui);
void saveSwitchNoticeSettings(const Ui::SettingsDialog &ui);
bool switchNoticeSettingsModified(const Ui::SettingsDialog &ui);
bool switchNoticeSettingsDefault(const Ui::SettingsDialog &ui);
void resetSwitchNoticeSettings(Ui::SettingsDialog &ui);

} // namespace deskflow::gui
