/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/widgets/ConnectionPanel.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

namespace deskflow::gui {

namespace {

constexpr int kFingerprintTail = 8;

QString modeName(Settings::CoreMode mode)
{
  switch (mode) {
    case Settings::CoreMode::None:
      return ConnectionPanel::tr("No mode selected");
    case Settings::CoreMode::Server:
      return ConnectionPanel::tr("Server");
    case Settings::CoreMode::Client:
      return ConnectionPanel::tr("Client");
  }
  return {};
}

} // namespace

ConnectionPanel::ConnectionPanel(QWidget *parent) : QWidget(parent)
{
  m_lblStatus = new QLabel(this);
  m_lblPeer = new QLabel(this);
  m_lblFingerprint = new QLabel(this);
  m_lblEncryption = new QLabel(this);
  m_lblClients = new QLabel(this);
  m_lblRetry = new QLabel(this);
  m_lblFailure = new QLabel(this);
  m_lblAddresses = new QLabel(this);
  m_btnRetry = new QPushButton(this);
  m_btnExport = new QPushButton(this);

  for (auto *label : {m_lblPeer, m_lblClients, m_lblRetry, m_lblFailure, m_lblAddresses}) {
    label->setWordWrap(true);
  }
  m_lblFingerprint->setTextInteractionFlags(Qt::TextSelectableByMouse);
  m_btnRetry->setEnabled(false);

  connect(m_btnRetry, &QPushButton::clicked, this, &ConnectionPanel::retryRequested);
  connect(m_btnExport, &QPushButton::clicked, this, &ConnectionPanel::exportRequested);

  auto *grid = new QGridLayout(this);
  int row = 0;
  const auto addRow = [&](QLabel *value) { grid->addWidget(value, row++, 1); };
  addRow(m_lblStatus);
  addRow(m_lblPeer);
  addRow(m_lblFingerprint);
  addRow(m_lblEncryption);
  addRow(m_lblClients);
  addRow(m_lblRetry);
  addRow(m_lblFailure);
  addRow(m_lblAddresses);
  grid->setColumnStretch(1, 1);

  auto *buttons = new QHBoxLayout;
  buttons->addWidget(m_btnRetry);
  buttons->addWidget(m_btnExport);
  buttons->addStretch();
  grid->addLayout(buttons, row, 1);

  retranslate();
}

void ConnectionPanel::setMode(Settings::CoreMode mode)
{
  m_mode = mode;
  update();
}

void ConnectionPanel::setProcessState(deskflow::core::ProcessState state)
{
  m_processState = state;
  update();
}

void ConnectionPanel::setConnectionState(deskflow::core::ConnectionState state)
{
  m_connectionState = state;
  // A new connection attempt means the reason shown so far is history.
  if (state == deskflow::core::ConnectionState::Connected) {
    m_lastFailure.clear();
  }
  if (state != deskflow::core::ConnectionState::Connecting) {
    m_retryInSeconds = 0;
  }
  update();
}

void ConnectionPanel::setPeerAddress(const QString &address)
{
  m_peerAddress = address;
  update();
}

void ConnectionPanel::setPeerFingerprint(const QString &fingerprint)
{
  m_fingerprint = fingerprint;
  update();
}

void ConnectionPanel::setEncryption(bool enabled, const QString &tlsVersion)
{
  m_encrypted = enabled;
  m_tlsVersion = tlsVersion;
  update();
}

void ConnectionPanel::setServerClients(const QStringList &clients)
{
  m_serverClients = clients;
  update();
}

void ConnectionPanel::setRetryInSeconds(int seconds)
{
  m_retryInSeconds = qMax(seconds, 0);
  update();
}

void ConnectionPanel::setLastFailure(const QString &reason)
{
  m_lastFailure = reason;
  update();
}

void ConnectionPanel::setLocalAddresses(const QStringList &addresses)
{
  m_lblAddresses->setText(tr("Local addresses: %1").arg(addresses.join(", ")));
}

bool ConnectionPanel::isCoreStarted() const
{
  using enum deskflow::core::ProcessState;
  return m_processState == Started;
}

QString ConnectionPanel::statusText() const
{
  return m_lblStatus->text();
}

QString ConnectionPanel::peerText() const
{
  return m_lblPeer->text();
}

QString ConnectionPanel::fingerprintText() const
{
  return m_lblFingerprint->text();
}

QString ConnectionPanel::encryptionText() const
{
  return m_lblEncryption->text();
}

QString ConnectionPanel::serverClientsText() const
{
  return m_lblClients->text();
}

QString ConnectionPanel::retryText() const
{
  return m_lblRetry->text();
}

void ConnectionPanel::retranslate()
{
  m_btnRetry->setText(tr("Retry now"));
  m_btnExport->setText(tr("Export diagnostics"));
  m_btnRetry->setToolTip(tr("Stops and starts the core process to retry the connection right away"));
  update();
}

void ConnectionPanel::update()
{
  using enum deskflow::core::ProcessState;
  using enum deskflow::core::ConnectionState;
  using enum Settings::CoreMode;

  const bool started = isCoreStarted();
  const bool isServer = m_mode == Server;
  const bool linkUp = isLinkUp();

  QString status;
  if (m_mode == None) {
    status = modeName(m_mode);
  } else if (m_processState == Stopped) {
    status = tr("Not running");
  } else if (!started) {
    status = tr("Starting");
  } else {
    switch (m_connectionState) {
      case Listening:
        status = tr("Listening for clients");
        break;
      case Connecting:
        status = m_peerAddress.isEmpty() ? tr("Connecting") : tr("Connecting to %1").arg(m_peerAddress);
        break;
      case Connected:
        status = isServer ? tr("Connected to clients") : tr("Connected to %1").arg(m_peerAddress);
        break;
      case Disconnected:
        status = tr("Disconnected");
        break;
    }
  }
  m_lblStatus->setText(tr("Status: %1 (%2)").arg(status, modeName(m_mode)));

  const bool hasPeer = !m_peerAddress.isEmpty() && (started || m_processState == Starting);
  m_lblPeer->setText(hasPeer ? tr("Peer: %1").arg(m_peerAddress) : QString());
  m_lblPeer->setVisible(hasPeer);

  const bool hasFingerprint = !m_fingerprint.isEmpty();
  const auto tail = m_fingerprint.right(kFingerprintTail);
  m_lblFingerprint->setText(hasFingerprint ? tr("Peer fingerprint: %1").arg(tail) : QString());
  m_lblFingerprint->setToolTip(m_fingerprint);
  m_lblFingerprint->setVisible(hasFingerprint);

  m_lblEncryption->setText(m_encrypted ? tr("Encryption: enabled (%1)").arg(m_tlsVersion) : tr("Encryption: off"));
  m_lblEncryption->setVisible(started && !isServer);

  const bool hasClients = isServer && !m_serverClients.isEmpty();
  m_lblClients->setText(hasClients ? tr("Connected clients: %1").arg(m_serverClients.join(", ")) : QString());
  m_lblClients->setVisible(isServer && !m_serverClients.isEmpty());

  const bool waiting = started && !linkUp && m_retryInSeconds > 0;
  m_lblRetry->setText(waiting ? tr("Retrying in %1 s").arg(m_retryInSeconds) : QString());
  m_lblRetry->setVisible(waiting);

  const bool showFailure = !m_lastFailure.isEmpty() && !linkUp && m_processState != Stopped;
  m_lblFailure->setText(showFailure ? tr("Last failure: %1").arg(m_lastFailure) : QString());
  m_lblFailure->setVisible(!m_lblFailure->text().isEmpty());

  m_btnRetry->setEnabled(m_mode != None && started && !linkUp);
}

} // namespace deskflow::gui
