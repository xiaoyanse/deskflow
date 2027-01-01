/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/Enums.h"
#include "common/Settings.h"

#include <QString>
#include <QStringList>

#include <functional>

namespace deskflow::gui {

/**
 * @brief kDiagnosticsLogLines is how many recent log lines the report carries.
 */
constexpr int kDiagnosticsLogLines = 200;

/**
 * @brief ConnectionSnapshot is what the connection panel shows at one moment.
 */
struct ConnectionSnapshot {
  Settings::CoreMode mode = Settings::CoreMode::None;
  deskflow::core::ProcessState processState = deskflow::core::ProcessState::Stopped;
  deskflow::core::ConnectionState connectionState = deskflow::core::ConnectionState::Disconnected;
  QString peerAddress;
  QString peerFingerprint;
  bool encrypted = false;
  QString tlsVersion;
  QStringList serverClients;
  int retryInSeconds = 0;
  QString lastFailure;
  QStringList localAddresses;
};

/**
 * @brief DiagnosticsInput is everything the report is built from; settings are read through a
 *        function so only whitelisted keys are ever requested.
 */
struct DiagnosticsInput {
  ConnectionSnapshot connection;
  QStringList logLines;
  std::function<QVariant(const QString &key)> setting;
  QString homePath;
  QString userName;
  QString version;
  QString versionSha;
};

/**
 * @brief diagnosticsSettingKeys lists the only settings the report may contain.
 */
QStringList diagnosticsSettingKeys();

/**
 * @brief redactText replaces the home folder and the user name in paths and log lines.
 */
QString redactText(const QString &text, const QString &homePath, const QString &userName);

/**
 * @brief buildDiagnosticsReport renders the plain text report.
 */
QString buildDiagnosticsReport(const DiagnosticsInput &input);

} // namespace deskflow::gui
