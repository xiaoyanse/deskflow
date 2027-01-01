/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/ConnectionPanelController.h"

#include "common/VersionInfo.h"
#include "gui/core/AddressChangeReconnect.h"
#include "gui/core/CoreProcess.h"
#include "gui/core/DiagnosticsExporter.h"
#include "gui/core/NetworkMonitor.h"
#include "gui/widgets/ConnectionPanel.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QMessageBox>
#include <QMetaEnum>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextStream>

namespace deskflow::gui {

namespace {

// Log lines with these words are kept as the reason of the last failed connection.
constexpr int kFailureLineLength = 200;

const auto kFailurePattern = QRegularExpression(
    QStringLiteral("connection (?:refused|failed|timed out)|failed to connect|unable to connect"),
    QRegularExpression::CaseInsensitiveOption);

QString refusalText(deskflow::core::ConnectionRefusal reason)
{
  const auto metaEnum = QMetaEnum::fromType<deskflow::core::ConnectionRefusal>();
  const auto key = metaEnum.valueToKey(static_cast<int>(reason));
  return ConnectionPanel::tr("Refused by the peer (%1)")
      .arg(key ? QString::fromLatin1(key) : QStringLiteral("unknown"));
}

} // namespace

ConnectionPanelController::ConnectionPanelController(
    CoreProcess &coreProcess, NetworkMonitor &monitor, ConnectionPanel &panel, QObject *parent)
    : QObject(parent), m_coreProcess{coreProcess}, m_monitor{monitor}, m_panel{panel},
      m_addressChange{new AddressChangeReconnect(this)}
{
  m_restart = [this] { m_coreProcess.restart(); };
  m_monitoring = [this](bool wanted, int intervalMs) {
    m_monitor.stopMonitoring();
    if (wanted) {
      m_monitor.startMonitoring(intervalMs);
    }
  };

  connect(&m_coreProcess, &CoreProcess::processStateChanged, this, [this](auto state) {
    m_panel.setProcessState(state);
    syncMonitoring();
  });
  connect(&m_coreProcess, &CoreProcess::connectionStateChanged, this, [this](auto state) {
    m_panel.setConnectionState(state);
    if (state == deskflow::core::ConnectionState::Disconnected && m_panel.isCoreStarted() &&
        m_panel.lastFailure().isEmpty()) {
      m_panel.setLastFailure(ConnectionPanel::tr("Connection lost"));
    }
  });
  connect(&m_coreProcess, &CoreProcess::secureSocket, this, [this](bool enabled) {
    m_panel.setEncryption(enabled, m_coreProcess.secureSocketVersion());
  });
  connect(&m_coreProcess, &CoreProcess::securityLevelChanged, this, [this](const QString &level) {
    m_panel.setEncryption(true, level);
  });
  connect(&m_coreProcess, &CoreProcess::connectedClientsChanged, this, [this](const QStringList &clients) {
    m_serverClients = clients;
    m_panel.setServerClients(clients);
  });
  connect(&m_coreProcess, &CoreProcess::retryIn, this, [this](int seconds) {
    m_retrySeconds = seconds;
    m_panel.setRetryInSeconds(seconds);
  });
  connect(&m_coreProcess, &CoreProcess::peerFingerprint, &m_panel, &ConnectionPanel::setPeerFingerprint);
  connect(&m_coreProcess, &CoreProcess::connectionRefused, this, &ConnectionPanelController::onConnectionRefused);
  connect(&m_coreProcess, &CoreProcess::logLine, this, &ConnectionPanelController::onLogLine);

  connect(&m_panel, &ConnectionPanel::retryRequested, this, [this] { m_restart(); });
  connect(&m_panel, &ConnectionPanel::exportRequested, this, [this] { exportWithDialog(m_panel.parentWidget()); });

  connect(m_addressChange, &AddressChangeReconnect::reconnectRequested, this, [this] { m_restart(); });
  connect(&m_monitor, &NetworkMonitor::ipAddressesChanged, this, [this](const QStringList &addresses) {
    m_localAddresses = addresses;
    m_panel.setLocalAddresses(addresses);
    m_addressChange->addressesChanged(addresses);
  });

  // ElapsedTimer needs a running clock before value() is read.
  static QElapsedTimer clock;
  if (!clock.isValid()) {
    clock.start();
  }
  m_addressChange->setClock([] { return clock.elapsed(); });
  m_addressChange->setCanReconnect([this] {
    return m_coreProcess.mode() == Settings::Client && m_panel.isCoreStarted() &&
           !m_panel.isLinkUp();
  });

  connect(Settings::instance(), &Settings::settingsChanged, this, [this](const QString &key) {
    if (key.isEmpty() || key == Settings::Core::CoreMode || key == Settings::Client::RemoteHost ||
        key == Settings::Core::ProcessMode) {
      refreshSettings();
    }
  });

  m_panel.setProcessState(m_coreProcess.processState());
  m_panel.setConnectionState(m_coreProcess.connectionState());
  refreshSettings();
}

void ConnectionPanelController::syncMonitoring()
{
  const bool isServer = m_coreProcess.mode() == Settings::Server;
  const bool isClient = m_coreProcess.mode() == Settings::Client;
  // The address list only matters for a running client, so it is not polled otherwise.
  const bool wanted = isServer || (isClient && m_panel.isCoreStarted());
  const int interval = monitorInterval();
  if (!wanted) {
    if (m_monitoringIntervalMs != 0) {
      m_monitoring(false, 0);
      m_monitoringIntervalMs = 0;
    }
    return;
  }
  if (m_monitoringIntervalMs == interval) {
    return;
  }
  m_monitoring(true, interval);
  m_monitoringIntervalMs = interval;
}

int ConnectionPanelController::monitorInterval() const
{
  return m_windowVisible ? kMonitorIntervalMs : kMonitorIdleIntervalMs;
}

void ConnectionPanelController::setWindowVisible(bool visible)
{
  m_windowVisible = visible;
  syncMonitoring();
}

void ConnectionPanelController::refreshSettings()
{
  const auto mode = m_coreProcess.mode();
  m_panel.setMode(mode);
  m_panel.setPeerAddress(peerAddressForMode());
  m_panel.setEncryption(m_panel.isEncrypted(), m_coreProcess.secureSocketVersion());
  updateLocalAddresses();
  syncMonitoring();
}

void ConnectionPanelController::updateLocalAddresses()
{
  if (m_localAddresses.isEmpty()) {
    m_localAddresses = NetworkMonitor::validAddresses();
  }
  m_panel.setLocalAddresses(m_localAddresses);
}

void ConnectionPanelController::retranslate() const
{
  m_panel.retranslate();
}

void ConnectionPanelController::onLogLine(const QString &line)
{
  m_recentLogLines.append(line);
  while (m_recentLogLines.size() > kDiagnosticsLogLines) {
    m_recentLogLines.removeFirst();
  }
  if (kFailurePattern.match(line).hasMatch()) {
    m_panel.setLastFailure(line.simplified().left(kFailureLineLength));
  }
}

void ConnectionPanelController::onConnectionRefused(deskflow::core::ConnectionRefusal reason)
{
  m_panel.setLastFailure(refusalText(reason));
}

DiagnosticsInput ConnectionPanelController::diagnosticsInput() const
{
  DiagnosticsInput input;
  auto &c = input.connection;
  c.mode = m_coreProcess.mode();
  c.processState = m_coreProcess.processState();
  c.connectionState = m_coreProcess.connectionState();
  c.peerAddress = peerAddressForMode();
  c.peerFingerprint = m_panel.fullFingerprint();
  c.encrypted = m_panel.isEncrypted();
  c.tlsVersion = m_coreProcess.secureSocketVersion();
  c.retryInSeconds = m_retrySeconds;
  c.lastFailure = m_panel.lastFailure();
  c.localAddresses = m_localAddresses;
  c.serverClients = m_serverClients;
  input.logLines = m_recentLogLines;
  input.setting = [](const QString &key) { return Settings::value(key); };
  input.homePath = QDir::homePath();
  input.userName = QDir(QDir::homePath()).dirName();
  input.version = kVersion;
  input.versionSha = kVersionGitSha;
  return input;
}

QString ConnectionPanelController::reportText() const
{
  return buildDiagnosticsReport(diagnosticsInput());
}

QString ConnectionPanelController::peerAddressForMode() const
{
  if (m_coreProcess.mode() != Settings::Client) {
    return {};
  }
  return Settings::value(Settings::Client::RemoteHost).toString();
}

bool ConnectionPanelController::exportToPath(const QString &filePath)
{
  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    qWarning() << "failed to write diagnostics file:" << filePath;
    return false;
  }
  QTextStream(&file) << reportText();
  return true;
}

void ConnectionPanelController::exportWithDialog(QWidget *parent)
{
  const auto fileName = QFileDialog::getSaveFileName(
      parent, ConnectionPanel::tr("Export diagnostics"),
      QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/deskflow-diagnostics.txt",
      ConnectionPanel::tr("Text files (*.txt)"));
  if (!fileName.isEmpty() && !exportToPath(fileName)) {
    QMessageBox::warning(
        parent, ConnectionPanel::tr("Export diagnostics"),
        ConnectionPanel::tr("The diagnostics file could not be written."));
  }
}

} // namespace deskflow::gui
