/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/clipboardpaste/PasteFileRef.h"

#include <cstdint>

namespace deskflow {
class IStream;
}

//! The two messages of protocol 1.12, which let a peer pull files on paste
namespace deskflow::clipboardpaste {

//! The minor version that carries the file reference and these messages
inline constexpr int16_t kMinorVersion = 12;

/** FPRQ: ask the source of a reference for one of its files. */
extern const char *const kMsgFPasteRequest;
/** FPIV: the source refuses a paste request with a reason. */
extern const char *const kMsgFPasteInvalid;

/**
 * @brief PasteRequestMsg names one file of a reference by its token and index,
 * with the transfer id the requester made up. It carries no screen name: who
 * asks is known from the connection, never from the message.
 */
struct PasteRequestMsg
{
  uint32_t transferId = 0;
  uint32_t index = 0;
  std::array<uint32_t, 4> token{};
  bool operator==(const PasteRequestMsg &) const = default;
};

//! Why a source did not start the transfer of a paste request
enum class PasteRefusal : uint8_t
{
  Expired = 1,   //!< the reference is older than its lifetime
  Used = 2,      //!< the token was already consumed by an earlier request
  Changed = 3,   //!< the file is not what it was when copied
  SourceOff = 4, //!< the feature is off at the source
  Busy = 5,      //!< the source is busy with a transfer in the same direction
  TooLarge = 6,  //!< the file is over what one transfer may carry
  Unreadable = 7 //!< the file cannot be read at the source
};

/** FPIV answers the request of \c transferId; no transfer is started. */
struct PasteInvalidMsg
{
  uint32_t transferId = 0;
  PasteRefusal reason = PasteRefusal::Expired;
  bool operator==(const PasteInvalidMsg &) const = default;
};

//! Where a proxy hands over the FPIV it parsed; not owned
class ServerProxyPasteMessages
{
public:
  ServerProxyPasteMessages() = default;
  ServerProxyPasteMessages(const ServerProxyPasteMessages &) = delete;
  ServerProxyPasteMessages &operator=(const ServerProxyPasteMessages &) = delete;
  virtual ~ServerProxyPasteMessages() = default;

  virtual void pasteInvalid(const PasteInvalidMsg &) = 0;
};

//! Where a proxy hands over the FPRQ and the FPIV it parsed; not owned
class ClientProxyPasteMessages
{
public:
  ClientProxyPasteMessages() = default;
  ClientProxyPasteMessages(const ClientProxyPasteMessages &) = delete;
  ClientProxyPasteMessages &operator=(const ClientProxyPasteMessages &) = delete;
  virtual ~ClientProxyPasteMessages() = default;

  virtual void pasteRequest(const PasteRequestMsg &) = 0;
  //! The peer refused the request of \p invalid; no transfer of it starts
  virtual void pasteInvalid(const PasteInvalidMsg &) = 0;
};

/**
 * @brief encode writes the code and the payload of a message with the field
 * formats of the protocol tools.
 */
void encode(deskflow::IStream &stream, const PasteRequestMsg &msg);
void encode(deskflow::IStream &stream, const PasteInvalidMsg &msg);

/**
 * @brief decode reads the payload of a message whose code was matched.
 *
 * A request with a zero token or id, and a refusal with an id of zero or a
 * reason outside PasteRefusal, is BadFileMessageException once it has been
 * read to its end. A payload that ends early throws IOEndOfStreamException.
 * Either way \p msg is left at its default value.
 */
void decode(deskflow::IStream &stream, PasteRequestMsg &msg);
void decode(deskflow::IStream &stream, PasteInvalidMsg &msg);

} // namespace deskflow::clipboardpaste
