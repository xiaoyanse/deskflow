/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "common/IpcPayload.h"
#include "gui/core/FileTransferController.h"

#include <QMetaObject>
#include <QString>
#include <QTest>

/**
 * @file FileReceivePromptTestHelpers.h
 * @brief Core messages of the receive prompt tests, written the way the core sends them.
 */
namespace deskflow::gui::test {

using deskflow::ipc::FileReceiveRequest;
using deskflow::ipc::FileReceiveResolved;

constexpr int kCloseDelayMs = 50;

inline const QString kNameA = QStringLiteral("a.pdf");
inline const QString kNameB = QStringLiteral("b.pdf");

inline QString requestArgument(quint32 id, const QString &name)
{
  return deskflow::ipc::encodePayload(FileReceiveRequest{id, name, 1024});
}

inline QString requestWithSourceArgument(quint32 id, const QString &name, const QString &source)
{
  return deskflow::ipc::encodePayload(FileReceiveRequest{id, name, 1024, source});
}

inline QString resolvedArgument(quint32 id, const QString &reason)
{
  return deskflow::ipc::encodePayload(FileReceiveResolved{id, reason});
}

/**
 * @brief feed hands a core message to a controller, also one the main window owns.
 */
inline void feed(FileTransferController &controller, const QString &command, const QString &argument)
{
  QVERIFY(
      QMetaObject::invokeMethod(
          &controller, "onCommandReceived", Qt::DirectConnection, Q_ARG(QString, command), Q_ARG(QString, argument)
      )
  );
}

} // namespace deskflow::gui::test
