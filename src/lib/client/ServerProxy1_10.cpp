/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "client/ServerProxy1_10.h"

#include "client/Client.h"

#include "base/Log.h"
#include "deskflow/DeskflowException.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IOException.h"

#include <cstring>

namespace {

using deskflow::filetransfer::kMsgFFileAccept;
using deskflow::filetransfer::kMsgFFileAck;
using deskflow::filetransfer::kMsgFFileCancel;
using deskflow::filetransfer::kMsgFFileChunk;
using deskflow::filetransfer::kMsgFFileDataEnd;
using deskflow::filetransfer::kMsgFFileList;
using deskflow::filetransfer::kMsgFFileOffer;
using deskflow::filetransfer::kMsgFFileQuery;
using deskflow::filetransfer::kMsgFFileResult;
using deskflow::filetransfer::kMsgFSwitchPause;
using deskflow::filetransfer::kMsgFWindowUpdate;

//! Hands \p msg to \p receive when file transfer is on and there is a receiver.
template <typename Msg>
void deliverFile(
    ServerProxyFileMessages *messages, void (ServerProxyFileMessages::*receive)(const Msg &), bool enabled,
    const Msg &msg
)
{
  if (enabled && messages != nullptr) {
    (messages->*receive)(msg);
  }
}

} // namespace

ServerProxy1_10::ServerProxy1_10(Client *client, deskflow::IStream *stream, IEventQueue *events)
    : ServerProxy1_9(client, stream, events)
{
  // do nothing
}

void ServerProxy1_10::setFileTransferEnabled(bool enabled)
{
  m_fileTransferEnabled = enabled;
}

void ServerProxy1_10::sendFileOffer(const FileOfferMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

void ServerProxy1_10::sendFileAccept(const FileAcceptMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

void ServerProxy1_10::sendFileQuery(const FileQueryMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

void ServerProxy1_10::sendFileList(const FileListMsg &msg)
{
  writeList(msg);
}

void ServerProxy1_10::sendSwitchPause(const SwitchPauseMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

void ServerProxy1_10::sendWindowUpdate(const WindowUpdateMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

void ServerProxy1_10::sendFileCancel(const FileCancelMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

void ServerProxy1_10::sendFileChunk(const FileChunkMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

void ServerProxy1_10::sendFileAck(const FileAckMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

void ServerProxy1_10::sendFileDataEnd(const FileDataEndMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

void ServerProxy1_10::sendFileResult(const FileResultMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

ServerProxy::ConnectionResult ServerProxy1_10::parseMessage(const uint8_t *code)
{
  return parseFileMessage(code) ? ConnectionResult::Okay : ServerProxy1_9::parseMessage(code);
}

bool ServerProxy1_10::parseFileMessage(const uint8_t *code)
{
  // Every 1.10 code ends here. A message that broke a limit has been consumed
  // to its end by the decoder and is dropped, so the stream stays where the
  // next message starts. A bad length beyond the hard limit of the protocol
  // is not caught: it ends the connection, as for any other message.
  bool bad = false;
  const bool deliver = m_fileTransferEnabled && m_fileMessages != nullptr;
  try {
    if (memcmp(code, kMsgFFileOffer, 4) == 0) {
      FileOfferMsg msg;
      readOffer(msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::fileOffer, deliver, msg);
    } else if (memcmp(code, kMsgFFileAccept, 4) == 0) {
      FileAcceptMsg msg;
      deskflow::filetransfer::decode(*getStream(), msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::fileAccept, deliver, msg);
    } else if (memcmp(code, kMsgFFileQuery, 4) == 0) {
      FileQueryMsg msg;
      deskflow::filetransfer::decode(*getStream(), msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::fileQuery, deliver, msg);
    } else if (isList(code)) {
      FileListMsg msg;
      readList(code, msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::fileList, deliver, msg);
    } else if (memcmp(code, kMsgFSwitchPause, 4) == 0) {
      SwitchPauseMsg msg;
      deskflow::filetransfer::decode(*getStream(), msg);
      switchPauseReceived(msg.leaseSeconds);
    } else if (memcmp(code, kMsgFWindowUpdate, 4) == 0) {
      WindowUpdateMsg msg;
      deskflow::filetransfer::decode(*getStream(), msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::windowUpdate, deliver, msg);
    } else if (memcmp(code, kMsgFFileCancel, 4) == 0) {
      FileCancelMsg msg;
      deskflow::filetransfer::decode(*getStream(), msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::fileCancel, deliver, msg);
    } else if (memcmp(code, kMsgFFileChunk, 4) == 0) {
      FileChunkMsg msg;
      deskflow::filetransfer::decode(*getStream(), msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::fileChunk, deliver, msg);
    } else if (memcmp(code, kMsgFFileAck, 4) == 0) {
      FileAckMsg msg;
      deskflow::filetransfer::decode(*getStream(), msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::fileAck, deliver, msg);
    } else if (memcmp(code, kMsgFFileDataEnd, 4) == 0) {
      FileDataEndMsg msg;
      deskflow::filetransfer::decode(*getStream(), msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::fileDataEnd, deliver, msg);
    } else if (memcmp(code, kMsgFFileResult, 4) == 0) {
      FileResultMsg msg;
      deskflow::filetransfer::decode(*getStream(), msg);
      deliverFile(m_fileMessages, &ServerProxyFileMessages::fileResult, deliver, msg);
    } else {
      return false;
    }
  } catch (const deskflow::filetransfer::BadFileMessageException &) {
    bad = true;
  } catch (const IOException &) {
    throw BadClientException("Incomplete file transfer message");
  }

  if (bad) {
    LOG_WARN("bad file transfer message from the server dropped");
  }
  return true;
}

void ServerProxy1_10::readOffer(FileOfferMsg &msg)
{
  deskflow::filetransfer::decode(*getStream(), msg);
}

void ServerProxy1_10::writeList(const FileListMsg &msg)
{
  deskflow::filetransfer::encode(*getStream(), msg);
}

bool ServerProxy1_10::isList(const uint8_t *code)
{
  return memcmp(code, kMsgFFileList, 4) == 0;
}

void ServerProxy1_10::readList(const uint8_t *code, FileListMsg &msg)
{
  (void)code;
  deskflow::filetransfer::decode(*getStream(), msg);
}

void ServerProxy1_10::switchPauseReceived(uint16_t leaseSeconds)
{
  if (m_fileMessages != nullptr) {
    m_fileMessages->switchPause(SwitchPauseMsg{leaseSeconds});
  }
}
