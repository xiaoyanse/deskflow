/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileAskGate.h"

#include "FileMessageTestFakes.h"

#include <QTest>

#include <string>

using namespace deskflow;
using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

const std::string Body = "abcde";
constexpr double Timeout = 20.0;

//! a and b stand for the two connections the offers come on.
const int a = 0;
const int b = 0;

FileOfferMsg offer(uint32_t wireId)
{
  return offerOf(wireId, Body.size());
}

} // namespace

class FileAskGateTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();

  void hold_keepsTheOfferUntilItIsAnswered();
  void reply_ofAnUnknownRequest_isNothing();
  void takeWire_takesTheOfferTheSenderWithdrew();
  void takeOf_takesEveryOfferOfTheConnection();
  void expire_takesWhatPassedTheDeadlineAndNothingEarlier();
  void gate_isFullAfterFourOffers();
  void reply_runsTheAcceptOutsideTheGate();

private:
  //! m_now is the clock of every gate: the tests turn it.
  double m_now = 100.0;
};

void FileAskGateTests::initTestCase()
{
}

void FileAskGateTests::hold_keepsTheOfferUntilItIsAnswered()
{
  FileAskGate gate([this] { return m_now; }, Timeout);
  int accepted = 0;
  QVERIFY(gate.hold(&a, 1, offer(7), [&accepted] { ++accepted; }));

  QVERIFY(gate.holds(&a, 7));
  QVERIFY(!gate.holds(&b, 7));
  QVERIFY(!gate.holds(&a, 8));
  QCOMPARE(gate.size(), size_t(1));
  // kept means not taken: the accept did not run
  QCOMPARE(accepted, 0);

  const auto request = gate.reply(1);
  QVERIFY(request.has_value());
  QVERIFY(request->key == &a);
  QCOMPARE(request->guiId, quint32(1));
  QCOMPARE(request->offer.transferId, 7u);
  QCOMPARE(request->offer.fileName, std::string("notes.txt"));
  QCOMPARE(gate.size(), size_t(0));
  QVERIFY(!gate.holds(&a, 7));
  request->accept();
  QCOMPARE(accepted, 1);
}

void FileAskGateTests::reply_ofAnUnknownRequest_isNothing()
{
  FileAskGate gate([this] { return m_now; }, Timeout);
  QVERIFY(gate.hold(&a, 1, offer(7), [] {}));
  QVERIFY(!gate.reply(2).has_value());
  QCOMPARE(gate.size(), size_t(1));
}

void FileAskGateTests::takeWire_takesTheOfferTheSenderWithdrew()
{
  FileAskGate gate([this] { return m_now; }, Timeout);
  QVERIFY(gate.hold(&a, 1, offer(7), [] {}));
  QVERIFY(gate.hold(&b, 2, offer(7), [] {}));

  // the same number on another connection is another offer
  QVERIFY(!gate.takeWire(&a, 8).has_value());
  QVERIFY(gate.takeWire(&a, 7).has_value());
  QVERIFY(!gate.takeWire(&a, 7).has_value());
  QCOMPARE(gate.size(), size_t(1));
  QVERIFY(gate.holds(&b, 7));
}

void FileAskGateTests::takeOf_takesEveryOfferOfTheConnection()
{
  FileAskGate gate([this] { return m_now; }, Timeout);
  QVERIFY(gate.hold(&a, 1, offer(7), [] {}));
  QVERIFY(gate.hold(&a, 2, offer(8), [] {}));
  QVERIFY(gate.hold(&b, 3, offer(7), [] {}));

  const auto taken = gate.takeOf(&a);
  QCOMPARE(taken.size(), size_t(2));
  QCOMPARE(taken.at(0).guiId, quint32(1));
  QCOMPARE(taken.at(1).guiId, quint32(2));
  QVERIFY(gate.takeOf(&a).empty());
  QCOMPARE(gate.size(), size_t(1));
  QVERIFY(gate.holds(&b, 7));
}

void FileAskGateTests::expire_takesWhatPassedTheDeadlineAndNothingEarlier()
{
  FileAskGate gate([this] { return m_now; }, Timeout);
  QVERIFY(gate.hold(&a, 1, offer(7), [] {}));
  m_now += 10.0;
  QVERIFY(gate.hold(&b, 2, offer(8), [] {}));
  m_now = 100.0 + Timeout - 1.0;
  QVERIFY(gate.expire().empty());

  // the deadline is the time of the hold plus the timeout, to the second
  m_now += 1.0;
  const auto expired = gate.expire();
  QCOMPARE(expired.size(), size_t(1));
  QCOMPARE(expired.at(0).guiId, quint32(1));
  QCOMPARE(gate.size(), size_t(1));
  QVERIFY(gate.holds(&b, 8));

  m_now += Timeout;
  QCOMPARE(gate.expire().size(), size_t(1));
  QCOMPARE(gate.size(), size_t(0));
}

void FileAskGateTests::gate_isFullAfterFourOffers()
{
  FileAskGate gate([this] { return m_now; }, Timeout);
  for (quint32 id = 1; id <= 4; id++) {
    QVERIFY(gate.hold(&a, id, offer(id), [] {}));
  }
  QCOMPARE(gate.size(), MaxPendingAsks);

  // the fifth is not kept, in each way it is offered
  QVERIFY(!gate.hold(&a, 5, offer(5), [] {}));
  QVERIFY(!gate.hold(&b, 5, offer(5), [] {}));
  QCOMPARE(gate.size(), MaxPendingAsks);
  QVERIFY(!gate.holds(&a, 5));

  // a place opens when a request ends
  QVERIFY(gate.reply(3).has_value());
  QVERIFY(gate.hold(&b, 5, offer(5), [] {}));
  QCOMPARE(gate.size(), MaxPendingAsks);
}

void FileAskGateTests::reply_runsTheAcceptOutsideTheGate()
{
  FileAskGate gate([this] { return m_now; }, Timeout);
  size_t sizeWhileAccepting = MaxPendingAsks;
  QVERIFY(gate.hold(&a, 1, offer(7), [&gate, &sizeWhileAccepting] {
    sizeWhileAccepting = gate.size();
    QVERIFY(gate.hold(&a, 2, offer(8), [] {}));
  }));
  const auto request = gate.reply(1);
  QVERIFY(request.has_value());
  request->accept();

  // the request left before its accept ran, so one that the accept makes
  // finds the gate short of it and is kept
  QCOMPARE(sizeWhileAccepting, size_t(0));
  QCOMPARE(gate.size(), size_t(1));
  QVERIFY(gate.holds(&a, 8));
}

QTEST_GUILESS_MAIN(FileAskGateTests)
#include "FileAskGateTests.moc"
