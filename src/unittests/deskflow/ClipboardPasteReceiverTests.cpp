/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/KeyTypes.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteFileRef.h"
#include "deskflow/clipboardpaste/PasteReceiver.h"
#include "deskflow/clipboardpaste/PasteWaiter.h"

#include <QTest>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

using namespace deskflow::clipboardpaste;

namespace {

constexpr uint32_t kFirstId = 0x1234;
constexpr KeyID kKeyV = 0x0076;
constexpr KeyModifierMask kButton1 = 0x0100; // a mouse button bit, as X11 adds it
constexpr KeyModifierMask kButton3 = 0x0400;
constexpr KeyModifierMask kButton2 = 0x0200;
constexpr KeyModifierMask kButton4 = 0x0800;
constexpr KeyModifierMask kButton5 = 0x1000; //!< the number of the fifth button of X11
//! Every button bit X11 puts in the state of a key, Button1Mask to Button5Mask
constexpr std::array<KeyModifierMask, 5> kButtons{kButton1, kButton2, kButton3, kButton4, kButton5};
constexpr std::array<uint8_t, kTokenBytes> kToken = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

//! The switch is a process wide setting: on for the test, off again after it
struct SwitchOn
{
  SwitchOn() { setEnabled(true); }
  ~SwitchOn() { setEnabled(false); }
};

struct SentRequest
{
  std::string connection;
  PasteRequestMsg msg;
};

//! A reference of two files: more than the first version pastes
FileRef twoFiles()
{
  FileRef ref;
  ref.token = kToken;
  ref.entries = {FileRefEntry{"a.txt", 5}, FileRefEntry{"b.txt", 7}};
  return ref;
}

//! A waiter under a receiver, with every sent request and reported result kept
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
            }
          ),
        receiver(
            waiter, [this] {
              ++reads;
              return refBytes;
            },
            [this] {
              return connection;
            },
            [this] {
              return localSource;
            }
          )
  {
    receiver.setResultReport([this](const PasteResult &result) { results.push_back(result); });
  }

  bool pasteCtrlV() { return receiver.noteKeyDown(kKeyV, KeyModifierControl); }
  bool pasteShiftInsert() { return receiver.noteKeyDown(kKeyInsert, KeyModifierShift); }
  void releasePasteKey()
  {
    receiver.noteKeyUp(kKeyV);
    receiver.noteKeyUp(kKeyInsert);
  }

  PasteWaiter waiter;
  PasteReceiver receiver;
  std::vector<SentRequest> sent;
  std::vector<PasteResult> results;
  std::string refBytes = encodeFileRef(twoFiles());
  std::string connection = "pc-b";
  bool localSource = false;
  int reads = 0;

private:
  uint32_t m_nextId = kFirstId;
};

} // namespace

class ClipboardPasteReceiverTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // the paste key: both chords, no other chord, and button bits do not matter
  void isPasteKey_ctrlV_andShiftInsert_arePaste();
  void isPasteKey_otherChords_areNotPaste();
  void isPasteKey_mouseButtonBits_doNotHideTheControlBits();
  void isPasteKey_eachMouseButtonBit_aloneAndInTurn_changesNothing();
  void isPasteKey_modifierBits_areInjectable();

  // a paste starts one batch over the injected connection
  void paste_validReference_startsOneBatch_withTheConnection();
  void paste_shiftInsert_startsTheBatchToo();

  // nothing starts without a usable reference, a connection or the switch
  void paste_missingEmptyZeroOversized_orCorruptReference_startsNothing();
  void paste_switchOff_orEmptyConnection_startsNothing();
  void paste_localIsSource_startsNothing_andReadsNothing();
  void paste_whileABatchRuns_startsNothing();

  // the first version pastes one file: the first of the reference
  void paste_severalFiles_takesTheFirstOnly_andReportsTheRestAsIgnored();

  // a held paste key repeats: that is still the one paste
  void heldPasteKey_autoRepeat_countsOnce_untilReleased();

  // E3: other input, a window change, a new copy or the switch end the wait
  void abort_otherInput_foregroundChange_clipboardReplaced_featureOff_reportWhy();
  void abort_switchTurnedOff_isFoundByTick();
  void abort_laterOffer_asksNormally_andNothingIsWaiting();

  // the answers of the source as result codes
  void results_expiredUsed_policyRefused_noAnswer_andCompleted();
  void results_lateRefusal_afterAbort_isNotReported();

  // a report is a synchronous call: nothing starts or aborts inside it
  void callbacks_callsFromInsideTheReport_areIgnored();
};

void ClipboardPasteReceiverTests::isPasteKey_ctrlV_andShiftInsert_arePaste()
{
  QVERIFY(PasteReceiver::isPasteKey(kKeyV, KeyModifierControl));
  QVERIFY(PasteReceiver::isPasteKey(kKeyInsert, KeyModifierShift));
  // a lock that is on does not turn the chord into another one
  QVERIFY(PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierNumLock));
  QVERIFY(PasteReceiver::isPasteKey(kKeyInsert, KeyModifierShift | KeyModifierCapsLock));
}

void ClipboardPasteReceiverTests::isPasteKey_otherChords_areNotPaste()
{
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, 0));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierShift));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierShift));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierAlt));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierSuper));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierAltGr));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierMeta));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, 0));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, KeyModifierControl));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, KeyModifierControl | KeyModifierShift));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, KeyModifierShift | KeyModifierAlt));
  // another key under Control is not a paste
  QVERIFY(!PasteReceiver::isPasteKey(KeyID('c'), KeyModifierControl));
  QVERIFY(!PasteReceiver::isPasteKey(KeyID('x'), KeyModifierControl));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyHome, KeyModifierControl));
}

void ClipboardPasteReceiverTests::isPasteKey_mouseButtonBits_doNotHideTheControlBits()
{
  // X11 adds the held button to the state: the chord is the same
  QVERIFY(PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | kButton1));
  QVERIFY(PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | kButton1 | kButton3));
  QVERIFY(PasteReceiver::isPasteKey(kKeyInsert, KeyModifierShift | kButton3));
  QVERIFY(PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | kButton1 | KeyModifierNumLock));
  // the button bit does not make a paste of what is not one
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, kButton1));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierShift | kButton1));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierAlt | kButton1));
}

void ClipboardPasteReceiverTests::isPasteKey_eachMouseButtonBit_aloneAndInTurn_changesNothing()
{
  for (const KeyModifierMask button : kButtons) {
    // the button alone makes no chord of either paste key
    QVERIFY(!PasteReceiver::isPasteKey(kKeyV, button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, button));
    // with V under Control the button is as if it were not there
    QVERIFY(PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | button));
    // and does not hide what makes another chord
    QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierShift | button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierShift | button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierAlt | button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierSuper | button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierAltGr | button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierMeta | button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierLevel5Lock | button));
    QVERIFY(!PasteReceiver::isPasteKey(KeyID('c'), KeyModifierControl | button));
    // with Insert under Shift the same
    QVERIFY(PasteReceiver::isPasteKey(kKeyInsert, KeyModifierShift | button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, KeyModifierControl | button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, KeyModifierControl | KeyModifierShift | button));
    QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, KeyModifierShift | KeyModifierAlt | button));
  }

  // every button held at once is no more than one of them
  KeyModifierMask all = 0;
  for (const KeyModifierMask button : kButtons) {
    all |= button;
  }
  QVERIFY(PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | all));
  QVERIFY(PasteReceiver::isPasteKey(kKeyInsert, KeyModifierShift | all));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, all));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, all));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierShift | all));

  // in the mask of the product the fifth bit is the bit of Caps Lock: a lock
  // that is on is no other chord either
  QVERIFY(PasteReceiver::isPasteKey(kKeyV, KeyModifierControl | KeyModifierCapsLock));
}

void ClipboardPasteReceiverTests::isPasteKey_modifierBits_areInjectable()
{
  // the same key under another layout of the modifier bits
  const PasteKeyBits bits{0x0008, 0x0040, 0x0002};
  QVERIFY(PasteReceiver::isPasteKey(kKeyV, 0x0008, bits));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, KeyModifierControl, bits));
  QVERIFY(PasteReceiver::isPasteKey(kKeyInsert, 0x0040, bits));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyV, 0x0008 | 0x0002, bits));
  QVERIFY(!PasteReceiver::isPasteKey(kKeyInsert, 0x0040 | 0x0008, bits));
}

void ClipboardPasteReceiverTests::paste_validReference_startsOneBatch_withTheConnection()
{
  SwitchOn on;
  RecordingHarness h;
  h.connection = "pc-b";
  QVERIFY(h.pasteCtrlV());
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  QCOMPARE(h.sent[0].connection, std::string("pc-b"));
  QCOMPARE(h.sent[0].msg.transferId, kFirstId);
  QCOMPARE(h.sent[0].msg.index, 0u);
  QCOMPARE(h.sent[0].msg.token, tokenWords(kToken));
  QCOMPARE(h.reads, 1);
  QVERIFY(h.receiver.isWaiting());
}

void ClipboardPasteReceiverTests::paste_shiftInsert_startsTheBatchToo()
{
  SwitchOn on;
  RecordingHarness h;
  QVERIFY(h.pasteShiftInsert());
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  QCOMPARE(h.sent[0].connection, std::string("pc-b"));
  QVERIFY(h.receiver.isWaiting());
}

void ClipboardPasteReceiverTests::paste_missingEmptyZeroOversized_orCorruptReference_startsNothing()
{
  SwitchOn on;
  // nothing on the clipboard
  {
    RecordingHarness h;
    h.refBytes.clear();
    QVERIFY(!h.pasteCtrlV());
    QCOMPARE(h.reads, 1);
    QVERIFY(h.sent.empty());
    QVERIFY(!h.receiver.isWaiting());
  }
  // a token of zeroes only
  {
    RecordingHarness h;
    h.refBytes = encodeFileRef(twoFiles());
    // the count comes first, then the 16 bytes of the token
    std::fill(h.refBytes.begin() + 4, h.refBytes.begin() + 4 + kTokenBytes, '\0');
    QVERIFY(!h.pasteCtrlV());
    QVERIFY(h.sent.empty());
  }
  // longer than any reference may be
  {
    RecordingHarness h;
    h.refBytes.assign(size_t(MaxFileRefBytes) + 1, 'a');
    QVERIFY(!h.pasteCtrlV());
    QVERIFY(h.sent.empty());
  }
  // bytes that stop in the middle of a field
  {
    RecordingHarness h;
    h.refBytes = encodeFileRef(twoFiles()).substr(0, 21);
    QVERIFY(!h.pasteCtrlV());
    h.releasePasteKey();
    QVERIFY(!h.pasteCtrlV());
    QVERIFY(h.sent.empty());
    QVERIFY(!h.receiver.isWaiting());
    QVERIFY(h.results.empty());
  }
}

void ClipboardPasteReceiverTests::paste_switchOff_orEmptyConnection_startsNothing()
{
  // the switch is off: the clipboard is not even read
  {
    setEnabled(false);
    RecordingHarness h;
    QVERIFY(!h.pasteCtrlV());
    QCOMPARE(h.reads, 0);
    QVERIFY(h.sent.empty());
    setEnabled(true);
  }
  // no connection names the source
  {
    SwitchOn on;
    RecordingHarness h;
    h.connection.clear();
    QVERIFY(!h.pasteCtrlV());
    QVERIFY(h.sent.empty());
  }
  // no reader, no connection and no source were injected at all
  {
    SwitchOn on;
    PasteWaiter waiter([](const std::string &) { return kFirstId; }, [](const std::string &, const PasteRequestMsg &) {
    });
    PasteReceiver bare(waiter, nullptr, nullptr, nullptr);
    QVERIFY(!bare.noteKeyDown(kKeyV, KeyModifierControl));
    QVERIFY(!waiter.isWaiting());
  }
}

void ClipboardPasteReceiverTests::paste_localIsSource_startsNothing_andReadsNothing()
{
  SwitchOn on;
  RecordingHarness h;
  h.localSource = true; // #11: the native paste of the computer is kept
  QVERIFY(!h.pasteCtrlV());
  QCOMPARE(h.reads, 0);
  QVERIFY(h.sent.empty());
  QVERIFY(!h.receiver.isWaiting());
}

void ClipboardPasteReceiverTests::paste_whileABatchRuns_startsNothing()
{
  SwitchOn on;
  RecordingHarness h;
  QVERIFY(h.pasteCtrlV());
  h.releasePasteKey();
  QVERIFY(!h.pasteCtrlV());
  QCOMPARE(h.reads, 1);
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
}

void ClipboardPasteReceiverTests::paste_severalFiles_takesTheFirstOnly_andReportsTheRestAsIgnored()
{
  SwitchOn on;
  RecordingHarness h;
  QVERIFY(h.pasteCtrlV());
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  QCOMPARE(h.sent[0].msg.index, 0u);
  // the second file is never asked for, and the result says so
  h.receiver.tick(kReplyTimeoutMs);
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  QCOMPARE(h.results.size(), static_cast<size_t>(1));
  QCOMPARE(h.results[0].code, PasteResultCode::NoAnswer);
  QCOMPARE(h.results[0].ignoredEntries, 1u);
  QVERIFY(!h.receiver.isWaiting());
}

void ClipboardPasteReceiverTests::heldPasteKey_autoRepeat_countsOnce_untilReleased()
{
  SwitchOn on;
  RecordingHarness h;
  QVERIFY(h.pasteCtrlV());
  // auto repeat: the key is down again without going up, also while the batch runs
  QVERIFY(!h.pasteCtrlV());
  QVERIFY(!h.pasteCtrlV());
  QCOMPARE(h.reads, 1);
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  // the batch ends while the key is still held: the repeat is no new paste
  h.receiver.tick(kReplyTimeoutMs);
  QVERIFY(!h.pasteCtrlV());
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  // released and pressed again: a new paste
  h.releasePasteKey();
  QVERIFY(h.pasteCtrlV());
  QCOMPARE(h.sent.size(), static_cast<size_t>(2));
  QCOMPARE(h.sent[1].msg.transferId, kFirstId + 1);
  // the key up of another key does not release the paste key
  h.receiver.tick(kReplyTimeoutMs);
  h.receiver.noteKeyUp(kKeyHome);
  QVERIFY(!h.pasteCtrlV());
  QCOMPARE(h.sent.size(), static_cast<size_t>(2));
}

void ClipboardPasteReceiverTests::abort_otherInput_foregroundChange_clipboardReplaced_featureOff_reportWhy()
{
  const struct
  {
    AbortReason reason;
    int step;
  } cases[] = {
      {AbortReason::UserInput, 0}, {AbortReason::ForegroundChanged, 1}, {AbortReason::ClipboardReplaced, 2},
      {AbortReason::FeatureOff, 3}
  };
  SwitchOn on;
  for (const auto &one : cases) {
    RecordingHarness h;
    QVERIFY(h.pasteCtrlV());
    switch (one.step) {
    case 0:
      QVERIFY(h.receiver.noteOtherInput());
      break;
    case 1:
      QVERIFY(h.receiver.foregroundChanged());
      break;
    case 2:
      QVERIFY(h.receiver.clipboardReplaced());
      break;
    default:
      QVERIFY(h.receiver.featureOff());
      break;
    }
    QVERIFY(!h.receiver.isWaiting());
    QCOMPARE(h.results.size(), static_cast<size_t>(1));
    QCOMPARE(h.results[0].code, PasteResultCode::Aborted);
    QCOMPARE(h.results[0].abortReason, one.reason);
    QCOMPARE(h.results[0].transferId, kFirstId);
    QCOMPARE(h.results[0].ignoredEntries, 1u);
    // nothing waits: a second call of the same kind has nothing to end
    QVERIFY(!h.receiver.noteOtherInput());
    QVERIFY(!h.receiver.foregroundChanged());
    QVERIFY(!h.receiver.clipboardReplaced());
    QVERIFY(!h.receiver.featureOff());
    QCOMPARE(h.results.size(), static_cast<size_t>(1));
  }
}

void ClipboardPasteReceiverTests::abort_switchTurnedOff_isFoundByTick()
{
  SwitchOn on;
  RecordingHarness h;
  QVERIFY(h.pasteCtrlV());
  setEnabled(false); // S4: the switch goes off while the paste waits
  h.receiver.tick(1);
  QVERIFY(!h.receiver.isWaiting());
  QCOMPARE(h.results.size(), static_cast<size_t>(1));
  QCOMPARE(h.results[0].code, PasteResultCode::Aborted);
  QCOMPARE(h.results[0].abortReason, AbortReason::FeatureOff);
}

void ClipboardPasteReceiverTests::abort_laterOffer_asksNormally_andNothingIsWaiting()
{
  SwitchOn on;
  RecordingHarness h;
  QVERIFY(h.pasteCtrlV());
  QCOMPARE(
      h.receiver.offer("pc-b", kFirstId, "a.txt", 5), // E1: the very transfer waited for
      OfferVerdict::AutoAccept
  );
  QVERIFY(h.receiver.noteOtherInput());
  // the offer of the voided id, and any other, asks as always
  QCOMPARE(h.receiver.offer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::Ask);
  QCOMPARE(h.receiver.offer("pc-b", kFirstId + 9, "a.txt", 5), OfferVerdict::Ask);
  QCOMPARE(h.results.size(), static_cast<size_t>(1));
  QCOMPARE(h.results[0].code, PasteResultCode::Aborted);
  QVERIFY(!h.receiver.transferEnded(kFirstId, TransferEnd::Success));
  QCOMPARE(h.results.size(), static_cast<size_t>(1));
}

void ClipboardPasteReceiverTests::results_expiredUsed_policyRefused_noAnswer_andCompleted()
{
  SwitchOn on;
  const PasteInvalidMsg expired{kFirstId, PasteRefusal::Expired};
  const PasteInvalidMsg used{kFirstId, PasteRefusal::Used};
  // an expired reference is not "no answer" (#12)
  {
    RecordingHarness h;
    QVERIFY(h.pasteCtrlV());
    QVERIFY(h.receiver.invalid("pc-b", expired));
    QCOMPARE(h.results.size(), static_cast<size_t>(1));
    QCOMPARE(h.results[0].code, PasteResultCode::Expired);
    QVERIFY(!h.receiver.isWaiting());
  }
  {
    RecordingHarness h;
    QVERIFY(h.pasteCtrlV());
    QVERIFY(h.receiver.invalid("pc-b", used));
    QCOMPARE(h.results.size(), static_cast<size_t>(1));
    QCOMPARE(h.results[0].code, PasteResultCode::Used);
  }
  // S8: refused by the policy of the source
  {
    RecordingHarness h;
    QVERIFY(h.pasteCtrlV());
    QVERIFY(h.receiver.policyRefused("pc-b", kFirstId));
    QCOMPARE(h.results.size(), static_cast<size_t>(1));
    QCOMPARE(h.results[0].code, PasteResultCode::PolicyRejected);
  }
  // S7: silence for five seconds
  {
    RecordingHarness h;
    QVERIFY(h.pasteCtrlV());
    h.receiver.tick(kReplyTimeoutMs - 1);
    QVERIFY(h.results.empty());
    h.receiver.tick(kReplyTimeoutMs);
    QCOMPARE(h.results.size(), static_cast<size_t>(1));
    QCOMPARE(h.results[0].code, PasteResultCode::NoAnswer);
  }
  // accepted and landed; the offer must name the first file exactly
  {
    RecordingHarness h;
    QVERIFY(h.pasteCtrlV());
    QCOMPARE(h.receiver.offer("pc-b", kFirstId, "b.txt", 7), OfferVerdict::Ask);
    QCOMPARE(h.receiver.offer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::AutoAccept);
    QVERIFY(h.receiver.transferEnded(kFirstId, TransferEnd::Success));
    QCOMPARE(h.results.size(), static_cast<size_t>(1));
    QCOMPARE(h.results[0].code, PasteResultCode::Completed);
    QCOMPARE(h.results[0].transferId, kFirstId);
    QCOMPARE(h.results[0].ignoredEntries, 1u);
    QVERIFY(!h.receiver.isWaiting());
  }
  // the transfer failed or was cancelled by the engine
  {
    RecordingHarness h;
    QVERIFY(h.pasteCtrlV());
    QCOMPARE(h.receiver.offer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::AutoAccept);
    QVERIFY(h.receiver.transferEnded(kFirstId, TransferEnd::Failed));
    QCOMPARE(h.results[0].code, PasteResultCode::TransferFailed);
  }
  {
    RecordingHarness h;
    QVERIFY(h.pasteCtrlV());
    QCOMPARE(h.receiver.offer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::AutoAccept);
    QVERIFY(h.receiver.transferEnded(kFirstId, TransferEnd::Cancelled));
    QCOMPARE(h.results[0].code, PasteResultCode::TransferCancelled);
  }
}

void ClipboardPasteReceiverTests::results_lateRefusal_afterAbort_isNotReported()
{
  SwitchOn on;
  RecordingHarness h;
  QVERIFY(h.pasteCtrlV());
  QVERIFY(h.receiver.foregroundChanged());
  // another connection, a zero id, or a refusal after the batch: nothing
  QVERIFY(!h.receiver.invalid("pc-c", PasteInvalidMsg{kFirstId, PasteRefusal::Expired}));
  QVERIFY(!h.receiver.invalid("pc-b", PasteInvalidMsg{0, PasteRefusal::Expired}));
  QVERIFY(!h.receiver.invalid("pc-b", PasteInvalidMsg{kFirstId, PasteRefusal::Expired}));
  QVERIFY(!h.receiver.policyRefused("pc-b", kFirstId));
  QCOMPARE(h.results.size(), static_cast<size_t>(1));
  QVERIFY(!h.receiver.isWaiting());
}

void ClipboardPasteReceiverTests::callbacks_callsFromInsideTheReport_areIgnored()
{
  SwitchOn on;
  RecordingHarness h;
  PasteReceiver *self = &h.receiver;
  int calls = 0;
  h.receiver.setResultReport([&](const PasteResult &) {
    ++calls;
    // a paste, an abort and an answer from inside the report change nothing
    self->noteKeyUp(kKeyV);
    QVERIFY(!self->noteKeyDown(kKeyV, KeyModifierControl));
    QVERIFY(!self->noteOtherInput());
    QVERIFY(!self->foregroundChanged());
    QVERIFY(!self->clipboardReplaced());
    QVERIFY(!self->featureOff());
    QCOMPARE(self->offer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::Ask);
    QVERIFY(!self->transferEnded(kFirstId + 1, TransferEnd::Success));
  });
  QVERIFY(h.pasteCtrlV());
  QCOMPARE(h.receiver.offer("pc-b", kFirstId, "a.txt", 5), OfferVerdict::AutoAccept);
  QVERIFY(h.receiver.transferEnded(kFirstId, TransferEnd::Success));
  QCOMPARE(calls, 1);
  QCOMPARE(h.results.size(), static_cast<size_t>(0));
  QCOMPARE(h.sent.size(), static_cast<size_t>(1));
  QCOMPARE(h.reads, 1);
  QVERIFY(!h.receiver.isWaiting());
  // the same from inside the report of an aborted paste
  calls = 0;
  h.releasePasteKey();
  QVERIFY(h.pasteCtrlV());
  QVERIFY(h.receiver.noteOtherInput());
  QCOMPARE(calls, 1);
  QCOMPARE(h.sent.size(), static_cast<size_t>(2));
}

QTEST_MAIN(ClipboardPasteReceiverTests)

#include "ClipboardPasteReceiverTests.moc"
