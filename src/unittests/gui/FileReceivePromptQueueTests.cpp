/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FileReceivePromptTestHelpers.h"

#include "gui/ipc/CoreIpcClient.h"

#include <QPair>
#include <QSignalSpy>
#include <QStringList>
#include <QTest>

namespace {

using namespace deskflow::ipc;
using deskflow::gui::FileTransferController;
using deskflow::gui::ipc::CoreIpcClient;
using deskflow::gui::test::feed;
using deskflow::gui::test::kNameA;
using deskflow::gui::test::kNameB;
using deskflow::gui::test::requestArgument;
using deskflow::gui::test::requestWithSourceArgument;
using deskflow::gui::test::resolvedArgument;

/**
 * @brief RecordingClient captures the commands instead of writing them to a pipe.
 */
class RecordingClient : public CoreIpcClient
{
public:
  QList<QPair<QString, QString>> m_commands;

protected:
  void sendCommand(const QString &command, const QString &argument) override
  {
    m_commands.append({command, argument});
  }
};

bool isReply(const QPair<QString, QString> &command, quint32 id, bool accept)
{
  const auto reply = decodePayload<FileReceiveReply>(command.second);
  return command.first == Commands::FileReceiveReply && reply.has_value() && reply->id == id && reply->accept == accept;
}

QList<int> requestedIds(const QSignalSpy &spy)
{
  QList<int> ids;
  for (const auto &signal : spy) {
    ids.append(static_cast<int>(signal.at(0).value<quint32>()));
  }
  return ids;
}

} // namespace

class FileReceivePromptQueueTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void requests_areShownOneAtATime();
  void reply_showsTheNextRequest();
  void resolved_showsTheNextRequest();
  void resolved_unknownId_isReportedAndLeavesTheQueueAlone();
  void resolved_allFourReasonsAreReported();
  void request_sameIdTwice_isQueuedOnce();
  void resolved_malformed_isDropped();
  void freshController_startsEmpty();
  void reply_unknownId_sendsTheAnswerAndShowsNothing();
  void requestWithSource_isAnnouncedWithTheSource();
};

void FileReceivePromptQueueTests::requests_areShownOneAtATime()
{
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);

  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(controller, Commands::FileReceiveRequest, requestArgument(2, kNameB));
  feed(controller, Commands::FileReceiveRequest, requestArgument(3, kNameA));

  QCOMPARE(requestedIds(spy), QList<int>({1}));
  QCOMPARE(controller.pendingReceiveRequestIds(), QList<quint32>({1, 2, 3}));
}

void FileReceivePromptQueueTests::reply_showsTheNextRequest()
{
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);

  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(controller, Commands::FileReceiveRequest, requestArgument(2, kNameB));
  controller.replyFileReceive(1, true);

  QCOMPARE(requestedIds(spy), QList<int>({1, 2}));
  QCOMPARE(controller.pendingReceiveRequestIds(), QList<quint32>({2}));
  QCOMPARE(client.m_commands.size(), 1);
  QCOMPARE(client.m_commands.first().first, Commands::FileReceiveReply);
  QVERIFY(isReply(client.m_commands.first(), 1, true));

  controller.replyFileReceive(2, false);
  QCOMPARE(requestedIds(spy), QList<int>({1, 2}));
  QVERIFY(controller.pendingReceiveRequestIds().isEmpty());
  QVERIFY(isReply(client.m_commands.last(), 2, false));
}

void FileReceivePromptQueueTests::resolved_showsTheNextRequest()
{
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);
  QSignalSpy resolvedSpy(&controller, &FileTransferController::fileReceiveResolved);

  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(controller, Commands::FileReceiveRequest, requestArgument(2, kNameB));
  feed(controller, Commands::FileReceiveResolved, resolvedArgument(1, ReceiveResolutionReasons::Cancelled));

  QCOMPARE(requestedIds(spy), QList<int>({1, 2}));
  QCOMPARE(resolvedSpy.size(), 1);
  QCOMPARE(resolvedSpy.first().at(0).value<quint32>(), 1u);
  QCOMPARE(resolvedSpy.first().at(1).toString(), ReceiveResolutionReasons::Cancelled);
  QCOMPARE(controller.pendingReceiveRequestIds(), QList<quint32>({2}));

  // nothing is sent back: the core already ended the request itself
  QVERIFY(client.m_commands.isEmpty());
}

void FileReceivePromptQueueTests::resolved_unknownId_isReportedAndLeavesTheQueueAlone()
{
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);
  QSignalSpy resolvedSpy(&controller, &FileTransferController::fileReceiveResolved);

  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(controller, Commands::FileReceiveRequest, requestArgument(2, kNameB));
  // the request behind the shown one is cancelled: the shown one stays on screen
  feed(controller, Commands::FileReceiveResolved, resolvedArgument(2, ReceiveResolutionReasons::Cancelled));

  QCOMPARE(requestedIds(spy), QList<int>({1}));
  QCOMPARE(resolvedSpy.size(), 1);
  QCOMPARE(controller.pendingReceiveRequestIds(), QList<quint32>({1}));

  // a request this controller never saw, or one answered long ago
  feed(controller, Commands::FileReceiveResolved, resolvedArgument(77, ReceiveResolutionReasons::TimedOut));
  QCOMPARE(resolvedSpy.size(), 2);
  QCOMPARE(requestedIds(spy), QList<int>({1}));
}

void FileReceivePromptQueueTests::resolved_allFourReasonsAreReported()
{
  using deskflow::ipc::ReceiveResolutionReasons;
  const QStringList reasons = {
      ReceiveResolutionReasons::Accepted, ReceiveResolutionReasons::Declined, ReceiveResolutionReasons::TimedOut,
      ReceiveResolutionReasons::Cancelled
  };
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);
  QSignalSpy resolvedSpy(&controller, &FileTransferController::fileReceiveResolved);

  for (const auto &reason : reasons) {
    feed(controller, Commands::FileReceiveRequest, requestArgument(10, kNameA));
    feed(controller, Commands::FileReceiveResolved, resolvedArgument(10, reason));
  }

  QCOMPARE(spy.size(), 4); // one prompt per request, none of them stays behind
  QVERIFY(controller.pendingReceiveRequestIds().isEmpty());
  QCOMPARE(resolvedSpy.size(), 4);
  for (int index = 0; index < reasons.size(); index++) {
    QCOMPARE(resolvedSpy.at(index).at(1).toString(), reasons.at(index));
  }
}

void FileReceivePromptQueueTests::request_sameIdTwice_isQueuedOnce()
{
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);

  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(controller, Commands::FileReceiveRequest, requestArgument(2, kNameB));
  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));

  QCOMPARE(requestedIds(spy), QList<int>({1}));
  QCOMPARE(controller.pendingReceiveRequestIds(), QList<quint32>({1, 2}));

  controller.replyFileReceive(1, true);
  QCOMPARE(requestedIds(spy), QList<int>({1, 2}));
  controller.replyFileReceive(2, true);
  QCOMPARE(requestedIds(spy), QList<int>({1, 2}));
  QVERIFY(controller.pendingReceiveRequestIds().isEmpty());
}

void FileReceivePromptQueueTests::resolved_malformed_isDropped()
{
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);
  QSignalSpy resolvedSpy(&controller, &FileTransferController::fileReceiveResolved);

  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(controller, Commands::FileReceiveResolved, QStringLiteral("not base64!"));
  feed(controller, Commands::FileReceiveResolved, resolvedArgument(1, QStringLiteral("maybe")));

  QCOMPARE(spy.size(), 1);
  QCOMPARE(resolvedSpy.size(), 0);
  QCOMPARE(controller.pendingReceiveRequestIds(), QList<quint32>({1}));
}

void FileReceivePromptQueueTests::freshController_startsEmpty()
{
  // a core restart makes a fresh controller on the same client: nothing of the
  // last core session is pending, and a late end for it changes nothing
  RecordingClient client;
  FileTransferController first(&client);
  feed(first, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  QCOMPARE(first.pendingReceiveRequestIds(), QList<quint32>({1}));

  FileTransferController second(&client);
  QSignalSpy spy(&second, &FileTransferController::fileReceiveRequested);
  QSignalSpy resolvedSpy(&second, &FileTransferController::fileReceiveResolved);
  QVERIFY(second.pendingReceiveRequestIds().isEmpty());
  feed(second, Commands::FileReceiveResolved, resolvedArgument(1, ReceiveResolutionReasons::Accepted));
  QCOMPARE(spy.size(), 0);
  QCOMPARE(resolvedSpy.size(), 1);
  QVERIFY(second.pendingReceiveRequestIds().isEmpty());
}

void FileReceivePromptQueueTests::reply_unknownId_sendsTheAnswerAndShowsNothing()
{
  // the core drops a reply that no longer matches; the GUI sends it just the same
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);

  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  controller.replyFileReceive(9, true);

  QCOMPARE(spy.size(), 1);
  QCOMPARE(client.m_commands.size(), 1);
  QCOMPARE(controller.pendingReceiveRequestIds(), QList<quint32>({1}));
}

void FileReceivePromptQueueTests::requestWithSource_isAnnouncedWithTheSource()
{
  RecordingClient client;
  FileTransferController controller(&client);
  QSignalSpy spy(&controller, &FileTransferController::fileReceiveRequested);

  // the source is the last argument, so a listener that ignores it is told as before
  feed(controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(controller, Commands::FileReceiveRequest, requestWithSourceArgument(2, kNameB, QStringLiteral("studio")));

  QCOMPARE(spy.size(), 1);
  QCOMPARE(spy.first().at(3).toString(), QString());

  controller.replyFileReceive(1, true);
  QCOMPARE(spy.size(), 2);
  QCOMPARE(spy.last().at(3).toString(), QStringLiteral("studio"));
}

QTEST_MAIN(FileReceivePromptQueueTests)

#include "FileReceivePromptQueueTests.moc"
