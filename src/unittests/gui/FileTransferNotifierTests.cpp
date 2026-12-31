/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/FileTransferNotifier.h"

#include "common/IpcPayload.h"
#include "common/Settings.h"
#include "gui/core/FileTransferController.h"
#include "gui/ipc/CoreIpcClient.h"

#include <QPair>
#include <QStringList>
#include <QTest>

namespace {

using namespace deskflow::ipc;
using deskflow::gui::FileTransferController;
using deskflow::gui::FileTransferNotifier;
using deskflow::gui::ipc::CoreIpcClient;

/**
 * @brief RecordingClient captures the commands instead of writing them to a pipe
 *        and lets a test feed core messages into the controller.
 */
class RecordingClient : public CoreIpcClient
{
public:
  RecordingClient() = default;

  void feed(const QString &command, const QString &argument)
  {
    Q_EMIT commandReceived(command, argument);
  }

protected:
  void sendCommand(const QString &command, const QString &argument) override
  {
    Q_UNUSED(command);
    Q_UNUSED(argument);
  }
};

/**
 * @brief ToastSink records the notifications instead of showing them in a tray.
 */
class ToastSink
{
public:
  QList<QPair<QString, QString>> messages;

  FileTransferNotifier::ShowMessage callback()
  {
    return [this](const QString &title, const QString &body) { messages.append({title, body}); };
  }
};

/**
 * @brief feedState feeds one transfer state message into the controller.
 */
void feedState(
    RecordingClient &client, quint32 id, const QString &state, const QString &name = QString(),
    const QString &error = QString()
)
{
  client.feed(Commands::FileTransferState, encodePayload(FileTransferState{id, state, 100, 100, error, name}));
}

} // namespace

class FileTransferNotifierTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();
  void received_showsOncePerId();
  void failed_incoming_showsReason();
  void failed_sameNameWithinTenSeconds_showsOnce();
  void notifyOff_showsNothing();
  void askedThenAccepted_noSuccessToast();
  void failureText_mapsKnownWordsAndKeepsUnknownOnes();
  void trayUnavailable_silentNoCrash();

private:
  inline static const QString m_settingsPathTemp = QStringLiteral("tmp/test");
  inline static const QString m_settingsFile = QStringLiteral("%1/Deskflow.conf").arg(m_settingsPathTemp);
  inline static const QString m_stateFile = QStringLiteral("%1/Deskflow.state").arg(m_settingsPathTemp);
};

void FileTransferNotifierTests::init()
{
  Settings::setSettingsFile(m_settingsFile);
  Settings::setStateFile(m_stateFile);
  Settings::restoreDefaultSettings();
}

void FileTransferNotifierTests::received_showsOncePerId()
{
  RecordingClient client;
  FileTransferController controller(&client);
  ToastSink sink;
  FileTransferNotifier notifier(&controller);
  notifier.setShowMessage(sink.callback());

  feedState(client, 7, TransferStates::Receiving);
  feedState(client, 7, TransferStates::Received, QStringLiteral("报告.txt"));
  QCOMPARE(sink.messages.size(), 1);
  QCOMPARE(sink.messages.constFirst().first, QStringLiteral("File received"));
  QVERIFY(sink.messages.constFirst().second.contains(QStringLiteral("报告.txt")));

  // a second report of the same transfer stays silent
  feedState(client, 7, TransferStates::Received, QStringLiteral("报告.txt"));
  QCOMPARE(sink.messages.size(), 1);
}

void FileTransferNotifierTests::failed_incoming_showsReason()
{
  RecordingClient client;
  FileTransferController controller(&client);
  ToastSink sink;
  FileTransferNotifier notifier(&controller);
  notifier.setShowMessage(sink.callback());

  feedState(client, 8, TransferStates::Receiving);
  feedState(client, 8, TransferStates::Failed, QString(), TransferReasons::PeerRejected);
  QCOMPARE(sink.messages.size(), 1);
  QCOMPARE(sink.messages.constFirst().second, FileTransferNotifier::failureText(TransferReasons::PeerRejected));

  // a failure of a transfer this computer sends stays silent; the sender watches the drop window
  feedState(client, 9, TransferStates::Sending);
  feedState(client, 9, TransferStates::Failed, QString(), TransferReasons::Digest);
  QCOMPARE(sink.messages.size(), 1);
}

void FileTransferNotifierTests::failed_sameNameWithinTenSeconds_showsOnce()
{
  RecordingClient client;
  FileTransferController controller(&client);
  ToastSink sink;
  FileTransferNotifier notifier(&controller);
  notifier.setShowMessage(sink.callback());

  feedState(client, 10, TransferStates::Receiving);
  feedState(client, 10, TransferStates::Failed, QStringLiteral("notes.txt"), TransferReasons::Disk);
  feedState(client, 11, TransferStates::Receiving);
  feedState(client, 11, TransferStates::Failed, QStringLiteral("notes.txt"), TransferReasons::Disk);
  QCOMPARE(sink.messages.size(), 1);

  // a different file still gets its own message
  feedState(client, 12, TransferStates::Receiving);
  feedState(client, 12, TransferStates::Failed, QStringLiteral("other.txt"), TransferReasons::Disk);
  QCOMPARE(sink.messages.size(), 2);
}

void FileTransferNotifierTests::notifyOff_showsNothing()
{
  Settings::setValue(Settings::FileTransfer::NotifyOnReceive, false);

  RecordingClient client;
  FileTransferController controller(&client);
  ToastSink sink;
  FileTransferNotifier notifier(&controller);
  notifier.setShowMessage(sink.callback());

  feedState(client, 13, TransferStates::Receiving);
  feedState(client, 13, TransferStates::Received, QStringLiteral("报告.txt"));
  feedState(client, 14, TransferStates::Receiving);
  feedState(client, 14, TransferStates::Failed, QString(), TransferReasons::Disk);
  QCOMPARE(sink.messages.size(), 0);
}

void FileTransferNotifierTests::askedThenAccepted_noSuccessToast()
{
  RecordingClient client;
  FileTransferController controller(&client);
  ToastSink sink;
  FileTransferNotifier notifier(&controller);
  notifier.setShowMessage(sink.callback());

  // the user was asked about this transfer and accepted it, so the landing needs no second message
  client.feed(Commands::FileReceiveRequest, encodePayload(FileReceiveRequest{5, QStringLiteral("报告.txt"), 100}));
  feedState(client, 5, TransferStates::Receiving);
  feedState(client, 5, TransferStates::Received, QStringLiteral("报告.txt"));
  QCOMPARE(sink.messages.size(), 0);

  // a failure still tells the user even after the accepted ask
  feedState(client, 5, TransferStates::Failed, QStringLiteral("报告.txt"), TransferReasons::Disk);
  QCOMPARE(sink.messages.size(), 1);
}

void FileTransferNotifierTests::failureText_mapsKnownWordsAndKeepsUnknownOnes()
{
  const auto known = FileTransferNotifier::failureText(TransferReasons::PeerRejected);
  QVERIFY(!known.isEmpty());
  QVERIFY(known != TransferReasons::PeerRejected);

  // a reason with a protocol result code renders the same as the bare word
  QCOMPARE(FileTransferNotifier::failureText(QStringLiteral("%1 (5)").arg(TransferReasons::PeerRejected)), known);

  // a word the notifier does not know shows as it is
  QCOMPARE(FileTransferNotifier::failureText(QStringLiteral("mystery-word")), QStringLiteral("mystery-word"));
}

void FileTransferNotifierTests::trayUnavailable_silentNoCrash()
{
  RecordingClient client;
  FileTransferController controller(&client);
  FileTransferNotifier notifier(&controller);

  // no message callback installed: the notifications are skipped instead of crashing
  feedState(client, 15, TransferStates::Received, QStringLiteral("报告.txt"));
  feedState(client, 16, TransferStates::Failed, QString(), TransferReasons::Disk);
  QVERIFY(true);
}

QTEST_GUILESS_MAIN(FileTransferNotifierTests)

#include "FileTransferNotifierTests.moc"
