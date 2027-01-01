/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "common/IpcPayload.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include <limits>

namespace {

using namespace deskflow::ipc;

/**
 * @brief isCleanArgument tells whether text can travel in a `command=argument` line.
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
 * @brief referenceDecode decodes with the standard alphabet, to check the encoder independently.
 */
QByteArray referenceDecode(const QString &text)
{
  auto standard = text;
  standard.replace('-', '+').replace('_', '/');
  while (standard.size() % 4 != 0) {
    standard.append('=');
  }
  return QByteArray::fromBase64(standard.toLatin1());
}

/**
 * @brief decodedEquals tells whether text decodes to the expected bytes.
 */
bool decodedEquals(const QString &text, const QByteArray &expected)
{
  const auto decoded = decodeBase64Url(text);
  return decoded.has_value() && *decoded == expected;
}

/**
 * @brief roundTrips tells whether a payload survives encode then decode unchanged.
 */
template <typename T> bool roundTrips(const T &value)
{
  const auto decoded = decodePayload<T>(encodePayload(value));
  return decoded.has_value() && encodePayload(*decoded) == encodePayload(value);
}

/**
 * @brief encodedObject encodes a JSON object the way a peer would.
 */
QString encodedObject(const QJsonObject &object)
{
  return encodeBase64Url(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

const QString kExtra = QStringLiteral("extra");
const QString kId = QStringLiteral("id");
const QString kError = QStringLiteral("error");
const QString kReason = QStringLiteral("reason");

} // namespace

class IpcPayloadTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void encode_empty_isEmpty();
  void encode_knownVectors();
  void encode_usesUrlAlphabetWithoutPadding();
  void encode_neverNeedsPaddingOrNewline();
  void roundTrip_arbitraryBytes();
  void roundTrip_textWithChineseAndEquals();
  void decode_empty_isEmpty();
  void decode_rejectsInvalidText();
  void encodePayload_hasNoForbiddenCharacters();
  void payload_roundTrip_allTypes();
  void payload_unknownField_isIgnored();
  void payload_missingOrWrongField_isRejected();
  void fileSettings_pasteEnabled_roundTrips();
  void fileSettings_withoutPasteKey_readsAsOff();
  void fileSettings_pasteKeyOfWrongType_isRejected();
  void fileTransferState_name_isOptional();
  void fileTransferState_peerPathRole_areOptional();
  void fileTransferState_statesAreSharedWords();
  void fileTransferState_reasonsAreSharedWords();
  void fileReceiveResolved_reasonsAreSharedWords();
  void fileReceiveResolved_unknownReason_isRejected();
  void fileReceiveRequest_source_isOptional();
  void payload_invalidValues_areRejected();
  void payload_rejectsNonObjectJson();
};

void IpcPayloadTests::encode_empty_isEmpty()
{
  const auto text = encodeBase64Url(QByteArray());
  QCOMPARE(text, QString());
  QVERIFY(decodedEquals(text, QByteArray()));
}

void IpcPayloadTests::encode_knownVectors()
{
  // RFC 4648 test vectors, with the padding removed.
  QCOMPARE(encodeBase64Url(QByteArray("f")), QStringLiteral("Zg"));
  QCOMPARE(encodeBase64Url(QByteArray("fo")), QStringLiteral("Zm8"));
  QCOMPARE(encodeBase64Url(QByteArray("foo")), QStringLiteral("Zm9v"));
  QCOMPARE(encodeBase64Url(QByteArray("foob")), QStringLiteral("Zm9vYg"));
  QCOMPARE(encodeBase64Url(QByteArray("fooba")), QStringLiteral("Zm9vYmE"));
  QCOMPARE(encodeBase64Url(QByteArray("foobar")), QStringLiteral("Zm9vYmFy"));
}

void IpcPayloadTests::encode_usesUrlAlphabetWithoutPadding()
{
  // 0xfb 0xff is "+/8=" in the standard alphabet.
  const auto text = encodeBase64Url(QByteArrayLiteral("\xfb\xff"));
  QCOMPARE(text, QStringLiteral("-_8"));
}

void IpcPayloadTests::encode_neverNeedsPaddingOrNewline()
{
  for (int length = 1; length <= 64; length++) {
    const auto text = encodeBase64Url(QByteArray(length, '\xff'));
    QVERIFY2(isCleanArgument(text), qPrintable(text));
    const int expectedRemainder = (length % 3) == 1 ? 2 : (length % 3) == 2 ? 3 : 0;
    QCOMPARE(text.size() % 4, static_cast<qsizetype>(expectedRemainder));
  }
}

void IpcPayloadTests::roundTrip_arbitraryBytes()
{
  QByteArray bytes;
  for (int value = 0; value < 256; value++) {
    bytes.append(static_cast<char>(value));
  }
  bytes.append(bytes).append(bytes);

  const auto text = encodeBase64Url(bytes);
  QCOMPARE(referenceDecode(text), bytes);
  QVERIFY(decodedEquals(text, bytes));
}

void IpcPayloadTests::roundTrip_textWithChineseAndEquals()
{
  const QByteArray bytes = QStringLiteral("报告=最终 版=答案=q=é\n\r").toUtf8();
  const auto text = encodeBase64Url(bytes);
  QVERIFY(!text.contains('='));
  QVERIFY(!text.contains('\n'));
  QVERIFY(!text.contains('+'));
  QVERIFY(!text.contains('/'));
  QCOMPARE(referenceDecode(text), bytes);
  QVERIFY(decodedEquals(text, bytes));
}

void IpcPayloadTests::decode_empty_isEmpty()
{
  QVERIFY(decodedEquals(QString(), QByteArray()));
}

void IpcPayloadTests::decode_rejectsInvalidText()
{
  QVERIFY(!decodeBase64Url(QStringLiteral("Zg=")).has_value());   // padding
  QVERIFY(!decodeBase64Url(QStringLiteral("Zm9=")).has_value());  // padding
  QVERIFY(!decodeBase64Url(QStringLiteral("Z+8")).has_value());   // standard alphabet
  QVERIFY(!decodeBase64Url(QStringLiteral("Z/8")).has_value());   // standard alphabet
  QVERIFY(!decodeBase64Url(QStringLiteral("Zm9\n")).has_value()); // newline
  QVERIFY(!decodeBase64Url(QStringLiteral("Zg ")).has_value());   // space
  QVERIFY(!decodeBase64Url(QStringLiteral("报告")).has_value());  // non-ASCII
  QVERIFY(!decodeBase64Url(QStringLiteral("Z")).has_value());     // impossible length
  QVERIFY(!decodeBase64Url(QStringLiteral("Zm9vY")).has_value()); // impossible length
}

void IpcPayloadTests::encodePayload_hasNoForbiddenCharacters()
{
  FileSend file;
  file.target = QStringLiteral("书房电脑=1");
  file.path = QStringLiteral("C:/用户/报告 = 最终 版/a=b.txt");
  const auto argument = encodePayload(file);

  QVERIFY(!argument.isEmpty());
  QVERIFY2(isCleanArgument(argument), qPrintable(argument));
  const auto decoded = decodePayload<FileSend>(argument);
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->target, file.target);
  QCOMPARE(decoded->path, file.path);
}

void IpcPayloadTests::payload_roundTrip_allTypes()
{
  QVERIFY(roundTrips(FileSettings{true, QStringLiteral("D:/下载"), true, 2048}));
  QVERIFY(roundTrips(FileSettings{false, QString(), false, 0}));
  QVERIFY(roundTrips(FileSettings{true, QStringLiteral("D:/下载"), true, 2048, 0, true}));
  QVERIFY(roundTrips(FileSettings{false, QString(), false, 0, 0, true}));
  QVERIFY(roundTrips(FileSend{QStringLiteral("laptop"), QStringLiteral("/tmp/a b=c.txt")}));
  QVERIFY(roundTrips(FileCancel{7}));
  QVERIFY(roundTrips(FileReceiveReply{std::numeric_limits<quint32>::max(), false}));
  QVERIFY(roundTrips(SwitchPause{30}));
  QVERIFY(roundTrips(FileTargets{{QStringLiteral("a,b"), QStringLiteral("报告")}, 12}));
  QVERIFY(roundTrips(FileTargets{QStringList{}, 0}));
  QVERIFY(roundTrips(FileReceiveRequest{9, QStringLiteral("name (1).txt"), 4294967296LL}));
  QVERIFY(roundTrips(FileReceiveResolved{9, ReceiveResolutionReasons::Accepted}));
  QVERIFY(roundTrips(FileTransferState{9, QStringLiteral("sending"), 8192, 4294967296LL, QString()}));
  QVERIFY(roundTrips(FileTransferState{9, TransferStates::Failed, 10, 20, QStringLiteral("disk"), QString()}));
  QVERIFY(
      roundTrips(FileTransferState{9, TransferStates::Received, 8192, 8192, QString(), QStringLiteral("报告 (2).txt")})
  );
  QVERIFY(roundTrips(SwitchPauseState{true, 25}));
}

void IpcPayloadTests::payload_unknownField_isIgnored()
{
  const FileCancel cancel{3};
  auto object = toJson(cancel);
  object.insert(kExtra, 1);
  QVERIFY(roundTrips(cancel));
  const auto decoded = decodePayload<FileCancel>(encodedObject(object));
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->id, cancel.id);
}

void IpcPayloadTests::payload_missingOrWrongField_isRejected()
{
  const auto object = toJson(FileSettings{true, QStringLiteral("dir"), true, 10});
  QVERIFY(decodePayload<FileSettings>(encodedObject(object)).has_value());

  for (const auto &key : object.keys()) {
    auto missing = object;
    missing.remove(key);
    QVERIFY2(!decodePayload<FileSettings>(encodedObject(missing)).has_value(), qPrintable(key));
  }

  auto wrongType = object;
  wrongType.insert(QStringLiteral("enabled"), QStringLiteral("yes"));
  QVERIFY(!decodePayload<FileSettings>(encodedObject(wrongType)).has_value());

  // The error text is optional on a transfer state.
  auto withoutError = toJson(FileTransferState{1, QStringLiteral("done"), 1, 1, QStringLiteral("x"), QString()});
  withoutError.remove(kError);
  QVERIFY(decodePayload<FileTransferState>(encodedObject(withoutError)).has_value());
}
void IpcPayloadTests::fileSettings_pasteEnabled_roundTrips()
{
  // the paste switch rides along only while it is on, like the send cap
  const FileSettings on{true, QStringLiteral("dir"), false, 512, 0, true};
  QVERIFY(toJson(on).value(QStringLiteral("pasteEnabled")).toBool());
  const auto decoded = decodePayload<FileSettings>(encodePayload(on));
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->pasteEnabled, true);
  const FileSettings off{true, QStringLiteral("dir"), false, 512, 0, false};
  QVERIFY(!toJson(off).contains(QStringLiteral("pasteEnabled")));
  const auto decodedOff = decodePayload<FileSettings>(encodePayload(off));
  QVERIFY(decodedOff.has_value());
  QCOMPARE(decodedOff->pasteEnabled, false);
}
void IpcPayloadTests::fileSettings_withoutPasteKey_readsAsOff()
{
  // a GUI of a version before the paste switch sends none of it, which reads as off
  auto object = toJson(FileSettings{true, QStringLiteral("dir"), false, 512, 0, true});
  object.remove(QStringLiteral("pasteEnabled"));
  const auto decoded = decodePayload<FileSettings>(encodedObject(object));
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->enabled, true);
  QCOMPARE(decoded->pasteEnabled, false);
}
void IpcPayloadTests::fileSettings_pasteKeyOfWrongType_isRejected()
{
  auto object = toJson(FileSettings{true, QStringLiteral("dir"), false, 512, 0, true});
  object.insert(QStringLiteral("pasteEnabled"), QStringLiteral("yes"));
  QVERIFY(!decodePayload<FileSettings>(encodedObject(object)).has_value());
}

void IpcPayloadTests::fileTransferState_name_isOptional()
{
  // A core that does not know the name sends no key, and an empty name adds none.
  auto withoutName = toJson(FileTransferState{5, TransferStates::Receiving, 1, 9, QString(), QString()});
  QVERIFY(!withoutName.contains(QStringLiteral("name")));
  auto decoded = decodePayload<FileTransferState>(encodedObject(withoutName));
  QVERIFY(decoded.has_value());
  QVERIFY(decoded->name.isEmpty());

  // A payload with the name keeps it; an older reader treats the key as unknown.
  const FileTransferState state{5, TransferStates::Received,   9,
                                9, QStringLiteral("disk (2)"), QStringLiteral("a b.txt")};
  QVERIFY(roundTrips(state));
  decoded = decodePayload<FileTransferState>(encodePayload(state));
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->name, QStringLiteral("a b.txt"));

  auto wrongType = toJson(state);
  wrongType.insert(QStringLiteral("name"), 7);
  QVERIFY(!decodePayload<FileTransferState>(encodedObject(wrongType)).has_value());
}

void IpcPayloadTests::fileTransferState_peerPathRole_areOptional()
{
  // A core of a version before the three sends none of the keys, and empty
  // values add none: the payload reads as it always did.
  auto bare = toJson(FileTransferState{5, TransferStates::Receiving, 1, 9, QString(), QString()});
  QVERIFY(!bare.contains(QStringLiteral("peer")));
  QVERIFY(!bare.contains(QStringLiteral("path")));
  QVERIFY(!bare.contains(QStringLiteral("role")));
  auto decoded = decodePayload<FileTransferState>(encodedObject(bare));
  QVERIFY(decoded.has_value());
  QVERIFY(decoded->peer.isEmpty());
  QVERIFY(decoded->path.isEmpty());
  QVERIFY(decoded->role.isEmpty());

  // All three travel and come back, with a peer and a path of Chinese text.
  FileTransferState state;
  state.id = 5;
  state.state = TransferStates::Receiving;
  state.transferred = 9;
  state.size = 9;
  state.name = QStringLiteral("报告 (2).txt");
  state.peer = QStringLiteral("笔记本电脑");
  state.path = QStringLiteral("D:/下载/报告 (2).txt");
  state.role = TransferStates::Receiving;
  QVERIFY(roundTrips(state));
  decoded = decodePayload<FileTransferState>(encodePayload(state));
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->peer, QStringLiteral("笔记本电脑"));
  QCOMPARE(decoded->path, QStringLiteral("D:/下载/报告 (2).txt"));
  QCOMPARE(decoded->role, TransferStates::Receiving);

  // A payload with some of the three keeps them; each key stands alone.
  auto onlyPeer = toJson(state);
  onlyPeer.remove(QStringLiteral("path"));
  onlyPeer.remove(QStringLiteral("role"));
  decoded = decodePayload<FileTransferState>(encodedObject(onlyPeer));
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->peer, QStringLiteral("笔记本电脑"));
  QVERIFY(decoded->path.isEmpty());
  QVERIFY(decoded->role.isEmpty());

  // A key that is not a text is rejected, as the other optional keys are.
  auto wrongType = toJson(state);
  wrongType.insert(QStringLiteral("role"), 7);
  QVERIFY(!decodePayload<FileTransferState>(encodedObject(wrongType)).has_value());
}

void IpcPayloadTests::fileTransferState_statesAreSharedWords()
{
  // Both cores and the GUI read these words; the literals are the wire contract.
  QCOMPARE(TransferStates::Sending, QStringLiteral("sending"));
  QCOMPARE(TransferStates::Receiving, QStringLiteral("receiving"));
  QCOMPARE(TransferStates::Finished, QStringLiteral("finished"));
  QCOMPARE(TransferStates::Failed, QStringLiteral("failed"));
  QCOMPARE(TransferStates::Cancelled, QStringLiteral("cancelled"));
  QCOMPARE(TransferStates::Received, QStringLiteral("received"));
}

void IpcPayloadTests::fileTransferState_reasonsAreSharedWords()
{
  // A refusal by policy is a failure that carries its word; with a protocol
  // result code the error is "word (code)".
  QCOMPARE(TransferReasons::Disabled, QStringLiteral("disabled"));
  QCOMPARE(TransferReasons::Busy, QStringLiteral("busy"));
  QCOMPARE(TransferReasons::TooLarge, QStringLiteral("too-large"));
  QCOMPARE(TransferReasons::NoTarget, QStringLiteral("no-target"));
  QCOMPARE(TransferReasons::OldVersion, QStringLiteral("old-version"));
  QCOMPARE(TransferReasons::PeerRejected, QStringLiteral("peer-rejected"));
  QCOMPARE(TransferReasons::PeerCancelled, QStringLiteral("peer-cancelled"));
  QCOMPARE(TransferReasons::Cancelled, QStringLiteral("cancelled"));
  QCOMPARE(TransferReasons::Stalled, QStringLiteral("stalled"));
  QCOMPARE(TransferReasons::PeerGone, QStringLiteral("peer-gone"));
  QCOMPARE(TransferReasons::Digest, QStringLiteral("digest"));
  QCOMPARE(TransferReasons::Disk, QStringLiteral("disk"));
  QCOMPARE(TransferReasons::NoResult, QStringLiteral("no-result"));
  QCOMPARE(TransferReasons::InvalidData, QStringLiteral("invalid-data"));
  QCOMPARE(TransferReasons::Ask, QStringLiteral("ask"));

  const FileTransferState state{
      3, TransferStates::Failed, 0, 12, TransferReasons::PeerRejected + QStringLiteral(" (2)"), QString()
  };
  const auto decoded = decodePayload<FileTransferState>(encodePayload(state));
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->state, TransferStates::Failed);
  QCOMPARE(decoded->error, QStringLiteral("peer-rejected (2)"));
}

void IpcPayloadTests::fileReceiveResolved_reasonsAreSharedWords()
{
  // The core ends a receive request with one of these words and the GUI closes
  // the matching prompt; the word reaches the user as a sentence.
  const QStringList reasons = {
      QStringLiteral("accepted"), QStringLiteral("declined"), QStringLiteral("timeout"), QStringLiteral("cancelled")
  };
  QCOMPARE(ReceiveResolutionReasons::Accepted, reasons.at(0));
  QCOMPARE(ReceiveResolutionReasons::Declined, reasons.at(1));
  QCOMPARE(ReceiveResolutionReasons::TimedOut, reasons.at(2));
  QCOMPARE(ReceiveResolutionReasons::Cancelled, reasons.at(3));

  for (const auto &reason : reasons) {
    QJsonObject object;
    object.insert(kId, 12);
    object.insert(kReason, reason);
    const auto decoded = decodePayload<FileReceiveResolved>(encodedObject(object));
    QVERIFY2(decoded.has_value(), qPrintable(reason));
    QCOMPARE(decoded->id, 12u);
    QCOMPARE(decoded->reason, reason);
  }
}

void IpcPayloadTests::fileReceiveResolved_unknownReason_isRejected()
{
  const auto resolved = [this](const QJsonValue &id, const QJsonValue &reason) {
    QJsonObject object;
    object.insert(kId, id);
    object.insert(kReason, reason);
    return decodePayload<FileReceiveResolved>(encodedObject(object)).has_value();
  };

  QVERIFY(!resolved(12, QStringLiteral("maybe")));
  QVERIFY(!resolved(12, QString())); // empty reason
  QVERIFY(!resolved(12, 5)); // not a string
  QVERIFY(!resolved(0, ReceiveResolutionReasons::Cancelled)); // 0 is not a request id
  QVERIFY(!resolved(12, QJsonValue(QJsonValue::Undefined))); // reason left out
}

void IpcPayloadTests::fileReceiveRequest_source_isOptional()
{
  // the source is left out when the core does not send one, so an older core reads as before
  const FileReceiveRequest bare{9, QStringLiteral("a.txt"), 12};
  QVERIFY(roundTrips(bare));
  QVERIFY(!toJson(bare).contains(QStringLiteral("source")));

  const FileReceiveRequest withSource{9, QStringLiteral("a.txt"), 12, QStringLiteral("studio")};
  QVERIFY(roundTrips(withSource));
  QCOMPARE(decodePayload<FileReceiveRequest>(encodePayload(withSource))->source, QStringLiteral("studio"));

  // a source that is present must be a string
  auto object = toJson(withSource);
  object.insert(QStringLiteral("source"), 5);
  QVERIFY(!decodePayload<FileReceiveRequest>(encodedObject(object)).has_value());
}

void IpcPayloadTests::payload_invalidValues_areRejected()
{
  QVERIFY(!decodePayload<FileCancel>(encodePayload(FileCancel{0})).has_value()); // 0 is not a transfer id
  QVERIFY(decodePayload<FileCancel>(encodePayload(FileCancel{1})).has_value());

  QVERIFY(!decodePayload<SwitchPause>(encodePayload(SwitchPause{MaxPauseSeconds + 1})).has_value());
  QVERIFY(!decodePayload<SwitchPause>(encodePayload(SwitchPause{-1})).has_value());
  QVERIFY(decodePayload<SwitchPause>(encodePayload(SwitchPause{0})).has_value());

  QVERIFY(!decodePayload<FileSend>(encodePayload(FileSend{QString(), QStringLiteral("a")})).has_value());
  QVERIFY(!decodePayload<FileSend>(encodePayload(FileSend{QStringLiteral("a"), QString()})).has_value());

  QVERIFY(!decodePayload<FileTargets>(encodePayload(FileTargets{QStringList{QString()}, 0})).has_value());
  QStringList many;
  for (qsizetype index = 0; index <= MaxTargets; index++) {
    many.append(QStringLiteral("t"));
  }
  QVERIFY(!decodePayload<FileTargets>(encodePayload(FileTargets{many, 0})).has_value());
  QVERIFY(!decodePayload<FileSettings>(encodePayload(FileSettings{true, QStringLiteral("d"), false, -1})).has_value());

  auto fractional = toJson(FileCancel{3});
  fractional.insert(kId, 1.5);
  QVERIFY(!decodePayload<FileCancel>(encodedObject(fractional)).has_value());
}

void IpcPayloadTests::payload_rejectsNonObjectJson()
{
  QVERIFY(!decodePayload<FileCancel>(QString()).has_value());              // no argument
  QVERIFY(!decodePayload<FileCancel>(QStringLiteral("!!!!")).has_value()); // not base64url
  QVERIFY(!decodePayload<FileCancel>(QStringLiteral("Zg")).has_value());   // "f" is not JSON
  QVERIFY(!decodePayload<FileCancel>(encodedObject(QJsonObject())).has_value());
  QVERIFY(!decodePayload<FileCancel>(encodeBase64Url(QByteArray("[1]"))).has_value());
}

QTEST_GUILESS_MAIN(IpcPayloadTests)

#include "IpcPayloadTests.moc"
