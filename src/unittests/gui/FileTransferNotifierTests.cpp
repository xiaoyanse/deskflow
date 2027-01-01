/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/FileTransferNotifier.h"
#include "deskflow/filetransfer/FileSessionTypes.h"

#include "common/IpcPayload.h"
#include "common/Settings.h"
#include "gui/core/FileTransferController.h"
#include "gui/ipc/CoreIpcClient.h"

#include <QPair>
#include <QStringList>
#include <QTest>
#include <QTranslator>

#include <algorithm>

namespace {

using namespace deskflow::ipc;
using deskflow::filetransfer::PasteReasons;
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
 * @brief pasteWords are the reason words of a paste transfer, in the order of
 *        the texts that go with them.
 */
const QStringList pasteWords = {
    PasteReasons::NoAnswer,    PasteReasons::Expired,    PasteReasons::Used,       PasteReasons::Changed,
    PasteReasons::SourceOff,   PasteReasons::Unreadable, PasteReasons::Aborted,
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
  void failureText_mapsKnownWords_andShowsPlainFailureForUnknown();
  void failureText_mapsEveryPasteReason();
  void failureText_zhTranslationsLoad();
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

void FileTransferNotifierTests::failureText_mapsKnownWords_andShowsPlainFailureForUnknown()
{
  const auto known = FileTransferNotifier::failureText(TransferReasons::PeerRejected);
  QVERIFY(!known.isEmpty());
  QVERIFY(known != TransferReasons::PeerRejected);

  // a reason with a protocol result code renders the same as the bare word
  QCOMPARE(FileTransferNotifier::failureText(QStringLiteral("%1 (5)").arg(TransferReasons::PeerRejected)), known);

  // every word the core sent before the paste reasons still reads as its own text
  const QStringList oldWords = {
      TransferReasons::Disabled,      TransferReasons::Busy,         TransferReasons::TooLarge,
      TransferReasons::NoTarget,      TransferReasons::OldVersion,   TransferReasons::PeerRejected,
      TransferReasons::PeerCancelled, TransferReasons::Cancelled,    TransferReasons::Stalled,
      TransferReasons::PeerGone,      TransferReasons::Digest,       TransferReasons::Disk,
      TransferReasons::NoResult,      TransferReasons::InvalidData,  TransferReasons::Ask,
  };
  QStringList texts;
  for (const auto &word : oldWords) {
    const auto text = FileTransferNotifier::failureText(word);
    QVERIFY2(!text.isEmpty(), qPrintable(word));
    QVERIFY2(text != word, qPrintable(word));
    texts << text;
  }
  // one text per word
  for (int i = 0; i < texts.size(); ++i) {
    for (int j = 0; j < i; ++j) {
      QVERIFY2(texts[i] != texts[j], qPrintable(oldWords[i]));
    }
  }

  // a word the notifier does not know never shows as a code
  const auto plain = FileTransferNotifier::tr("Transfer failed");
  QVERIFY(!plain.isEmpty());
  const QStringList unknownWords = {
      QStringLiteral("mystery-word"), QStringLiteral("paste-tomorrow"), QStringLiteral("unanswered"),
      QStringLiteral("x (7)"), QString(),
  };
  for (const auto &word : unknownWords) {
    const auto text = FileTransferNotifier::failureText(word);
    QCOMPARE(text, plain);
    // the empty reason is the plain text too; any other word is not part of it
    QVERIFY2(word.isEmpty() || !text.contains(word), qPrintable(word));
  }
}

void FileTransferNotifierTests::failureText_mapsEveryPasteReason()
{
  QStringList texts;
  for (const auto &word : pasteWords) {
    const auto text = FileTransferNotifier::failureText(word);
    QVERIFY2(!text.isEmpty(), qPrintable(word));
    QVERIFY2(text != word && !text.contains(word), qPrintable(word));
    QVERIFY2(text != FileTransferNotifier::tr("Transfer failed"), qPrintable(word));
    // the other computer is where it went wrong, for every word but the last
    if (word != PasteReasons::Aborted) {
      QVERIFY2(text.contains(QStringLiteral("other computer")), qPrintable(word));
    }
    // a reason with a protocol result code renders the same as the bare word
    QCOMPARE(FileTransferNotifier::failureText(QStringLiteral("%1 (7)").arg(word)), text);
    texts << text;
  }
  // one text per word
  for (int i = 0; i < texts.size(); ++i) {
    for (int j = 0; j < i; ++j) {
      QVERIFY2(texts[i] != texts[j], qPrintable(pasteWords[i]));
    }
  }
  // what the texts say, word by word
  const QStringList expected = {
      QStringLiteral("The other computer did not answer"),
      QStringLiteral("The copied content expired; copy it again on the other computer"),
      QStringLiteral("The copied content was already used; copy it again on the other computer"),
      QStringLiteral("The file changed on the other computer"),
      QStringLiteral("The other computer has paste file transfer turned off"),
      QStringLiteral("The file could not be read on the other computer"),
      QStringLiteral("The paste was cancelled"),
  };
  QCOMPARE(texts, expected);
}

void FileTransferNotifierTests::failureText_zhTranslationsLoad()
{
  // the built catalogue is handed over by the build; a build without it has nothing to load
  const auto dir = qEnvironmentVariable("DESKFLOW_TEST_QM_DIR");
  if (dir.isEmpty()) {
    QSKIP("DESKFLOW_TEST_QM_DIR is not set; the translation catalogue was not built");
  }

  QTranslator translator;
  QVERIFY2(translator.load("deskflow_zh_CN", dir), qPrintable(dir));
  QCoreApplication::installTranslator(&translator);

  // the past reasons read in Chinese, one text per word, none left as a code
  QStringList texts;
  const QStringList expected = {
      QStringLiteral("源电脑没有回应"),
      QStringLiteral("内容已过期，请在源电脑重新复制"),
      QStringLiteral("已被使用过，请重新复制"),
      QStringLiteral("文件已变化"),
      QStringLiteral("源电脑未启用粘贴传文件"),
      QStringLiteral("源电脑上读不出该文件"),
      QStringLiteral("粘贴传文件已中止"),
  };
  for (int i = 0; i < pasteWords.size(); ++i) {
    const auto text = FileTransferNotifier::failureText(pasteWords[i]);
    QCOMPARE(text, expected[i]);
    texts << text;
  }
  const auto unknown = QStringLiteral("mystery-word");
  QCOMPARE(FileTransferNotifier::failureText(unknown), QStringLiteral("传输失败"));
  // a word of before keeps the Chinese text it always had
  const QStringList oldWords = {
      TransferReasons::Disabled,      TransferReasons::Busy,        TransferReasons::TooLarge,
      TransferReasons::NoTarget,      TransferReasons::OldVersion,  TransferReasons::PeerRejected,
      TransferReasons::PeerCancelled, TransferReasons::Cancelled,   TransferReasons::Stalled,
      TransferReasons::PeerGone,      TransferReasons::Digest,      TransferReasons::Disk,
      TransferReasons::NoResult,      TransferReasons::InvalidData, TransferReasons::Ask,
  };
  const QStringList oldZh = {
      QStringLiteral("此计算机已关闭文件传输"),
      QStringLiteral("对方计算机正忙"),
      QStringLiteral("文件超过了大小限制"),
      QStringLiteral("未找到目标计算机"),
      QStringLiteral("对方计算机的版本不支持文件传输"),
      QStringLiteral("对方计算机拒绝了传输"),
      QStringLiteral("对方计算机取消了传输"),
      QStringLiteral("传输已取消"),
      QStringLiteral("传输已停滞"),
      QStringLiteral("对方计算机已断开连接"),
      QStringLiteral("收到的文件未通过完整性校验"),
      QStringLiteral("磁盘空间不足，无法保存收到的文件"),
      QStringLiteral("传输已结束，但没有结果"),
      QStringLiteral("收到的文件包含无效数据"),
      QStringLiteral("对方计算机要求先询问")
  };
  QCOMPARE(oldWords.size(), oldZh.size());
  for (int i = 0; i < oldWords.size(); ++i) {
    QCOMPARE(FileTransferNotifier::failureText(oldWords[i]), oldZh[i]);
  }
  QCOMPARE(FileTransferNotifier::failureText(TransferReasons::PeerRejected), QStringLiteral("对方计算机拒绝了传输"));
  for (int i = 0; i < texts.size(); ++i) {
    for (int j = 0; j < i; ++j) {
      QVERIFY2(texts[i] != texts[j], qPrintable(pasteWords[i]));
    }
  }
  QCoreApplication::removeTranslator(&translator);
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
