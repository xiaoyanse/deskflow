/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/widgets/ConnectionPanel.h"

#include "common/Settings.h"
#include "common/VersionInfo.h"
#include "gui/config/ServerConfig.h"
#include "gui/core/AddressChangeReconnect.h"
#include "gui/core/ConnectionPanelController.h"
#include "gui/core/CoreProcess.h"
#include "gui/core/DiagnosticsExporter.h"
#include "gui/core/NetworkMonitor.h"

#include <QDir>
#include <QFile>
#include <QMetaObject>
#include <QTemporaryDir>
#include <QTest>

namespace {

using deskflow::core::ConnectionState;
using deskflow::core::ConnectionRefusal;
using deskflow::core::ProcessState;
using deskflow::gui::AddressChangeReconnect;
using deskflow::gui::ConnectionPanel;
using deskflow::gui::ConnectionPanelController;
using deskflow::gui::CoreProcess;
using deskflow::gui::DiagnosticsInput;
using deskflow::gui::NetworkMonitor;

const auto kHost = QStringLiteral("server.local");
const auto kFingerprint = QStringLiteral("AA:BB:CC:DD:EE:FF:00:11:22:33");

/**
 * @brief Harness owns one panel wired to a core process, with the side effects recorded.
 */
class Harness
{
public:
  ServerConfig serverConfig;
  CoreProcess coreProcess{serverConfig};
  NetworkMonitor monitor;
  ConnectionPanel panel;
  ConnectionPanelController controller{coreProcess, monitor, panel};
  int restarts = 0;
  QList<QPair<bool, int>> monitoringCalls;

  Harness()
  {
    controller.setRestartAction([this] { ++restarts; });
    controller.setMonitoringDriver([this](bool wanted, int intervalMs) {
      monitoringCalls.append({wanted, intervalMs});
    });
  }
};

void startClient(Harness &h)
{
  h.coreProcess.setMode(Settings::Client);
  h.controller.refreshSettings();
  Q_EMIT h.coreProcess.processStateChanged(ProcessState::Started);
}

/**
 * @brief settle raises the guard's settle moment directly; a zero-interval timer is not
 *        guaranteed to fire in one turn of the event loop.
 */
void settle(AddressChangeReconnect &guard)
{
  QMetaObject::invokeMethod(&guard, "onSettleTimer", Qt::DirectConnection);
}

} // namespace

class ConnectionPanelTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();
  // Panel state machine
  void panel_showsNotRunningWithoutAMode();
  void panel_showsConnectingThenConnectedWithPeerAndFingerprint();
  void panel_showsEncryptionOnAndOff();
  void panel_showsRetryCountdownAndFailureWhileDisconnected();
  void panel_showsConnectedClientsInServerMode();
  // Controller
  void controller_routesCoreSignalsToThePanel();
  void controller_retryButtonRestartsTheCore();
  void controller_monitoringOnlyRunsForAStartedClient();
  void controller_hiddenWindowSlowsMonitoringDown();
  // Address change debounce and cooldown
  void addressChange_triggersOnceAfterAddressesSettle();
  void addressChange_doesNotTriggerWithinCooldown();
  void addressChange_emptyThenNewAddressesTriggersOnce();
  void addressChange_ignoresChangesWhileCoreIsNotConnectedCandidate();
  void addressChange_doesNotTriggerWhileConnectedOrStopped();
  // Diagnostics
  void diagnostics_redactsUserPathsAndKeepsOnlyWhitelistedSettings();
  void diagnostics_containsVersionAndConnectionSnapshot();
  void diagnostics_keepsOutCertificateAndKeyMaterial();
  void diagnostics_exportToFile();
  void diagnostics_redactsTheRealUserNameOfThisMachine();
  // Defaults
  void defaults_dynamicConnectionRetryStaysFalse();

private:
  inline static const QString m_settingsPathTemp = QStringLiteral("tmp/test");
  inline static const QString m_settingsFile = QStringLiteral("%1/Deskflow.conf").arg(m_settingsPathTemp);
  inline static const QString m_stateFile = QStringLiteral("%1/Deskflow.state").arg(m_settingsPathTemp);
};

void ConnectionPanelTests::init()
{
  Settings::setSettingsFile(m_settingsFile);
  Settings::setStateFile(m_stateFile);
  Settings::restoreDefaultSettings();
}

void ConnectionPanelTests::panel_showsNotRunningWithoutAMode()
{
  ConnectionPanel panel;
  QVERIFY(!panel.isRetryEnabled());
  QVERIFY(panel.statusText().contains(QStringLiteral("No mode selected")));
  QVERIFY(panel.peerText().isEmpty());
  QVERIFY(panel.retryText().isEmpty());

  panel.setMode(Settings::Client);
  QVERIFY(panel.statusText().contains(QStringLiteral("Not running")));
  QVERIFY(!panel.isRetryEnabled());
}

void ConnectionPanelTests::panel_showsConnectingThenConnectedWithPeerAndFingerprint()
{
  ConnectionPanel panel;
  panel.setMode(Settings::Client);
  panel.setProcessState(ProcessState::Started);
  panel.setPeerAddress(kHost);
  panel.setConnectionState(ConnectionState::Connecting);
  QVERIFY(panel.statusText().contains(QStringLiteral("Connecting")));
  QVERIFY(panel.statusText().contains(kHost));
  QVERIFY(panel.peerText().contains(kHost));
  QVERIFY(panel.isRetryEnabled());

  panel.setPeerFingerprint(kFingerprint);
  panel.setConnectionState(ConnectionState::Connected);
  QVERIFY(panel.statusText().contains(QStringLiteral("Connected")));
  QVERIFY(panel.fingerprintText().endsWith(kFingerprint.right(8)));
  QCOMPARE(panel.fullFingerprint(), kFingerprint);
  QVERIFY(!panel.isRetryEnabled());
}

void ConnectionPanelTests::panel_showsEncryptionOnAndOff()
{
  ConnectionPanel panel;
  panel.setMode(Settings::Client);
  panel.setProcessState(ProcessState::Started);
  panel.setConnectionState(ConnectionState::Connected);

  panel.setEncryption(true, QStringLiteral("TLSv1.3"));
  QVERIFY(panel.isEncrypted());
  QVERIFY(panel.encryptionText().contains(QStringLiteral("TLSv1.3")));

  panel.setEncryption(false, QString());
  QVERIFY(!panel.isEncrypted());
  QVERIFY(panel.encryptionText().contains(QStringLiteral("off")));
}

void ConnectionPanelTests::panel_showsRetryCountdownAndFailureWhileDisconnected()
{
  ConnectionPanel panel;
  panel.setMode(Settings::Client);
  panel.setProcessState(ProcessState::Started);
  panel.setConnectionState(ConnectionState::Disconnected);
  panel.setLastFailure(QStringLiteral("connection refused"));
  panel.setRetryInSeconds(4);
  QVERIFY(panel.retryText().contains('4'));
  QVERIFY(panel.lastFailure().contains(QStringLiteral("connection refused")));
  QVERIFY(panel.isRetryEnabled());

  // The countdown and the reason are history once the link is back.
  panel.setConnectionState(ConnectionState::Connected);
  QVERIFY(panel.retryText().isEmpty());
  QVERIFY(panel.lastFailure().isEmpty());
}

void ConnectionPanelTests::panel_showsConnectedClientsInServerMode()
{
  ConnectionPanel panel;
  panel.setMode(Settings::Server);
  panel.setProcessState(ProcessState::Started);
  panel.setConnectionState(ConnectionState::Listening);
  QVERIFY(panel.statusText().contains(QStringLiteral("Listening")));
  QVERIFY(panel.serverClientsText().isEmpty());

  panel.setServerClients({QStringLiteral("laptop"), QStringLiteral("desk")});
  QVERIFY(panel.serverClientsText().contains(QStringLiteral("laptop")));
  QVERIFY(panel.serverClientsText().contains(QStringLiteral("desk")));
  QVERIFY(!panel.isRetryEnabled());
}

void ConnectionPanelTests::controller_routesCoreSignalsToThePanel()
{
  Harness h;
  h.coreProcess.setMode(Settings::Client);
  Settings::setValue(Settings::Client::RemoteHost, kHost);

  Q_EMIT h.coreProcess.processStateChanged(ProcessState::Started);
  Q_EMIT h.coreProcess.connectionStateChanged(ConnectionState::Connecting);
  QVERIFY(h.panel.statusText().contains(QStringLiteral("Connecting")));
  QVERIFY(h.panel.peerText().contains(kHost));

  Q_EMIT h.coreProcess.peerFingerprint(kFingerprint);
  Q_EMIT h.coreProcess.connectionRefused(ConnectionRefusal::UnknownClient);
  Q_EMIT h.coreProcess.retryIn(3);
  QVERIFY(h.panel.lastFailure().contains(QStringLiteral("UnknownClient")));
  QVERIFY(h.panel.retryText().contains('3'));
  QVERIFY(h.controller.reportText().contains(QStringLiteral("Retry in: 3 s")));
}

void ConnectionPanelTests::controller_retryButtonRestartsTheCore()
{
  Harness h;
  startClient(h);
  Q_EMIT h.coreProcess.connectionStateChanged(ConnectionState::Disconnected);
  QVERIFY(h.panel.isRetryEnabled());

  Q_EMIT h.panel.retryRequested();
  QCOMPARE(h.restarts, 1);

  // Retry is not offered while the link is up.
  Q_EMIT h.coreProcess.connectionStateChanged(ConnectionState::Connected);
  QVERIFY(!h.panel.isRetryEnabled());
}

void ConnectionPanelTests::controller_monitoringOnlyRunsForAStartedClient()
{
  Harness h;
  h.coreProcess.setMode(Settings::Client);
  QVERIFY(h.monitoringCalls.isEmpty());

  // Choosing client mode alone does not start the address polling.
  h.controller.syncMonitoring();
  QVERIFY(h.monitoringCalls.isEmpty());

  Q_EMIT h.coreProcess.processStateChanged(ProcessState::Started);
  QCOMPARE(h.monitoringCalls.size(), 1);
  QCOMPARE(h.monitoringCalls.last().first, true);

  Q_EMIT h.coreProcess.processStateChanged(ProcessState::Stopped);
  QCOMPARE(h.monitoringCalls.last().first, false);
}

void ConnectionPanelTests::controller_hiddenWindowSlowsMonitoringDown()
{
  Harness h;
  startClient(h);
  QCOMPARE(h.monitoringCalls.last().second, deskflow::gui::kMonitorIntervalMs);

  h.controller.setWindowVisible(false);
  QCOMPARE(h.monitoringCalls.last().second, deskflow::gui::kMonitorIdleIntervalMs);

  h.controller.setWindowVisible(true);
  QCOMPARE(h.monitoringCalls.last().second, deskflow::gui::kMonitorIntervalMs);
}

/**
 * @brief driveAddressChange feeds address lists through a guard with a fake clock and a zero
 *        settle time, returning the number of reconnects raised.
 */
int driveAddressChange(const std::function<void(AddressChangeReconnect &)> &feed)
{
  AddressChangeReconnect guard;
  int reconnects = 0;
  qint64 now = 100000;
  guard.setIntervals(0, 30000);
  guard.setClock([&now] { return now; });
  guard.setCanReconnect([] { return true; });
  QObject::connect(&guard, &AddressChangeReconnect::reconnectRequested, [&reconnects] { ++reconnects; });
  feed(guard);
  settle(guard);
  return reconnects;
}

void ConnectionPanelTests::addressChange_triggersOnceAfterAddressesSettle()
{
  const auto feed = [](AddressChangeReconnect &guard) {
    guard.addressesChanged({"10.0.0.5"});
    guard.addressesChanged({"10.0.0.6"});
    // every change arms the settle timer, and the last change arms it once more
    QCOMPARE(guard.findChildren<QTimer *>().size(), 1);
    QVERIFY(guard.findChild<QTimer *>()->isActive());
  };
  QCOMPARE(driveAddressChange(feed), 1);
}

void ConnectionPanelTests::addressChange_doesNotTriggerWithinCooldown()
{
  AddressChangeReconnect guard;
  int reconnects = 0;
  qint64 now = 100000;
  guard.setIntervals(0, 30000);
  guard.setClock([&now] { return now; });
  guard.setCanReconnect([] { return true; });
  QObject::connect(&guard, &AddressChangeReconnect::reconnectRequested, [&reconnects] { ++reconnects; });

  guard.addressesChanged({"10.0.0.6"});
  settle(guard);
  QCOMPARE(reconnects, 1);

  // A second change inside the cooldown is dropped, the one after it is not.
  now += 29999;
  guard.addressesChanged({"10.0.0.7"});
  settle(guard);
  QCOMPARE(reconnects, 1);

  now += 2;
  guard.addressesChanged({"10.0.0.8"});
  settle(guard);
  QCOMPARE(reconnects, 2);
}

void ConnectionPanelTests::addressChange_emptyThenNewAddressesTriggersOnce()
{
  const auto feed = [](AddressChangeReconnect &guard) {
    guard.addressesChanged({});
    guard.addressesChanged({"10.0.0.9"});
  };
  QCOMPARE(driveAddressChange(feed), 1);

  // An empty list that stays empty never triggers.
  const auto feedEmptyList = [](AddressChangeReconnect &guard) { guard.addressesChanged({}); };
  QCOMPARE(driveAddressChange(feedEmptyList), 0);
}

void ConnectionPanelTests::addressChange_ignoresChangesWhileCoreIsNotConnectedCandidate()
{
  const auto feed = [](AddressChangeReconnect &guard) {
    guard.setCanReconnect([] { return false; });
    guard.addressesChanged({"10.0.0.10"});
  };
  QCOMPARE(driveAddressChange(feed), 0);
}

void ConnectionPanelTests::addressChange_doesNotTriggerWhileConnectedOrStopped()
{
  // Not started: nothing to reconnect.
  {
    Harness h;
    h.controller.addressChange().setIntervals(0, 30000);
    h.coreProcess.setMode(Settings::Client);
    Settings::setValue(Settings::Client::RemoteHost, kHost);
    Q_EMIT h.monitor.ipAddressesChanged({"10.0.0.11"});
    settle(h.controller.addressChange());
    QCOMPARE(h.restarts, 0);
  }
  // Connected: the address list is irrelevant.
  {
    Harness h;
    h.controller.addressChange().setIntervals(0, 30000);
    startClient(h);
    Q_EMIT h.coreProcess.connectionStateChanged(ConnectionState::Connected);
    Q_EMIT h.monitor.ipAddressesChanged({"10.0.0.12"});
    settle(h.controller.addressChange());
    QCOMPARE(h.restarts, 0);
  }
  // Started but not connected: one restart through the same path as the real button.
  {
    Harness h;
    h.controller.addressChange().setIntervals(0, 30000);
    startClient(h);
    Q_EMIT h.monitor.ipAddressesChanged({"10.0.0.13"});
    settle(h.controller.addressChange());
    QCOMPARE(h.restarts, 1);
  }
}

void ConnectionPanelTests::diagnostics_redactsUserPathsAndKeepsOnlyWhitelistedSettings()
{
  DiagnosticsInput input;
  input.homePath = QStringLiteral("C:/Users/TestAccount");
  input.userName = QStringLiteral("TestAccount");
  input.logLines = {QStringLiteral("INFO opened C:/Users/TestAccount/AppData/local.log"),
                    QStringLiteral("ERROR could not read \\\\?\\C:\\Users\\TestAccount\\deskflow.log")};
  QStringList requestedKeys;
  input.setting = [&requestedKeys](const QString &key) -> QVariant {
    requestedKeys.append(key);
    return key == Settings::Client::RemoteHost ? QVariant(QStringLiteral("server.local")) : QVariant(true);
  };

  const auto report = deskflow::gui::buildDiagnosticsReport(input);
  QVERIFY(!report.contains(QStringLiteral("TestAccount")));
  QVERIFY(report.contains(QStringLiteral("<home>")));
  for (const auto &key : requestedKeys) {
    QVERIFY2(deskflow::gui::diagnosticsSettingKeys().contains(key), qPrintable(key));
  }
  QVERIFY(report.contains(Settings::Client::RemoteHost + QStringLiteral(" = server.local")));
}

void ConnectionPanelTests::diagnostics_containsVersionAndConnectionSnapshot()
{
  Harness h;
  startClient(h);
  Settings::setValue(Settings::Client::RemoteHost, kHost);
  Q_EMIT h.coreProcess.connectionStateChanged(ConnectionState::Connecting);
  Q_EMIT h.coreProcess.retryIn(7);
  Q_EMIT h.coreProcess.logLine(QStringLiteral("WARNING connection failed, retrying"));

  const auto report = h.controller.reportText();
  QVERIFY(report.contains(kVersion));
  QVERIFY(report.contains(kHost));
  QVERIFY(report.contains(QStringLiteral("Retry in: 7 s")));
  QVERIFY(report.contains(QStringLiteral("connection failed")));
}

void ConnectionPanelTests::diagnostics_keepsOutCertificateAndKeyMaterial()
{
  DiagnosticsInput input;
  input.setting = [](const QString &) -> QVariant { return QVariant(QString()); };
  const auto report = deskflow::gui::buildDiagnosticsReport(input);
  QVERIFY(!report.contains(QStringLiteral("BEGIN CERTIFICATE")));
  QVERIFY(!report.contains(QStringLiteral("PRIVATE KEY")));
}

void ConnectionPanelTests::diagnostics_exportToFile()
{
  Harness h;
  startClient(h);
  Settings::setValue(Settings::Client::RemoteHost, kHost);

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const auto filePath = dir.filePath(QStringLiteral("diagnostics.txt"));
  QVERIFY(h.controller.exportToPath(filePath));

  QFile file(filePath);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const auto text = QString::fromUtf8(file.readAll());
  file.close();
  QVERIFY(text.contains(kVersion));
  QVERIFY(text.contains(kHost));
}

void ConnectionPanelTests::diagnostics_redactsTheRealUserNameOfThisMachine()
{
  const auto homePath = QDir::homePath();
  const auto userName = QDir(homePath).dirName();
  QVERIFY(!userName.isEmpty());

  const auto text = QStringLiteral("opened %1/deskflow.log and /home/%2/other.log").arg(homePath, userName);
  const auto redacted = deskflow::gui::redactText(text, homePath, userName);
  // The placeholder for the home folder may itself contain the user name, so the
  // check is on the user name standing as a path segment after a home root.
  QVERIFY(!redacted.contains(homePath + '/'));
  QVERIFY(!redacted.contains("/home/" + userName));
  QVERIFY(redacted.contains(QStringLiteral("<home>") + QStringLiteral("/deskflow.log")));
  QVERIFY(redacted.contains(QStringLiteral("/home/<user>/other.log")));
}

void ConnectionPanelTests::defaults_dynamicConnectionRetryStaysFalse()
{
  Settings::setValue(Settings::Client::DynamicConnectionRetry, true);
  Settings::restoreDefaultSettings();
  QCOMPARE(Settings::defaultValue(Settings::Client::DynamicConnectionRetry).toBool(), false);
  QCOMPARE(Settings::value(Settings::Client::DynamicConnectionRetry).toBool(), false);
}

QTEST_MAIN(ConnectionPanelTests)

#include "ConnectionPanelTests.moc"
