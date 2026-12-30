/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include <string>

class BaseClientProxy;

/**
 * @brief ServerPeerObserver is told by Server when a secondary computer joins
 * or leaves. It is how a feature that keeps state per connection learns of
 * them without Server knowing of the feature.
 *
 * Both calls are made on the event thread of the server, inside the call that
 * changes the set of computers. The proxy of a client that left is not used
 * after the call and may be deleted right after it.
 */
class ServerPeerObserver
{
public:
  ServerPeerObserver() = default;
  ServerPeerObserver(const ServerPeerObserver &) = delete;
  ServerPeerObserver(ServerPeerObserver &&) = delete;
  virtual ~ServerPeerObserver() = default;

  ServerPeerObserver &operator=(const ServerPeerObserver &) = delete;
  ServerPeerObserver &operator=(ServerPeerObserver &&) = delete;

  /**
   * @brief peerAdopted reports a client that joined, after it is in the set
   * and before it is sent its options. \p canonicalName is the name the
   * configuration knows it by.
   */
  virtual void peerAdopted(BaseClientProxy *client, const std::string &canonicalName) = 0;

  /**
   * @brief peerRemoved reports a client that left the set: it disconnected,
   * or the server is closing it and its name is free for a new connection.
   * A pointer that was never adopted is not reported.
   */
  virtual void peerRemoved(BaseClientProxy *client) = 0;
};
