/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/ServerProxy1_11.h"

#include "base/Log.h"
#include "client/Client.h"
#include "deskflow/filetransfer/FileMessages.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"

#include <algorithm>
#include <cstring>

namespace {

using deskflow::filetransfer::FileCell;
using deskflow::filetransfer::FileListMsg;
using deskflow::filetransfer::FileOfferMsg;
using deskflow::filetransfer::FileTargetedOfferMsg;
using deskflow::filetransfer::kMsgFFileListCells;

} // namespace

ServerProxy1_11::ServerProxy1_11(Client *client, deskflow::IStream *stream, IEventQueue *events)
    : ServerProxy1_10(client, stream, events)
{
  // do nothing
}

void ServerProxy1_11::sendLocalInputActivity()
{
  if (!canSend()) {
    return;
  }
  LOG_DEBUG("send local input activity");
  ProtocolUtil::writef(getStream(), kMsgULocalInputActivity);
}

void ServerProxy1_11::sendFileOffer(const FileOfferMsg &msg)
{
  FileTargetedOfferMsg targeted;
  targeted.transferId = msg.transferId;
  targeted.sizeHigh = msg.sizeHigh;
  targeted.sizeLow = msg.sizeLow;
  targeted.fileName = msg.fileName;
  targeted.targetName = msg.targetName;
  deskflow::filetransfer::encode(*getStream(), targeted);
}

void ServerProxy1_11::readOffer(FileOfferMsg &msg)
{
  FileTargetedOfferMsg targeted;
  deskflow::filetransfer::decode(*getStream(), targeted);
  msg.transferId = targeted.transferId;
  msg.sizeHigh = targeted.sizeHigh;
  msg.sizeLow = targeted.sizeLow;
  msg.fileName = targeted.fileName;
  msg.targetName = targeted.targetName;
}

void ServerProxy1_11::writeList(const FileListMsg &msg)
{
  const bool hasCells = msg.selfCell.located;
  const auto located =
      std::any_of(msg.cells.begin(), msg.cells.end(), [](const FileCell &cell) { return cell.located; });
  if (!hasCells && !located) {
    ServerProxy1_10::writeList(msg);
    return;
  }
  deskflow::filetransfer::encodeListWithCells(*getStream(), msg);
}

bool ServerProxy1_11::isList(const uint8_t *code)
{
  return memcmp(code, kMsgFFileListCells, 4) == 0 || ServerProxy1_10::isList(code);
}

void ServerProxy1_11::readList(const uint8_t *code, FileListMsg &msg)
{
  if (memcmp(code, kMsgFFileListCells, 4) != 0) {
    ServerProxy1_10::readList(code, msg);
    return;
  }
  deskflow::filetransfer::decodeListWithCells(*getStream(), msg);
}

ServerProxy::ConnectionResult ServerProxy1_11::parseMessage(const uint8_t *code)
{
  if (memcmp(code, kMsgCReleaseInput, 4) == 0) {
    uint16_t buttonMask = 0;
    ProtocolUtil::readf(getStream(), kMsgCReleaseInput + 4, &buttonMask);
    LOG_DEBUG("recv release input with button mask 0x%04x", buttonMask);
    releaseInputReceived(buttonMask);
    return ConnectionResult::Okay;
  }
  return ServerProxy1_10::parseMessage(code);
}

void ServerProxy1_11::releaseInputReceived(uint16_t buttonMask)
{
  getClient()->releaseInput(buttonMask);
}
