/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "common/SwitchNoticePayload.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

namespace {

using deskflow::ipc::SwitchNotice;

QJsonObject parse(const QString &argument)
{
  const auto bytes = deskflow::ipc::decodeBase64Url(argument);
  return bytes ? QJsonDocument::fromJson(*bytes).object() : QJsonObject();
}

} // namespace

class SwitchNoticePayloadTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void payload_roundTrips();
  void payload_withoutSource_roundTrips();
  void source_isLeftOutWhenEmpty();
  void payload_acceptsChineseNames();
  void payload_rejectsEmptyComputer();
  void payload_rejectsWrongTypes();
  void payload_rejectsNotAnObject();
  void payload_rejectsMalformedArgument();
  void argument_hasNoSeparatorCharacters();
};

void SwitchNoticePayloadTests::payload_roundTrips()
{
  const SwitchNotice sent{QStringLiteral("laptop"), QStringLiteral("desk")};

  const auto received = deskflow::ipc::decodePayload<SwitchNotice>(deskflow::ipc::encodePayload(sent));

  QVERIFY(received.has_value());
  QCOMPARE(received->computer, QString("laptop"));
  QCOMPARE(received->source, QString("desk"));
  QCOMPARE(*received, sent);
}

void SwitchNoticePayloadTests::payload_withoutSource_roundTrips()
{
  const SwitchNotice sent{QStringLiteral("laptop")};

  const auto received = deskflow::ipc::decodePayload<SwitchNotice>(deskflow::ipc::encodePayload(sent));

  QVERIFY(received.has_value());
  QCOMPARE(received->computer, QString("laptop"));
  QVERIFY(received->source.isEmpty());
}

void SwitchNoticePayloadTests::source_isLeftOutWhenEmpty()
{
  // the core of the first stage knows no source; the GUI of a later version must still read it
  const auto object = parse(deskflow::ipc::encodePayload(SwitchNotice{QStringLiteral("laptop")}));

  QCOMPARE(object.keys(), QStringList{"computer"});
  QCOMPARE(object.value("computer").toString(), QString("laptop"));
}

void SwitchNoticePayloadTests::payload_acceptsChineseNames()
{
  const SwitchNotice sent{QStringLiteral("书房电脑"), QStringLiteral("客厅")};

  const auto received = deskflow::ipc::decodePayload<SwitchNotice>(deskflow::ipc::encodePayload(sent));

  QVERIFY(received.has_value());
  QCOMPARE(received->computer, QString("书房电脑"));
  QCOMPARE(received->source, QString("客厅"));
}

void SwitchNoticePayloadTests::payload_rejectsEmptyComputer()
{
  QVERIFY(
      !deskflow::ipc::decodePayload<SwitchNotice>(deskflow::ipc::encodePayload(SwitchNotice{QString()})).has_value()
  );
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(QString()).has_value());
}

void SwitchNoticePayloadTests::payload_rejectsWrongTypes()
{
  const auto encode = [](const QJsonObject &object) {
    return deskflow::ipc::encodeBase64Url(QJsonDocument(object).toJson(QJsonDocument::Compact));
  };

  const QString computer = QStringLiteral("computer");
  const QString laptop = QStringLiteral("laptop");
  const QString source = QStringLiteral("source");
  // a computer that is not a string, and a source that is neither a string nor absent
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(encode(QJsonObject{{computer, QJsonValue(7)}})).has_value());
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(
               encode(QJsonObject{{computer, laptop}, {source, QJsonValue(7)}})
  ).has_value());
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(
               encode(QJsonObject{{computer, laptop}, {source, QJsonValue(QJsonArray{})}})
  ).has_value());
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(
               encode(QJsonObject{{computer, QJsonValue(QJsonValue::Null)}})
  ).has_value());
}

void SwitchNoticePayloadTests::payload_rejectsNotAnObject()
{
  const auto array = deskflow::ipc::encodeBase64Url(QJsonDocument(QJsonArray{"laptop"}).toJson(QJsonDocument::Compact));
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(array).has_value());

  const auto text = deskflow::ipc::encodeBase64Url(QByteArrayLiteral("\"laptop\""));
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(text).has_value());
}

void SwitchNoticePayloadTests::payload_rejectsMalformedArgument()
{
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(QString()).has_value());
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(QStringLiteral("not base64!")).has_value());
  // valid base64url of bytes that are not JSON
  QVERIFY(!deskflow::ipc::decodePayload<SwitchNotice>(QStringLiteral("AAAA")).has_value());
}

void SwitchNoticePayloadTests::argument_hasNoSeparatorCharacters()
{
  // the message is `command=argument` on one line, so the argument may hold neither `=` nor a newline
  const auto argument = deskflow::ipc::encodePayload(SwitchNotice{QStringLiteral("a=b"), QStringLiteral("c\nd")});

  QVERIFY(!argument.contains(QLatin1Char('=')));
  QVERIFY(!argument.contains(QLatin1Char('\n')));
  QVERIFY(!argument.contains(QLatin1Char('/')));
}

QTEST_GUILESS_MAIN(SwitchNoticePayloadTests)

#include "SwitchNoticePayloadTests.moc"
