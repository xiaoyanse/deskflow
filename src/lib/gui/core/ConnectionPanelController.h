/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/Enums.h"
#include "gui/core/DiagnosticsExporter.h"

#include <QObject>
#include <QStringList>

#include <functional>

class QWidget;

namespace deskflow::gui {

class AddressChangeReconnect;
class ConnectionPanel;
class CoreProcess;
class NetworkMonitor;

/**
 * @brief kMonitorIntervalMs is the address check rate while the main window is shown.
 */
constexpr int kMonitorIntervalMs = 3000;

/**
 * @brief kMonitorIdleIntervalMs is the slower rate used while the main window is hidden.
 */
constexpr int kMonitorIdleIntervalMs = 15000;

/**
 * @brief ConnectionPanelController wires the existing core and network signals to the panel.
 *
 * In client mode it also watches the local addresses and restarts the core once when
 * they settle on a new list while the client is running but not connected.
 */
class ConnectionPanelController : public QObject
{
  Q_OBJECT

public:
  ConnectionPanelController(
      CoreProcess &coreProcess, NetworkMonitor &monitor, ConnectionPanel &panel, QObject *parent = nullptr);

  /**
   * @brief setRestartAction replaces the core restart; tests count the calls instead.
   */
  void setRestartAction(std::function<void()> action) { m_restart = std::move(action); }

  /**
   * @brief syncMonitoring applies the "only while the core runs" rule for client mode.
   */
  void syncMonitoring();

  /**
   * @brief setWindowVisible slows the address checks down while the window is hidden.
   */
  void setWindowVisible(bool visible);

  /**
   * @brief setMonitoringDriver replaces the calls into the network monitor; tests record them instead.
   */
  void setMonitoringDriver(std::function<void(bool wanted, int intervalMs)> driver)
  {
    m_monitoring = std::move(driver);
  }

  /**
   * @brief addressChange exposes the debounce guard so tests can shorten its settle time.
   */
  AddressChangeReconnect &addressChange() { return *m_addressChange; }

  void refreshSettings();
  void retranslate() const;

  DiagnosticsInput diagnosticsInput() const;
  QString reportText() const;

  bool exportToPath(const QString &filePath);

public Q_SLOTS:
  void exportWithDialog(QWidget *parent);

private:
  void onLogLine(const QString &line);
  void onConnectionRefused(deskflow::core::ConnectionRefusal reason);
  void updateLocalAddresses();
  int monitorInterval() const;
  QString peerAddressForMode() const;

  CoreProcess &m_coreProcess;
  NetworkMonitor &m_monitor;
  ConnectionPanel &m_panel;
  AddressChangeReconnect *m_addressChange;
  std::function<void()> m_restart;
  QStringList m_recentLogLines;
  QStringList m_localAddresses;
  QStringList m_serverClients;
  int m_retrySeconds = 0;
  bool m_windowVisible = true;
  int m_monitoringIntervalMs = 0;
  std::function<void(bool, int)> m_monitoring;
};

} // namespace deskflow::gui
