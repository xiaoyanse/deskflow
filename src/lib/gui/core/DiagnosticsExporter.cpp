/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/DiagnosticsExporter.h"

#include "common/Constants.h"
#include "common/VersionInfo.h"

#include <QCoreApplication>
#include <QMetaEnum>
#include <QRegularExpression>
#include <QSysInfo>
#include <QVariant>

namespace deskflow::gui {

namespace {

// The report is read by people, so its fixed headings follow the interface language.
QString tr(const char *text)
{
  return QCoreApplication::translate("DiagnosticsExporter", text);
}

const auto kHomePlaceholder = QStringLiteral("<home>");
const auto kUserPlaceholder = QStringLiteral("<user>");

QString enumKey(const QMetaEnum &metaEnum, int value)
{
  const auto key = metaEnum.valueToKey(value);
  return key ? QString::fromLatin1(key) : QStringLiteral("?");
}

QString modeKey(Settings::CoreMode mode)
{
  const auto metaEnum = QMetaEnum::fromType<Settings::CoreMode>();
  return enumKey(metaEnum, static_cast<int>(mode));
}

/**
 * @brief replacePath swaps both slash styles of the home folder for the placeholder.
 */
void replacePath(QString &text, const QString &path)
{
  if (path.isEmpty()) {
    return;
  }
  auto swapped = path;
  swapped.replace('\\', '/').replace('/', '\\');
  for (const auto &form : {path, swapped}) {
    text.replace(form, kHomePlaceholder, Qt::CaseInsensitive);
  }
}

} // namespace

QStringList diagnosticsSettingKeys()
{
  return {Settings::Core::ProcessMode, Settings::Core::Port, Settings::Core::Interface, Settings::Client::RemoteHost,
          Settings::Client::DynamicConnectionRetry, Settings::Security::TlsEnabled, Settings::Log::Level,
          Settings::Log::ToFile, Settings::Server::ExternalConfig, Settings::Server::Protocol};
}

QString redactText(const QString &text, const QString &homePath, const QString &userName)
{
  QString out = text;
  replacePath(out, homePath);

  // Logs written on another machine may name a home folder that is not the current one.
  if (!userName.isEmpty()) {
    const auto pattern =
        QStringLiteral(R"((/Users/|/home/|\\Users\\)%1(?![\w.\-]))").arg(QRegularExpression::escape(userName));
    const auto userInPath = QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption);
    out.replace(userInPath, QStringLiteral("\\1") + kUserPlaceholder);
  }
  return out;
}

QString buildDiagnosticsReport(const DiagnosticsInput &input)
{
  const auto redact = [&](const QString &text) { return redactText(text, input.homePath, input.userName); };
  const auto &c = input.connection;

  QString status;
  if (c.mode == Settings::CoreMode::None) {
    status = QStringLiteral("no mode selected");
  } else if (c.processState != deskflow::core::ProcessState::Started) {
    status = QStringLiteral("core not running");
  } else {
    status = QStringLiteral("connection state: ") +
             enumKey(QMetaEnum::fromType<deskflow::core::ConnectionState>(), static_cast<int>(c.connectionState));
  }

  QStringList lines;
  lines << tr("%1 diagnostics").arg(kAppName);
  lines << tr("Version: %1 (%2), Qt %3")
               .arg(input.version, input.versionSha, QString::fromLatin1(qVersion()));
  lines << tr("OS: %1, kernel %2, %3")
              .arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture());
  lines << QString();
  lines << tr("Mode: %1").arg(modeKey(c.mode));
  lines << tr("Status: %1").arg(redact(status));
  lines << tr("Peer address: %1").arg(redact(c.peerAddress));
  lines << tr("Peer fingerprint: %1").arg(redact(c.peerFingerprint));
  const auto encryption = c.encrypted ? tr("enabled (%1)").arg(redact(c.tlsVersion)) : tr("off");
  lines << tr("Encryption: %1").arg(encryption);
  lines << tr("Connected clients: %1").arg(redact(c.serverClients.join(", ")));
  lines << tr("Retry in: %1 s").arg(c.retryInSeconds);
  lines << tr("Last failure: %1").arg(redact(c.lastFailure));
  lines << tr("Local addresses: %1").arg(redact(c.localAddresses.join(", ")));
  lines << QString();
  lines << tr("Settings:");
  for (const auto &key : diagnosticsSettingKeys()) {
    lines << QStringLiteral("  %1 = %2").arg(key, redact(input.setting ? input.setting(key).toString() : QString()));
  }
  lines << QString();
  lines << tr("Recent log (last %1 lines):").arg(input.logLines.size());
  for (const auto &line : input.logLines) {
    lines << redact(line);
  }

  return lines.join('\n') + '\n';
}

} // namespace deskflow::gui
