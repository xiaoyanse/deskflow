/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/FileTransferController.h"

#include "common/IpcPayload.h"
#include "common/Settings.h"
#include "gui/MainWindow.h"
#include "gui/ipc/CoreIpcClient.h"

#include <QPair>
#include <QSignalSpy>
#include <QStringList>
#include <QTest>
#include <QVariant>

namespace {

using namespace deskflow::ipc;
using deskflow::gui::FileTransferController;
using deskflow::gui::ipc::CoreIpcClient;

/**
 * @brief isCleanArgument tells whether an argument can travel as one IPC line.
 */
bool isCleanArgument(const QString &argument)
{
  for (const auto character : argument) {
    const auto code = character.unicode();
    const bool isLetter = (code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z');
    const bool isDigit = code >= '0' && code <= '9';
    if (!isLetter && !isDigit && code != '-' && code != '_') {
      return false;
    }
  }
  return true;
}

/**
 * @brief RecordingClient captures the commands instead of writing them to a pipe
 *        and lets a test feed core messages into the controller.
 */
class RecordingClient : public CoreIpcClient
{
public:
  RecordingClient() = default;

  QList<QPair<QString, QString>> m_commands;

  void feed(const QString &command, const QString &argument)
  {
    Q_EMIT commandReceived(command, argument);
  }

protected:
  void sendCommand(const QString &command, const QString &argument) override
  {
    m_commands.append({command, argument});
  }
};

} // namespace

class FileTransferControllerTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void sendFile_encodesTargetAndPath();
  void cancelFile_encodesTransferId();
  void receiveReply_encodesTransferIdAndAnswer();
  void targetsRequest_isSentWithEmptyArgument();
  void switchPause_encodesSeconds();
  void transferState_isDecodedIntoStatus();
  void transferState_secondUpdateReplacesTheFirst();
  void transferState_keepsOnlyTheLatestResults();
  void transferState_neverEvictsRunningTransfers();
  void transferState_resultThatRunsAgainIsKept();
  void targets_areDecodedIntoProperties();
  void targetPlaces_areDecodedIntoProperties();
  void receiveRequest_isDecodedIntoProperties();
  void switchPauseState_isDecodedIntoProperties();
  void malformedMessages_areDropped();
  void unknownCommands_areIgnored();
  void mainWindowConstructorCreatesTheController();
};

void FileTransferControllerTests::sendFile_encodesTargetAndPath()
{
  RecordingClient client;
  FileTransferController controller(&client);

  controller.sendFile(QStringLiteral("书房=电脑"), QStringLiteral("C:/用户/报告 = 最终 版/a=b.txt"));

  QCOMPARE(client.m_commands.size(), 1);
  const auto &sent = client.m_commands.constFirst();
  QCOMPARE(sent.first, Commands::FileSend);
  QVERIFY2(isCleanArgument(sent.second), qPrintable(sent.second));

  const auto file = decodePayload<FileSend>(sent.second);
  QVERIFY(file.has_value());
  QCOMPARE(file->target, QStringLiteral("书房=电脑"));
  QCOMPARE(file->path, QStringLiteral("C:/用户/报告 = 最终 版/a=b.txt"));
}

void FileTransferControllerTests::cancelFile_encodesTransferId()
{
  RecordingClient client;
  FileTransferController controller(&client);

  controller.cancelFile(42);

  QCOMPARE(client.m_commands.size(), 1);
  const auto &sent = client.m_commands.constFirst();
  QCOMPARE(sent.first, Commands::FileCancel);
  QVERIFY2(isCleanArgument(sent.second), qPrintable(sent.second));

  const auto cancel = decodePayload<FileCancel>(sent.second);
  QVERIFY(cancel.has_value());
  QCOMPARE(cancel->id, 42u);
}

void FileTransferControllerTests::receiveReply_encodesTransferIdAndAnswer()
{
  RecordingClient client;
  FileTransferController controller(&client);

  controller.replyFileReceive(42, true);
  controller.replyFileReceive(43, false);

  QCOMPARE(client.m_commands.size(), 2);

  const auto accept = decodePayload<FileReceiveReply>(client.m_commands.at(0).second);
  QVERIFY(accept.has_value());
  QCOMPARE(client.m_commands.at(0).first, Commands::FileReceiveReply);
  QCOMPARE(accept->id, 42u);
  QCOMPARE(accept->accept, true);

  const auto decline = decodePayload<FileReceiveReply>(client.m_commands.at(1).second);
  QVERIFY(decline.has_value());
  QCOMPARE(client.m_commands.at(1).first, Commands::FileReceiveReply);
  QCOMPARE(decline->id, 43u);
  QCOMPARE(decline->accept, false);
}

void FileTransferControllerTests::targetsRequest_isSentWithEmptyArgument()
{
  RecordingClient client;
  FileTransferController controller(&client);

  controller.requestFileTargets();

  QCOMPARE(client.m_commands.size(), 1);
  QCOMPARE(client.m_commands.constFirst().first, Commands::FileTargetsRequest);
  QCOMPARE(client.m_commands.constFirst().second, QString());
}

void FileTransferControllerTests::switchPause_encodesSeconds()
{
  RecordingClient client;
  FileTransferController controller(&client);

  controller.setSwitchPause(30);
  controller.setSwitchPause(0);

  QCOMPARE(client.m_commands.size(), 2);

  const auto pause = decodePayload<SwitchPause>(client.m_commands.at(0).second);
  QVERIFY(pause.has_value());
  QCOMPARE(client.m_commands.at(0).first, Commands::SwitchPause);
  QCOMPARE(pause->seconds, 30);

  const auto release = decodePayload<SwitchPause>(client.m_commands.at(1).second);
  QVERIFY(release.has_value());
  QCOMPARE(release->seconds, 0);
}

void FileTransferControllerTests::transferState_isDecodedIntoStatus()
{
  RecordingClient client;
  FileTransferController controller(&client);

  QSignalSpy spy(&controller, &FileTransferController::transferStatusUpdated);
  client.feed(
      Commands::FileTransferState, encodePayload(FileTransferState{7, QStringLiteral("running"), 4096, 8192, QString()})
  );

  QCOMPARE(spy.size(), 1);
  QCOMPARE(spy.first().at(0).value<quint32>(), 7u);
  QCOMPARE(spy.first().at(1).toString(), QStringLiteral("running"));
  QCOMPARE(spy.first().at(2).value<qint64>(), qint64(4096));
  QCOMPARE(spy.first().at(3).value<qint64>(), qint64(8192));
  QCOMPARE(spy.first().at(4).toString(), QString());

  QCOMPARE(controller.transferIds(), QList<quint32>{7});
  const auto status = controller.transferStatus(7);
  QCOMPARE(status.id, 7u);
  QCOMPARE(status.state, QStringLiteral("running"));
  QCOMPARE(status.transferred, qint64(4096));
  QCOMPARE(status.size, qint64(8192));
  QCOMPARE(status.error, QString());
}

void FileTransferControllerTests::transferState_secondUpdateReplacesTheFirst()
{
  RecordingClient client;
  FileTransferController controller(&client);

  client.feed(
      Commands::FileTransferState, encodePayload(FileTransferState{7, QStringLiteral("running"), 1, 8192, QString()})
  );
  client.feed(
      Commands::FileTransferState, encodePayload(FileTransferState{7, QStringLiteral("done"), 8192, 8192, QString()})
  );

  QCOMPARE(controller.transferIds(), QList<quint32>{7});
  const auto status = controller.transferStatus(7);
  QCOMPARE(status.state, QStringLiteral("done"));
  QCOMPARE(status.transferred, qint64(8192));
}

namespace {

/**
 * @brief KeptResults is the number of ended transfers the controller keeps.
 */
constexpr int KeptResults = 200;

/**
 * @brief feedState hands one core state message for \p id to the controller.
 */
void feedState(RecordingClient &client, quint32 id, const QString &state)
{
  client.feed(Commands::FileTransferState, encodePayload(FileTransferState{id, state, 1, 2, QString()}));
}

/**
 * @brief isKept tells whether the controller still holds an entry for \p id.
 */
bool isKept(const FileTransferController &controller, quint32 id)
{
  return !controller.transferStatus(id).state.isEmpty();
}

} // namespace

void FileTransferControllerTests::transferState_keepsOnlyTheLatestResults()
{
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::transferStatusUpdated);

  for (quint32 id = 1; id <= KeptResults + 50; ++id) {
    feedState(client, id, QStringLiteral("finished"));
  }

  // every report is still delivered to the views
  QCOMPARE(spy.size(), KeptResults + 50);
  QCOMPARE(controller.transferIds().size(), KeptResults);
  QVERIFY(!isKept(controller, 50));
  QVERIFY(!isKept(controller, 1));
  for (quint32 id = KeptResults - 50; id <= KeptResults + 50; ++id) {
    QVERIFY2(isKept(controller, id), qPrintable(QString::number(id)));
    QCOMPARE(controller.transferStatus(id).state, QStringLiteral("finished"));
  }
}

void FileTransferControllerTests::transferState_neverEvictsRunningTransfers()
{
  using namespace deskflow::ipc;
  RecordingClient client;
  FileTransferController controller(&client);

  // the running transfers are older than every result
  constexpr quint32 firstRunning = 1000;
  for (quint32 id = firstRunning; id < firstRunning + 100; ++id) {
    feedState(client, id, id % 2 == 0 ? TransferStates::Sending : TransferStates::Receiving);
  }
  for (quint32 id = 1; id <= KeptResults + 50; ++id) {
    feedState(client, id, TransferStates::Failed);
  }

  QCOMPARE(controller.transferIds().size(), KeptResults + 100);
  for (quint32 id = firstRunning; id < firstRunning + 100; ++id) {
    QVERIFY2(isKept(controller, id), qPrintable(QString::number(id)));
  }
  QVERIFY(!isKept(controller, 50));
  QVERIFY(isKept(controller, 51));
}

void FileTransferControllerTests::transferState_resultThatRunsAgainIsKept()
{
  using namespace deskflow::ipc;
  RecordingClient client;
  FileTransferController controller(&client);

  feedState(client, 1, TransferStates::Received);
  for (quint32 id = 2; id <= KeptResults; ++id) {
    feedState(client, id, TransferStates::Cancelled);
  }

  // a transfer that reports a running state again is no longer an old result
  feedState(client, 1, TransferStates::Sending);
  for (quint32 id = KeptResults + 1; id <= KeptResults * 2; ++id) {
    feedState(client, id, TransferStates::Finished);
  }

  QVERIFY2(isKept(controller, 1), "running transfer was evicted");
  QCOMPARE(controller.transferStatus(1).state, TransferStates::Sending);
  QCOMPARE(controller.transferIds().size(), KeptResults + 1);
  QVERIFY(!isKept(controller, KeptResults));
  QVERIFY(isKept(controller, KeptResults * 2));
}

void FileTransferControllerTests::targets_areDecodedIntoProperties()
{
  RecordingClient client;
  FileTransferController controller(&client);

  QSignalSpy spy(&controller, &FileTransferController::fileTargetsReceived);
  const QStringList targets{QStringLiteral("书房电脑"), QStringLiteral("laptop")};
  client.feed(Commands::FileTargets, encodePayload(FileTargets{targets, 5}));

  QCOMPARE(spy.size(), 1);
  QCOMPARE(spy.first().at(0).toStringList(), targets);
  QCOMPARE(spy.first().at(1).toInt(), 5);
  QCOMPARE(controller.fileTargets(), targets);
  QCOMPARE(controller.targetEdges(), 5);
}

void FileTransferControllerTests::receiveRequest_isDecodedIntoProperties()
{
  RecordingClient client;
  FileTransferController controller(&client);

  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);
  client.feed(Commands::FileReceiveRequest, encodePayload(FileReceiveRequest{9, QStringLiteral("报告.pdf"), 2048}));

  QCOMPARE(spy.size(), 1);
  QCOMPARE(spy.first().at(0).value<quint32>(), 9u);
  QCOMPARE(spy.first().at(1).toString(), QStringLiteral("报告.pdf"));
  QCOMPARE(spy.first().at(2).value<qint64>(), qint64(2048));

  const auto request = controller.receiveRequest();
  QCOMPARE(request.id, 9u);
  QCOMPARE(request.name, QStringLiteral("报告.pdf"));
  QCOMPARE(request.size, qint64(2048));
}

void FileTransferControllerTests::switchPauseState_isDecodedIntoProperties()
{
  RecordingClient client;
  FileTransferController controller(&client);

  QSignalSpy spy(&controller, &FileTransferController::switchPauseUpdated);
  client.feed(Commands::SwitchPauseState, encodePayload(SwitchPauseState{true, 17}));

  QCOMPARE(spy.size(), 1);
  QCOMPARE(spy.first().at(0).toBool(), true);
  QCOMPARE(spy.first().at(1).toInt(), 17);
  QCOMPARE(controller.isSwitchPaused(), true);
  QCOMPARE(controller.switchPauseSecondsLeft(), 17);
}

void FileTransferControllerTests::malformedMessages_areDropped()
{
  RecordingClient client;
  FileTransferController controller(&client);

  QSignalSpy statusSpy(&controller, &FileTransferController::transferStatusUpdated);
  QSignalSpy targetsSpy(&controller, &FileTransferController::fileTargetsReceived);
  QSignalSpy requestSpy(&controller, &FileTransferController::fileReceiveRequested);
  QSignalSpy pauseSpy(&controller, &FileTransferController::switchPauseUpdated);

  // not base64url, valid base64url of a non-object, and a payload with a missing field
  client.feed(Commands::FileTransferState, QStringLiteral("not base64!"));
  client.feed(Commands::FileTargets, encodePayload(FileSend{QStringLiteral("a"), QStringLiteral("b")}));
  client.feed(Commands::FileReceiveRequest, encodePayload(FileReceiveRequest{9, QString(), 1}));

  QCOMPARE(statusSpy.size(), 0);
  QCOMPARE(targetsSpy.size(), 0);
  QCOMPARE(requestSpy.size(), 0);
  QCOMPARE(pauseSpy.size(), 0);
  QVERIFY(controller.transferIds().isEmpty());
  QVERIFY(controller.fileTargets().isEmpty());
  QCOMPARE(controller.receiveRequest().id, 0u);
}

void FileTransferControllerTests::unknownCommands_areIgnored()
{
  RecordingClient client;
  FileTransferController controller(&client);

  QSignalSpy statusSpy(&controller, &FileTransferController::transferStatusUpdated);
  client.feed(QStringLiteral("connectionState"), QStringLiteral("connected"));

  QCOMPARE(statusSpy.size(), 0);
  QVERIFY(controller.transferIds().isEmpty());
}

void FileTransferControllerTests::mainWindowConstructorCreatesTheController()
{
  // the main window must not write into the real user configuration during a test
  Settings::setSettingsFile(QStringLiteral("tmp/test/Deskflow.conf"));
  Settings::setStateFile(QStringLiteral("tmp/test/Deskflow.state"));
  Settings::restoreDefaultSettings();
  // keep the certificate generation path out of the test
  Settings::setValue(Settings::Security::TlsEnabled, false);

  // notifications must see transfers from the start, so the controller exists before any core runs
  MainWindow window;
  QVERIFY(window.findChild<FileTransferController *>() != nullptr);
}

void FileTransferControllerTests::targetPlaces_areDecodedIntoProperties()
{
  RecordingClient client;
  FileTransferController controller(&client);

  QSignalSpy lists(&controller, &FileTransferController::fileTargetsReceived);
  QSignalSpy places(&controller, &FileTransferController::fileTargetPlacesReceived);
  qRegisterMetaType<QList<FileTargetPlace>>();

  // a list without places: the signal comes, with nothing in it
  const QStringList targets{QStringLiteral("host"), QStringLiteral("书房")};
  client.feed(Commands::FileTargets, encodePayload(FileTargets{targets, 5}));
  QCOMPARE(lists.size(), 1);
  QCOMPARE(places.size(), 1);
  QVERIFY(places.first().at(0).value<QList<FileTargetPlace>>().isEmpty());
  QVERIFY(controller.fileTargetPlaces().isEmpty());

  // a list with places: both signals carry the same list
  const QList<FileTargetPlace> given{{QStringLiteral("host"), 0, 0, true}, {QStringLiteral("书房"), -1, 1, false}};
  client.feed(Commands::FileTargets, encodePayload(FileTargets{targets, 5, given}));
  QCOMPARE(lists.size(), 2);
  QCOMPARE(places.size(), 2);
  QCOMPARE(places.last().at(0).value<QList<FileTargetPlace>>(), given);
  QCOMPARE(controller.fileTargetPlaces(), given);
  QCOMPARE(controller.fileTargets(), targets);
  QCOMPARE(controller.targetEdges(), 5);
}

QTEST_MAIN(FileTransferControllerTests)

#include "FileTransferControllerTests.moc"
