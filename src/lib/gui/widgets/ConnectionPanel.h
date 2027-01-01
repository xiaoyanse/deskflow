/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/Enums.h"
#include "common/Settings.h"

#include <QPushButton>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPushButton;

namespace deskflow::gui {

/**
 * @brief ConnectionPanel is the always visible summary of the core process and its connection.
 *
 * It only shows what it is given; the state comes from the signals the core process already sends.
 */
class ConnectionPanel : public QWidget
{
  Q_OBJECT

public:
  explicit ConnectionPanel(QWidget *parent = nullptr);

  void setMode(Settings::CoreMode mode);
  void setProcessState(deskflow::core::ProcessState state);
  void setConnectionState(deskflow::core::ConnectionState state);
  void setPeerAddress(const QString &address);
  void setPeerFingerprint(const QString &fingerprint);
  void setEncryption(bool enabled, const QString &tlsVersion);
  void setServerClients(const QStringList &clients);
  void setRetryInSeconds(int seconds);
  void setLastFailure(const QString &reason);
  void setLocalAddresses(const QStringList &addresses);

  // getters, used by the diagnostics export and the tests
  bool isCoreStarted() const;
  bool isRetryEnabled() const { return m_btnRetry->isEnabled(); }
  bool isLinkUp() const { return m_connectionState == deskflow::core::ConnectionState::Connected || m_connectionState == deskflow::core::ConnectionState::Listening; }
  bool isEncrypted() const { return m_encrypted; }
  QString statusText() const;
  QString peerText() const;
  QString fingerprintText() const;
  QString fullFingerprint() const { return m_fingerprint; }
  QString encryptionText() const;
  QString serverClientsText() const;
  QString retryText() const;
  QString lastFailure() const { return m_lastFailure; }

  void retranslate();

Q_SIGNALS:
  void retryRequested();
  void exportRequested();

private:
  void update();

  QLabel *m_lblStatus;
  QLabel *m_lblPeer;
  QLabel *m_lblFingerprint;
  QLabel *m_lblEncryption;
  QLabel *m_lblClients;
  QLabel *m_lblRetry;
  QLabel *m_lblFailure;
  QLabel *m_lblAddresses;
  QPushButton *m_btnRetry;
  QPushButton *m_btnExport;

  Settings::CoreMode m_mode = Settings::CoreMode::None;
  deskflow::core::ProcessState m_processState = deskflow::core::ProcessState::Stopped;
  deskflow::core::ConnectionState m_connectionState = deskflow::core::ConnectionState::Disconnected;
  QString m_peerAddress;
  QString m_fingerprint;
  QString m_tlsVersion;
  QStringList m_serverClients;
  QString m_lastFailure;
  int m_retryInSeconds = 0;
  bool m_encrypted = false;
};

} // namespace deskflow::gui
