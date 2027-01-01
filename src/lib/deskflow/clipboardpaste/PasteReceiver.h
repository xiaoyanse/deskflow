/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/KeyTypes.h"
#include "deskflow/clipboardpaste/PasteFileRef.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"
#include "deskflow/clipboardpaste/PasteWaiter.h"

#include <cstdint>
#include <functional>
#include <string>

//! The controller that turns a paste key of the local user into a paste
namespace deskflow::clipboardpaste {

/**
 * @brief PasteKeyBits is which bits of a key modifier mask make the paste
 * chords. Only these bits are looked at: a bit that is none of them, such as
 * the button bit X11 adds while a mouse button is held, changes nothing.
 */
struct PasteKeyBits
{
  KeyModifierMask ctrl = 0;   //!< with V: the paste of the applications
  KeyModifierMask shift = 0;  //!< with Insert: the paste of the terminals
  KeyModifierMask others = 0; //!< any of these makes another chord
};

//! PasteKeyBits as the product's mask lays them out
inline constexpr PasteKeyBits kPasteKeyBits{
    KeyModifierControl, KeyModifierShift,
    KeyModifierAlt | KeyModifierMeta | KeyModifierSuper | KeyModifierAltGr | KeyModifierLevel5Lock};

/**
 * @brief How a pasted file ended, as a code for the owner to word: the
 * outcomes of the waiter, and next to Aborted the reason of the fallback.
 */
enum class PasteResultCode : uint8_t
{
  Completed,         //!< the transfer of the file landed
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
  Aborted            //!< the paste was given up; abortReason says why
};

//! The end of one pasted file, as the result report hands it over
struct PasteResult
{
  PasteResultCode code = PasteResultCode::Aborted;
  uint32_t transferId = 0;
  AbortReason abortReason = AbortReason::UserInput; //!< read only when code is Aborted
  uint32_t ignoredEntries = 0;                      //!< files of the reference that were not pasted
};

/**
 * @brief PasteReceiver is the receiver side of a paste: it tells the paste key
 * of the local user from any other key, reads the reference that the local
 * clipboard holds, and lets its waiter ask the source for the first file.
 *
 * The key is recognised, never taken: nothing is swallowed, replayed or
 * changed in the key stream, so the applications paste what they always
 * pasted. The first version pastes one file; the rest of the reference is
 * left alone and counted in ignoredEntries.
 *
 * begin() and abort() of the waiter are called from here, and the reports of
 * the waiter are the result report of this class: one report per pasted file.
 * The report is a synchronous call into the owner; while it runs, every
 * method of this class does nothing.
 */
class PasteReceiver
{
public:
  //! Reads the bytes of the reference on the local clipboard; empty if none
  using RefBytesReader = std::function<std::string()>;

  //! The connection the reference came from; empty when there is none
  using SourceConnection = std::function<std::string()>;

  //! Whether this computer is the source of the reference: its native paste is kept
  using LocalSource = std::function<bool()>;

  //! One pasted file reached its end
  using ResultReport = std::function<void(const PasteResult &result)>;

  /**
   * @brief PasteReceiver takes over the two reports of \p waiter.
   */
  PasteReceiver(
      PasteWaiter &waiter, RefBytesReader readRefBytes, SourceConnection connection, LocalSource isLocalSource
  );

  void setResultReport(ResultReport report);

  /**
   * @brief isPasteKey says whether \p keyId under \p mask is a paste key:
   * V under Control, or Insert under Shift, in each case without the other
   * chord's key and without any of bits.others.
   */
  static bool isPasteKey(KeyID keyId, KeyModifierMask mask, const PasteKeyBits &bits = kPasteKeyBits);

  /**
   * @brief noteKeyDown sees a key going down. A paste key starts a batch when
   * the switch is on, no batch runs, this computer is not the source, and
   * the local clipboard holds a decodable reference. The same key going down
   * again before it went up is the auto repeat of one paste: nothing starts.
   *
   * The wait this starts is timed from the moment tick() told the waiter the
   * time last: tick() is called with the current time right before this, or
   * the paste ends as unanswered on the next tick.
   */
  bool noteKeyDown(KeyID keyId, KeyModifierMask mask);

  //! A key went up: a later press of it is a new one
  void noteKeyUp(KeyID keyId);

  //! Judges an offer that arrived; AutoAccept is for the transfer waited for only
  OfferVerdict offer(const std::string &connection, uint32_t transferId, const std::string &name, uint64_t size);

  //! The source refuses the request of \p invalid
  bool invalid(const std::string &connection, const PasteInvalidMsg &invalid);

  //! The ask policy of the source refused the pull of \p transferId
  bool policyRefused(const std::string &connection, uint32_t transferId);

  //! The engine finished an accepted transfer
  bool transferEnded(uint32_t transferId, TransferEnd end);

  /**
   * @brief tick moves the clock of the waiter. It also finds a switch that was
   * turned off meanwhile, and aborts a running batch for that reason.
   */
  void tick(uint64_t nowMs);

  //! E3: a key of the user arrived while the paste waited; ends the batch
  bool noteOtherInput();
  //! E3: the window pasted into is not in front any more; ends the batch
  bool foregroundChanged();
  //! Something else was copied meanwhile; ends the batch
  bool clipboardReplaced();
  //! S4: the switch was turned off; ends the batch
  bool featureOff();

  //! Whether a batch is running, that is waiting or transferring
  bool isWaiting() const;

private:
  bool endBatch(AbortReason reason);
  bool startPaste();

  PasteWaiter &m_waiter;
  RefBytesReader m_readRefBytes;
  SourceConnection m_connection;
  LocalSource m_isLocalSource;
  ResultReport m_report;
  KeyID m_heldKey = 0;
  uint32_t m_ignoredEntries = 0;
  AbortReason m_abortReason = AbortReason::UserInput;
  bool m_inReport = false;
};

} // namespace deskflow::clipboardpaste
