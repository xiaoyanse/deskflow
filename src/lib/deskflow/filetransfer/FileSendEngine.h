/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileSender.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace deskflow::filetransfer {

/**
 * @brief SendEngineEvents is how a FileSendEngine reports back. The three
 * callbacks tell the same as the signals of FileTransferWorker: state is a
 * SenderState, cancelReason a CancelReason and meaningful only for a
 * cancelled transfer, and resultStatus an FTDN status or NoResult.
 */
struct SendEngineEvents
{
  std::function<void(const std::string &bytes)> messageReady;
  std::function<void(uint8_t state, uint8_t cancelReason, uint8_t resultStatus)> transferEnded;
  std::function<void(uint8_t status)> resultReceived;
};

/**
 * @brief FileSendEngine runs the sending side of one transfer: a FileSender
 * with its source. The inputs are those of FileSender without the time; the
 * engine tells the time itself. What the sender has to say leaves only
 * through the events, in the order it happened.
 *
 * The owner releases the engine inside transferEnded or resultReceived. An
 * engine that reports from inside one of its inputs must be through with its
 * work when the event is raised, because nothing of it is touched after.
 */
class FileSendEngine
{
public:
  FileSendEngine() = default;
  FileSendEngine(const FileSendEngine &) = delete;
  FileSendEngine(FileSendEngine &&) = delete;
  virtual ~FileSendEngine() = default;

  FileSendEngine &operator=(const FileSendEngine &) = delete;
  FileSendEngine &operator=(FileSendEngine &&) = delete;

  virtual void offer(const FileOfferMsg &msg) = 0;
  virtual void onAccept(const FileAcceptMsg &msg) = 0;
  virtual void onWindowUpdate(const WindowUpdateMsg &msg) = 0;
  virtual void onAck(const FileAckMsg &msg) = 0;
  virtual void onResult(const FileResultMsg &msg) = 0;
  virtual void onCancel(const FileCancelMsg &msg) = 0;
  virtual void cancel(CancelReason reason) = 0;
};

/**
 * @brief SendEngineFactory makes the engine of one transfer for a source.
 * The events live as long as the engine.
 */
using SendEngineFactory =
    std::function<std::unique_ptr<FileSendEngine>(ReadCallback source, const SendEngineEvents &events)>;

} // namespace deskflow::filetransfer
