/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/clipboardpaste/PasteFileRef.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

//! The receiver side of a paste: it asks the source and judges the answers
namespace deskflow::clipboardpaste {

/** Milliseconds the receiver waits for the source to answer a paste request. */
constexpr uint64_t kReplyTimeoutMs = 5000;

/**
 * @brief How one pasted file ended. Every value is one prompt of the receiver:
 * NoAnswer is "the source did not answer", Expired is "copy it again at the
 * source", and Aborted is the fallback that drops the file into the receive
 * folder instead of where the user pasted.
 */
enum class PasteOutcome : uint8_t
{
  Completed,         //!< the transfer of this entry landed
  TransferFailed,    //!< the engine reported a failed transfer
  TransferCancelled, //!< the engine reported a cancelled transfer
  NoAnswer,          //!< five seconds without any answer from the source
  Expired,           //!< the source says the reference is past its lifetime
  Used,              //!< the source says the token was already consumed
  Changed,           //!< the source says the file is not what it was
  SourceOff,         //!< the source says the feature is off there
  PolicyRejected,    //!< the ask policy of the source refused this pull
  Busy,              //!< the source is busy with a transfer in the same direction
  TooLarge,          //!< the source says the file is over what one transfer may carry
  Unreadable,        //!< the source cannot read the file
  Aborted            //!< the paste fell back; this item and the queue are void
};

//! How the transfer engine reported the end of an accepted transfer
enum class TransferEnd : uint8_t
{
  Success,
  Failed,
  Cancelled
};

//! Why a running paste fell back; the behaviour is the same for every reason
enum class AbortReason : uint8_t
{
  UserInput,         //!< a key arrived while the paste waited
  ForegroundChanged, //!< the window the user pasted into is not in front
  ClipboardReplaced, //!< something else was copied meanwhile
  FeatureOff         //!< the local switch of the feature was turned off
};

//! What onOffer tells the caller to do with an offer that just arrived
enum class OfferVerdict : uint8_t
{
  Ask,       //!< an ordinary offer: question the user, as always
  AutoAccept //!< the offer of the very transfer this waiter waits for, for the file it asked for
};

//! The end of one entry of the reference: which transfer it was, how it ended
struct PasteItemResult
{
  uint32_t transferId = 0;
  PasteOutcome outcome = PasteOutcome::Aborted;
};

/**
 * @brief PasteWaiter walks the entries of a file reference one at a time.
 *
 * begin() makes up a transfer id through the injected allocator, sends one
 * paste request through the injected sink and waits. The wait ends when the
 * matching offer arrives over the same connection, where onOffer says
 * AutoAccept for that one transfer exactly once, as long as the offer names
 * the file and the size of the entry asked for; when the source refuses the
 * request at once through onInvalid or onPolicyRefused; or after
 * kReplyTimeoutMs of silence, which tick() finds. An accepted entry is over
 * when the engine reports the end of that transfer. Every entry that ends
 * starts the next one, until the batch is reported whole, with one exception:
 * an outcome that holds for the whole reference (NoAnswer, Expired, Used,
 * SourceOff, Busy, TooLarge and Unreadable) ends the batch at once, and every
 * entry still queued is
 * reported with that same outcome, without a request going out for it.
 *
 * The reports are synchronous calls into the owner. While one runs, the
 * waiter is inside a callback: begin() and abort() then do nothing and
 * return false.
 *
 * abort() voids the running entry and the whole queue: the outcome of every
 * item is Aborted, which is the fallback to the receive folder, and the
 * transfer ids of the batch are dead from then on, so a matching offer that
 * arrives later asks normally.
 *
 * The object drives no thread and keeps no timer: time moves only when the
 * owner calls tick() with the current time in milliseconds, and the clock
 * never moves backwards. The deadline of a wait is counted from the moment
 * the waiter was told last, which is 0 until the first tick(): the owner
 * calls tick() with the current time right before begin(), or the first tick
 * after it finds the deadline past and ends the wait as NoAnswer.
 * The connection identity is an opaque string the
 * caller chooses; an incoming event that names another connection than
 * begin() did, or a transfer id of zero, is ignored.
 */
class PasteWaiter
{
public:
  //! Makes up the wire transfer id of the next request on \p connection; 0
  //! when no number can be had, which ends the entry as unanswered
  using IdAllocator = std::function<uint32_t(const std::string &connection)>;

  //! Sends one paste request to \p connection, as the wire carries it
  using RequestSink = std::function<void(const std::string &connection, const PasteRequestMsg &request)>;

  //! One entry of the batch reached its end
  using ItemDoneReport = std::function<void(const PasteItemResult &result)>;

  //! The last entry of the batch ended; \p results holds one entry per file
  using BatchDoneReport = std::function<void(const std::vector<PasteItemResult> &results)>;

  PasteWaiter(IdAllocator allocateId, RequestSink sendRequest);

  void setItemDoneReport(ItemDoneReport report);
  void setBatchDoneReport(BatchDoneReport report);

  /**
   * @brief begin queues one request per entry of \p ref over \p connection
   * and starts the first at once. Refused, with nothing sent, while a batch
   * is already running, or when the connection is empty, the token is all
   * zero, or the reference names no file.
   */
  bool begin(const FileRef &ref, const std::string &connection);

  /**
   * @brief onOffer judges an offer that arrived over \p connection for
   * \p transferId of the file \p name with \p size bytes: AutoAccept for the
   * one transfer this waiter waits for, once, and only when name and size are
   * those of the entry the request named; Ask for anything else, including
   * the voided ids of an aborted batch.
   */
  OfferVerdict onOffer(const std::string &connection, uint32_t transferId, const std::string &name, uint64_t size);

  //! Ends the waiting item at once when \p invalid names it; false otherwise
  bool onInvalid(const std::string &connection, const PasteInvalidMsg &invalid);

  //! The ask policy of the source refused this pull; ends the item at once
  bool onPolicyRefused(const std::string &connection, uint32_t transferId);

  //! The engine finished the accepted transfer; ends its item
  bool transferEnded(uint32_t transferId, TransferEnd end);

  //! Moves the clock to \p nowMs and ends the entry whose answer is due
  void tick(uint64_t nowMs);

  //! Voids the running entry and the queue; every later offer asks normally.
  //! False when nothing ran or a report of this waiter is being called
  bool abort(AbortReason reason);

  //! Whether a batch is running, that is waiting or transferring
  bool isWaiting() const;

private:
  struct Item
  {
    uint32_t index = 0;
    uint32_t transferId = 0;
  };

  enum class Phase : uint8_t
  {
    WaitingReply, //!< the request is out; an answer or five seconds are due
    Transferring  //!< the offer was accepted; the engine runs the transfer
  };

  //! Sends the request of the next entry, or reports the batch done
  void startNext();

  //! Reports \p outcome for the transfer \p transferId through the item report
  void reportItem(uint32_t transferId, PasteOutcome outcome);

  //! Reports the whole batch through the batch report
  bool reportBatch();

  //! Records the end of the running entry and starts the next one
  void finishItem(PasteOutcome outcome);

  std::array<uint32_t, 4> m_token{};
  std::string m_connection;
  std::vector<Item> m_queue;
  std::vector<FileRefEntry> m_files; //!< what the requests ask for, by index
  bool m_inCallback = false; //!< a report of this waiter is being called
  bool m_active = false; //!< whether an entry of the batch is running
  Item m_current;
  Phase m_phase = Phase::WaitingReply;
  uint64_t m_deadlineMs = 0;
  uint64_t m_nowMs = 0;
  std::vector<PasteItemResult> m_results;
  IdAllocator m_allocateId;
  RequestSink m_sendRequest;
  ItemDoneReport m_itemDone;
  BatchDoneReport m_batchDone;
};

} // namespace deskflow::clipboardpaste
