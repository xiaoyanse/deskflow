/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteRefTable.h"
#include "deskflow/clipboardpaste/PasteWaiter.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <array>
#include <string>
#include <vector>

using namespace deskflow::clipboardpaste;

class ClipboardPasteWaiterTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // begin: one request per entry, serially, with the injected ids and the token
  void begin_sendsOneSerialRequestPerEntry_withAllocatedIdsAndTokenWords();
  void begin_refusesEmptyConnection_zeroToken_orWhileAlreadyActive();

  // the offer verdict: exactly the transfer in waiting, exactly once
  void offer_matchingConnectionAndId_isAutoAcceptedExactlyOnce();
  void offer_anyOtherOffer_asksNormally();

  // a refusal ends the item at once, without the five second wait
  void invalid_matchingRequest_endsAtOnce_withTheMappedOutcome();
  void invalid_wholeReferenceReasons_endTheBatch_withoutAskingForTheRest();
  void invalid_unknownReason_orWrongId_isIgnored();
  void invalid_sourceBusyTooLargeUnreadable_endTheBatch_withTheirOwnOutcome();
  void invalid_reasonOfZero_isIgnored_andTheWaitGoesOn();
  void policyRefused_endsAtOnce_withoutWaiting();

  // the five second wait for the source answer, independent of the chunk idle time
  void replyTimeout_isFiveSeconds_andEndsTheBatch();
  void replyTimeout_stopsOnceTheOfferWasAccepted();

  // the end of the accepted transfer
  void transferEnd_reportsSuccessFailureOrCancel();

  // a report of the waiter is a synchronous call: nothing begins or aborts inside it
  void callbacks_beginOrAbortFromInside_areIgnored();

  // the fallback of a paste that is given up (E3)
  void abort_voidsCurrentAndQueue_andInvalidatesTheTransferId();

  // several files: a failed one does not stop the next; the summary lists every outcome
  void nextItem_survivesAFailedOne_andSummaryListsEveryOutcome();

  // the clock is driven from outside and never moves backwards
  void tick_timeMovingBackwards_keepsTheDeadlineOfTheWait();

  // the waiter waits before the request leaves, so an answer inside the send counts
  void offer_answeredInsideTheSendCallback_isAutoAccepted();

  // the source reads the token of a request as the waiter packed it
  void token_requestWords_resolveAtTheSource_toTheSameCopy();
};

namespace {

constexpr uint32_t kFirstId = 0x1234;

struct SentRequest
{
  std::string connection;
  PasteRequestMsg msg;
};

//! Records what the waiter sends and reports; the injected ids grow by one.
class RecordingHarness
{
public:
  RecordingHarness()
      : waiter(
            [this](const std::string &) {
              return m_nextId++;
            },
            [this](const std::string &connection, const PasteRequestMsg &msg) {
              sent.push_back(SentRequest{connection, msg});
            })
  {
    waiter.setItemDoneReport([this](const PasteItemResult &result) { items.push_back(result); });
    waiter.setBatchDoneReport([this](const std::vector<PasteItemResult> &results) { batches.push_back(results); });
  }

  PasteWaiter waiter;
  std::vector<SentRequest> sent;
  std::vector<PasteItemResult> items;
  std::vector<std::vector<PasteItemResult>> batches;

private:
  uint32_t m_nextId = kFirstId;
};

FileRef fourFiles()
{
  FileRef ref;
  ref.token = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  ref.entries = {
      FileRefEntry{"a.txt", 5}, FileRefEntry{"b.txt", 7}, FileRefEntry{"c.txt", 9}, FileRefEntry{"d.txt", 2}
  };
  return ref;
}

FileRef twoFiles()
{
  FileRef ref;
  ref.token = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  ref.entries = {FileRefEntry{"a.txt", 5}, FileRefEntry{"b.txt", 7}};
  return ref;
}

} // namespace

void ClipboardPasteWaiterTests::begin_sendsOneSerialRequestPerEntry_withAllocatedIdsAndTokenWords()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  // serial: only the first entry is on its way, the second waits in the queue
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  QCOMPARE(h.sent[0].connection, std::string("pc-b"));
  QCOMPARE(h.sent[0].msg.transferId, kFirstId);
  QCOMPARE(h.sent[0].msg.index, 0u);
  QCOMPARE(h.sent[0].msg.token, tokenWords(twoFiles().token));
}

void ClipboardPasteWaiterTests::begin_refusesEmptyConnection_zeroToken_orWhileAlreadyActive()
{
  RecordingHarness h;
  const FileRef ref = twoFiles();
  QVERIFY(!h.waiter.begin(ref, std::string()));
  FileRef zeroToken = ref;
  zeroToken.token = {};
  QVERIFY(!h.waiter.begin(zeroToken, "pc-b"));
  FileRef noEntries = ref;
  noEntries.entries.clear();
  QVERIFY(!h.waiter.begin(noEntries, "pc-b"));
  QCOMPARE(h.sent.size(), static_cast<size_t>(0));
  QVERIFY(h.waiter.begin(ref, "pc-b"));
  QVERIFY(!h.waiter.begin(ref, "pc-b")); // one batch at a time
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
}

void ClipboardPasteWaiterTests::offer_matchingConnectionAndId_isAutoAcceptedExactlyOnce()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::AutoAccept);
  // only once: an offer for the same transfer again is an ordinary one
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::Ask);
}

void ClipboardPasteWaiterTests::offer_anyOtherOffer_asksNormally()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId + 1, "a.txt", 5), OfferVerdict::Ask); // another transfer id
  QCOMPARE(h.waiter.onOffer("pc-a", kFirstId, "a.txt", 5), OfferVerdict::Ask);     // another connection
  QCOMPARE(h.waiter.onOffer(std::string(), kFirstId, "a.txt", 5), OfferVerdict::Ask);
  QCOMPARE(h.waiter.onOffer("pc-b", 0, "a.txt", 5), OfferVerdict::Ask);
  // the transfer waited for, but offered as another file, or with another size
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "b.txt", 5), OfferVerdict::Ask);
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.exe", 5), OfferVerdict::Ask);
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.txt", 6), OfferVerdict::Ask);
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.txt", 0), OfferVerdict::Ask);
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, std::string(), 5), OfferVerdict::Ask);
  // still waiting, and the offer that is right is taken
  QCOMPARE(h.items.size(), static_cast<size_t>(0));
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::AutoAccept);
  // a plain transfer of the same source arriving meanwhile is never accepted (E1)
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId + 5, "a.txt", 5), OfferVerdict::Ask);
}

void ClipboardPasteWaiterTests::invalid_matchingRequest_endsAtOnce_withTheMappedOutcome()
{
  const struct
  {
    PasteRefusal reason;
    PasteOutcome expected;
  } cases[] = {
      {PasteRefusal::Expired, PasteOutcome::Expired},
      {PasteRefusal::Used, PasteOutcome::Used},
      {PasteRefusal::Changed, PasteOutcome::Changed},
      {PasteRefusal::SourceOff, PasteOutcome::SourceOff},
  };
  for (const auto &c : cases) {
    RecordingHarness h;
    QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
    QVERIFY(h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId, c.reason}));
    const bool oneEntryOnly = c.reason == PasteRefusal::Changed;
    // a whole reference reason reports the queued entry too
    QCOMPARE(h.items.size(), oneEntryOnly ? 1u : 2u);
    QCOMPARE(h.items[0].transferId, kFirstId);
    QCOMPARE(h.items[0].outcome, c.expected);
    // a changed file is the fate of that one entry: the next is on its way at
    // once, and nothing waited for five seconds
    QCOMPARE(h.sent.size(), oneEntryOnly ? 2u : 1u);
    QCOMPARE(h.batches.size(), oneEntryOnly ? 0u : 1u);
    if (oneEntryOnly) {
      QCOMPARE(h.sent[1].msg.transferId, kFirstId + 1);
      QCOMPARE(h.sent[1].msg.index, 1u);
    }
  }
}

void ClipboardPasteWaiterTests::invalid_wholeReferenceReasons_endTheBatch_withoutAskingForTheRest()
{
  const PasteRefusal reasons[] = {PasteRefusal::Expired, PasteRefusal::Used, PasteRefusal::SourceOff};
  const PasteOutcome expected[] = {PasteOutcome::Expired, PasteOutcome::Used, PasteOutcome::SourceOff};
  for (size_t i = 0; i < 3; ++i) {
    RecordingHarness h;
    QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
    QVERIFY(h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId, reasons[i]}));
    // holds for the whole reference: no request goes out for what was queued
    QCOMPARE(h.sent.size(), static_cast<size_t>(1));
    QCOMPARE(h.items.size(), static_cast<size_t>(2));
    QCOMPARE(h.items[0].outcome, expected[i]);
    QCOMPARE(h.items[1].outcome, expected[i]);
    QCOMPARE(h.items[1].transferId, 0u);
    QCOMPARE(h.batches.size(), static_cast<size_t>(1));
    QCOMPARE(h.batches[0].size(), static_cast<size_t>(2));
    QVERIFY(!h.waiter.isWaiting());
  }
}

void ClipboardPasteWaiterTests::invalid_unknownReason_orWrongId_isIgnored()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  QVERIFY(!h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId, static_cast<PasteRefusal>(99)}));
  QVERIFY(!h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId + 9, PasteRefusal::Used}));
  QVERIFY(!h.waiter.onInvalid("pc-a", PasteInvalidMsg{kFirstId, PasteRefusal::Used}));
  QVERIFY(!h.waiter.onInvalid(std::string(), PasteInvalidMsg{kFirstId, PasteRefusal::Used}));
  QVERIFY(!h.waiter.onInvalid("pc-b", PasteInvalidMsg{0, PasteRefusal::Used}));
  QCOMPARE(h.items.size(), static_cast<size_t>(0));
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  // still waiting: the refusal that matches ends the item, and with an expired
  // reference the whole batch, so the queued entry is reported too
  QVERIFY(h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId, PasteRefusal::Expired}));
  QCOMPARE(h.items.size(), static_cast<size_t>(2));
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
}

void ClipboardPasteWaiterTests::invalid_sourceBusyTooLargeUnreadable_endTheBatch_withTheirOwnOutcome()
{
  const struct
  {
    PasteRefusal reason;
    PasteOutcome expected;
  } cases[] = {
      {PasteRefusal::Busy, PasteOutcome::Busy},
      {PasteRefusal::TooLarge, PasteOutcome::TooLarge},
      {PasteRefusal::Unreadable, PasteOutcome::Unreadable},
  };
  for (const auto &c : cases) {
    RecordingHarness h;
    QVERIFY(h.waiter.begin(fourFiles(), "pc-b"));
    QVERIFY(h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId, c.reason}));
    // each holds for the whole source, so for the whole reference: nothing else is
    // asked for, and every entry reports its own outcome
    QCOMPARE(h.sent.size(), static_cast<size_t>(1));
    QCOMPARE(h.items.size(), static_cast<size_t>(4));
    QCOMPARE(h.items[0].transferId, kFirstId);
    for (const auto &item : h.items) {
      QCOMPARE(item.outcome, c.expected);
    }
    QCOMPARE(h.batches.size(), static_cast<size_t>(1));
    QCOMPARE(h.batches[0].size(), static_cast<size_t>(4));
    QVERIFY(!h.waiter.isWaiting());
  }
}

void ClipboardPasteWaiterTests::invalid_reasonOfZero_isIgnored_andTheWaitGoesOn()
{
  // 99 is the other case, in the test above; a zero is the default of nothing
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  QVERIFY(!h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId, static_cast<PasteRefusal>(0)}));
  QVERIFY(!h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId, static_cast<PasteRefusal>(8)}));
  QCOMPARE(h.items.size(), static_cast<size_t>(0));
  QCOMPARE(h.batches.size(), static_cast<size_t>(0));
  QVERIFY(h.waiter.isWaiting());
  // not consumed: the same request is still answered by its offer
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::AutoAccept);
  QVERIFY(h.waiter.transferEnded(kFirstId, TransferEnd::Success));
  QCOMPARE(h.items[0].outcome, PasteOutcome::Completed);
}

void ClipboardPasteWaiterTests::policyRefused_endsAtOnce_withoutWaiting()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  QVERIFY(h.waiter.onPolicyRefused("pc-b", kFirstId));
  QCOMPARE(h.items.size(), static_cast<size_t>(1));
  QCOMPARE(h.items[0].outcome, PasteOutcome::PolicyRejected);
  QCOMPARE(h.sent.size(), static_cast<size_t>(2));
  QVERIFY(!h.waiter.onPolicyRefused("pc-b", kFirstId)); // the item is done
}

void ClipboardPasteWaiterTests::replyTimeout_isFiveSeconds_andEndsTheBatch()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(fourFiles(), "pc-b"));
  h.waiter.tick(kReplyTimeoutMs - 1); // 4999: the source may still answer
  QCOMPARE(h.items.size(), static_cast<size_t>(0));
  h.waiter.tick(kReplyTimeoutMs); // 5000: the source never answered
  // one request out, the batch is over, and every entry says the same
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  QCOMPARE(h.items.size(), static_cast<size_t>(4));
  for (const auto &item : h.items) {
    QCOMPARE(item.outcome, PasteOutcome::NoAnswer);
  }
  QCOMPARE(h.batches.size(), static_cast<size_t>(1));
  QCOMPARE(h.batches[0].size(), static_cast<size_t>(4));
  QVERIFY(!h.waiter.isWaiting());
}

void ClipboardPasteWaiterTests::replyTimeout_stopsOnceTheOfferWasAccepted()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::AutoAccept);
  // far beyond the five seconds of the answer, and past the chunk idle time too:
  // the running transfer belongs to the engine now
  h.waiter.tick(kReplyTimeoutMs * 6);
  QCOMPARE(h.items.size(), static_cast<size_t>(0));
  QVERIFY(h.waiter.transferEnded(kFirstId, TransferEnd::Success));
  QCOMPARE(h.items[0].outcome, PasteOutcome::Completed);
}

void ClipboardPasteWaiterTests::transferEnd_reportsSuccessFailureOrCancel()
{
  const struct
  {
    TransferEnd end;
    PasteOutcome expected;
  } cases[] = {
      {TransferEnd::Success, PasteOutcome::Completed},
      {TransferEnd::Failed, PasteOutcome::TransferFailed},
      {TransferEnd::Cancelled, PasteOutcome::TransferCancelled},
  };
  for (const auto &c : cases) {
    RecordingHarness h;
    QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
    QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::AutoAccept);
    QVERIFY(h.waiter.transferEnded(kFirstId, c.end));
    QCOMPARE(h.items[0].outcome, c.expected);
    QVERIFY(!h.waiter.transferEnded(kFirstId, c.end)); // one report only
    QCOMPARE(h.items.size(), static_cast<size_t>(1));
  }
}

void ClipboardPasteWaiterTests::abort_voidsCurrentAndQueue_andInvalidatesTheTransferId()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  QVERIFY(h.waiter.abort(AbortReason::UserInput));
  QCOMPARE(h.items.size(), static_cast<size_t>(2)); // the waiting one and the queued one
  QCOMPARE(h.items[0].outcome, PasteOutcome::Aborted);
  QCOMPARE(h.items[0].transferId, kFirstId);
  QCOMPARE(h.items[1].outcome, PasteOutcome::Aborted);
  QCOMPARE(h.items[1].transferId, 0u); // the queued one never got an id
  QCOMPARE(h.batches.size(), static_cast<size_t>(1));
  QCOMPARE(h.sent.size(), static_cast<size_t>(1)); // no request for the voided entry
  // the voided id is dead: the matching offer that comes later asks normally
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::Ask);
  QVERIFY(!h.waiter.transferEnded(kFirstId, TransferEnd::Success));
  // an abort while idle changes nothing
  QVERIFY(!h.waiter.abort(AbortReason::ClipboardReplaced)); // idle: nothing to abort
  QCOMPARE(h.batches.size(), static_cast<size_t>(1));
}

void ClipboardPasteWaiterTests::nextItem_survivesAFailedOne_andSummaryListsEveryOutcome()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  // the policy of the source and a changed file are the fate of one entry each
  QVERIFY(h.waiter.onPolicyRefused("pc-b", kFirstId));
  QVERIFY(h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId + 1, PasteRefusal::Changed}));
  QCOMPARE(h.batches.size(), static_cast<size_t>(1));
  QCOMPARE(h.batches[0].size(), static_cast<size_t>(2));
  QCOMPARE(h.batches[0][0].outcome, PasteOutcome::PolicyRejected);
  QCOMPARE(h.batches[0][1].outcome, PasteOutcome::Changed);
  QCOMPARE(h.batches[0][1].transferId, kFirstId + 1);
  // nothing is accepted any more once the batch is over
  QCOMPARE(h.waiter.onOffer("pc-b", kFirstId + 2, "a.txt", 5), OfferVerdict::Ask);
}

void ClipboardPasteWaiterTests::tick_timeMovingBackwards_keepsTheDeadlineOfTheWait()
{
  RecordingHarness h;
  QVERIFY(h.waiter.begin(twoFiles(), "pc-b"));
  QVERIFY(h.waiter.onInvalid("pc-b", PasteInvalidMsg{kFirstId, PasteRefusal::Changed}));
  QCOMPARE(h.items.size(), static_cast<size_t>(1));
  h.waiter.tick(kReplyTimeoutMs - 1); // 4999: the second entry still waits
  QCOMPARE(h.items.size(), static_cast<size_t>(1));
  h.waiter.tick(1); // a clock that jumps back must not end the wait early
  QCOMPARE(h.items.size(), static_cast<size_t>(1));
  h.waiter.tick(kReplyTimeoutMs); // 5000: the second entry is due
  QCOMPARE(h.items.size(), static_cast<size_t>(2));
  QCOMPARE(h.batches.size(), static_cast<size_t>(1));
  QCOMPARE(h.batches[0][1].outcome, PasteOutcome::NoAnswer);
}

void ClipboardPasteWaiterTests::callbacks_beginOrAbortFromInside_areIgnored()
{
  // Arrange: the reports try to start and to abort from inside
  std::vector<bool> answers;
  std::vector<PasteItemResult> items;
  std::vector<std::vector<PasteItemResult>> batches;
  uint32_t next = kFirstId;
  PasteWaiter waiter(
      [&](const std::string &) { return next++; }, [](const std::string &, const PasteRequestMsg &) {}
  );
  waiter.setItemDoneReport([&](const PasteItemResult &item) {
    items.push_back(item);
    answers.push_back(waiter.begin(twoFiles(), "pc-a"));
    answers.push_back(waiter.abort(AbortReason::UserInput));
  });
  waiter.setBatchDoneReport([&](const std::vector<PasteItemResult> &results) {
    batches.push_back(results);
    answers.push_back(waiter.begin(twoFiles(), "pc-a"));
    answers.push_back(waiter.abort(AbortReason::ClipboardReplaced));
  });
  QVERIFY(waiter.begin(twoFiles(), "pc-b"));

  // Act: the first entry ends
  QVERIFY(waiter.onPolicyRefused("pc-b", kFirstId));

  // Assert: one report per entry and one per batch; nothing ran from inside
  QCOMPARE(items.size(), static_cast<size_t>(1));
  QCOMPARE(batches.size(), static_cast<size_t>(0));
  // the second entry is on its way and gets the offer it asked for
  QCOMPARE(waiter.onOffer("pc-b", kFirstId + 1, "b.txt", 7), OfferVerdict::AutoAccept);
  QVERIFY(waiter.transferEnded(kFirstId + 1, TransferEnd::Success));
  QCOMPARE(items.size(), static_cast<size_t>(2));
  QCOMPARE(batches.size(), static_cast<size_t>(1));
  QCOMPARE(answers, std::vector<bool>(6, false));
  // outside the reports the calls count again
  QVERIFY(waiter.begin(twoFiles(), "pc-b"));
  QVERIFY(waiter.abort(AbortReason::ForegroundChanged));
  QVERIFY(waiter.begin(twoFiles(), "pc-b"));
}

void ClipboardPasteWaiterTests::offer_answeredInsideTheSendCallback_isAutoAccepted()
{
  // Arrange: the source answers before the send of the request returns
  std::vector<PasteRequestMsg> sent;
  OfferVerdict inTheSend = OfferVerdict::Ask;
  const auto connection = std::string("pc-b");
  PasteWaiter waiter(
      [](const std::string &) { return kFirstId; },
      [&](const std::string &to, const PasteRequestMsg &msg) {
        sent.push_back(msg);
        inTheSend = waiter.onOffer(to, msg.transferId, "a.txt", 5);
      }
  );

  // Act
  QVERIFY(waiter.begin(twoFiles(), connection));

  // Assert: judged as the transfer waited for, and only once
  QCOMPARE(sent.size(), static_cast<size_t>(1));
  QCOMPARE(inTheSend, OfferVerdict::AutoAccept);
  QCOMPARE(waiter.onOffer(connection, kFirstId, "a.txt", 5), OfferVerdict::Ask);
  QVERIFY(waiter.transferEnded(kFirstId, TransferEnd::Success));
}

void ClipboardPasteWaiterTests::token_requestWords_resolveAtTheSource_toTheSameCopy()
{
  // Arrange: a copy at the source, and a waiter that asks for it
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath("a.txt");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write("abcd"), qint64(4));
  file.close();
  setEnabled(true);
  PasteRefTable table;
  const auto held = table.registerCopy({{path.toStdString(), "a.txt"}});
  QVERIFY(held.ref.has_value());
  RecordingHarness h;
  QVERIFY(h.waiter.begin(*held.ref, "pc-b"));

  // Act: the words of the request, as the source reads them
  const auto token = tokenFromWords(h.sent[0].msg.token);
  const auto answer = table.resolve(token, 0, Requester::fromConnection(7));

  // Assert: the same 16 bytes, and the copy they name
  QVERIFY(token == held.ref->token);
  QCOMPARE(answer.status, RefResolve::Available);
  QCOMPARE(answer.file.path, path.toStdString());
  QCOMPARE(answer.file.size, uint64_t(4));

  // another copy makes another token: a late request for the old one is expired
  const auto next = table.registerCopy({{path.toStdString(), "a.txt"}});
  QVERIFY(next.ref.has_value());
  QVERIFY(next.ref->token != held.ref->token);
  // the old token names nothing any more; the request words of the new one do
  QCOMPARE(table.resolve(token, 0, Requester::fromConnection(7)).status, RefResolve::Expired);
  QCOMPARE(
      table.resolve(tokenFromWords(tokenWords(next.ref->token)), 0, Requester::fromConnection(7)).status,
      RefResolve::Available
  );
}

QTEST_MAIN(ClipboardPasteWaiterTests)

#include "ClipboardPasteWaiterTests.moc"
