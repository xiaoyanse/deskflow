/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 - 2026 Deskflow Developers
 * SPDX-FileCopyrightText: (C) 2012 - 2016, 2026 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2002 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "client/UpstreamInput.h"
#include "deskflow/IClient.h"

#include "base/Event.h"
#include "base/EventTypes.h"
#include "common/Enums.h"
#include "deskflow/IClipboard.h"
#include "deskflow/clipboardpaste/CopiedFileList.h"
#include "net/NetworkAddress.h"

#include <climits>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

class Clipboard;
class Event;
class EventQueueTimer;
namespace deskflow {
class Computer;
}
class ServerProxy;
class ServerProxy1_9;
class ServerProxy1_10;

// full definition in deskflow/IPlatformComputer.h
enum class LocalMode : std::uint8_t;
class IDataSocket;
class ISocketFactory;
namespace deskflow {
class IStream;
}
//! The files the system clipboard names as copied, and what a paste asks for
namespace deskflow::clipboardpaste {
class PasteSource;
}
class IEventQueue;
class Thread;
class TCPSocket;

//! Deskflow client
/*!
This class implements the top-level client algorithms for deskflow.
*/
class Client : public IClient
{
public:
  class DisconnectRequest : public EventData
  {
  public:
    enum class Kind
    {
      Disconnect,
      Refuse
    };

    DisconnectRequest(Kind kind, const char *message);
    DisconnectRequest(deskflow::core::ConnectionRefusal reason, const char *message);

    Kind kind() const
    {
      return m_kind;
    }

    deskflow::core::ConnectionRefusal refusalReason() const
    {
      return m_refusalReason;
    }

    const char *message() const
    {
      return m_message.empty() ? nullptr : m_message.c_str();
    }

  private:
    Kind m_kind = Kind::Disconnect;
    deskflow::core::ConnectionRefusal m_refusalReason = deskflow::core::ConnectionRefusal::ProtocolError;
    std::string m_message;
  };

  class FailInfo
  {
  public:
    explicit FailInfo(const char *what) : m_what(what)
    {
      // do nothing
    }
    bool m_retry = false;
    QString m_what;
  };

public:
  /*!
  This client will attempt to connect to the server using \p name
  as its name and \p address as the server's address and \p factory
  to create the socket.  \p computer is    the local computer.
  */
  Client(
      IEventQueue *events, const std::string &name, const NetworkAddress &address, ISocketFactory *socketFactory,
      deskflow::Computer *computer
  );
  Client(Client const &) = delete;
  Client(Client &&) = delete;
  ~Client() override;

  Client &operator=(Client const &) = delete;
  Client &operator=(Client &&) = delete;

  //! @name manipulators
  //@{

  //! Connect to server
  /*!
  Starts an attempt to connect to the server.  This is ignored if
  the client is trying to connect or is already connected.
  */
  void connect(size_t addressIndex = 0);
  void setServerAddress(const NetworkAddress &address);

  //! Disconnect
  /*!
  Disconnects from the server with an optional error message.
  */
  void disconnect(const char *msg);

  //! Refuse connection
  /*!
  Disconnects from the server with an optional error message.
  Unlike disconnect this function doesn't try to use other ip addresses
  */
  void refuseConnection(deskflow::core::ConnectionRefusal reason, const char *msg);

  //! Notify of handshake complete
  /*!
  Notifies the client that the connection handshake has completed.
  */
  virtual void handshakeComplete();

  /**
   * Set the handler that is told when the proxy of the connection was built
   * and, with \c nullptr, right before it goes away. The proxy is a
   * ServerProxy1_11 when the server speaks 1.11, a ServerProxy1_10 when it
   * speaks 1.10, another one otherwise. The
   * handler must not keep the proxy.
   */
  using ProxyBinding = std::function<void(ServerProxy *)>;
  void setProxyBinding(ProxyBinding binding)
  {
    m_proxyBinding = std::move(binding);
  }

  /**
   * Set the handler that sees the keys of the local user for a paste-to-send-
   * files. The keys are only seen: every key is carried out as before.
   */
  struct PasteKeys
  {
    //! answers whether \p key going down started a paste; sees a repeat too
    std::function<bool(KeyID, KeyModifierMask)> keyDown;
    std::function<void(KeyID)> keyUp;
  };
  void setPasteKeys(PasteKeys keys)
  {
    m_pasteKeys = std::move(keys);
  }

  //! Set what registers the files copied here; not owned, may be null. A copy
  //! is registered once per clipboard time, when its clipboard is sent.
  void setPasteSource(deskflow::clipboardpaste::PasteSource *source)
  {
    m_pasteSource = source;
  }
  //! setCopiedFileListFactory names how the file list of this platform is
  //! read; the platform's own list unless a factory is set.
  void setCopiedFileListFactory(std::function<std::unique_ptr<deskflow::clipboardpaste::CopiedFileList>()> factory)
  {
    m_copiedFiles = factory ? factory() : nullptr;
  }
  //! Whether this computer owns \p id: a paste here then finds its own copy.
  bool ownsClipboard(ClipboardID id) const
  {
    return m_ownClipboard[id];
  }
  //! The bytes of the file reference a paste reads back on this computer;
  //! the last one received over the wire, or one the platform holds; empty
  //! if none
  std::string localFileRef(ClipboardID id) const;

  //@}
  //! @name accessors
  //@{

  //! Test if connected
  /*!
  Returns true if the client is successfully connected to the server.
  */
  bool isConnected() const;

  //! Test if connecting
  /*!
  Returns true if the client is currently attempting to connect to
  the server.
  */
  bool isConnecting() const;

  //! Get address of server
  /*!
  Returns the address of the server the client is connected (or wants
  to connect) to.
  */
  NetworkAddress getServerAddress() const;

  //! Return last resolved adresses count
  size_t getLastResolvedAddressesCount() const
  {
    return m_resolvedAddressesCount;
  }
  size_t getMaximumClipboardReceiveSizeBytes() const;

  //! The minor version negotiated with the server of the current connection
  int16_t negotiatedMinorVersion() const
  {
    return m_negotiatedMinor;
  }

  //@}

  // IComputer overrides
  void *getEventTarget() const final;
  bool getClipboard(ClipboardID id, IClipboard *) const override;
  void getShape(int32_t &x, int32_t &y, int32_t &width, int32_t &height) const override;
  void getCursorPos(int32_t &x, int32_t &y) const override;

  //! Notify of local mode change
  /*!
  Delivers the mode the server assigned to this computer.  When the mode
  becomes Watch the local key state is released, since the hooks may have
  left keys counted as pressed while relaying.
  */
  void setLocalMode(LocalMode mode);

  //! Lift the keys and the mouse buttons of \p buttonMask
  /*!
  Delivers kMsgCReleaseInput (protocol 1.11).  Every key is lifted, and the
  mouse buttons of the mask; the local mode is left alone.
  */
  void releaseInput(uint16_t buttonMask);

  // IClient overrides
  void enter(int32_t xAbs, int32_t yAbs, uint32_t seqNum, KeyModifierMask mask, bool forScreensaver) override;
  bool leave() override;
  void setClipboard(ClipboardID, const IClipboard *) override;
  void grabClipboard(ClipboardID) override;
  void setClipboardDirty(ClipboardID, bool) override;
  void keyDown(KeyID, KeyModifierMask, KeyButton, const std::string &) override;
  void keyRepeat(KeyID, KeyModifierMask, int32_t count, KeyButton, const std::string &lang) override;
  void keyUp(KeyID, KeyModifierMask, KeyButton) override;
  void mouseDown(ButtonID) override;
  void mouseUp(ButtonID) override;
  void mouseMove(int32_t xAbs, int32_t yAbs) override;
  void mouseRelativeMove(int32_t xRel, int32_t yRel) override;
  void mouseWheel(int32_t xDelta, int32_t yDelta) override;
  void screensaver(bool activate) override;
  void resetOptions() override;
  void setOptions(const OptionsList &options) override;
  std::string getName() const override;

private:
  void saveRelativeRestorePosition();
  void sendClipboard(ClipboardID);
  void addFileRef(ClipboardID id, Clipboard &clipboard);
  void noteReceivedFileRef(ClipboardID id, const IClipboard *clipboard);
  void sendEvent(deskflow::EventTypes);
  void sendConnectionFailedEvent(const char *msg);
  void setupConnecting();
  void setupConnection();
  bool setupComputer(int16_t protocolMinor);
  void setupTimer();
  void cleanup();
  void cleanupConnecting();
  void cleanupConnection();
  void cleanupComputer();
  void cleanupTimer();
  void cleanupStream();
  void handleConnected();
  void handleConnectionFailed(const Event &event);
  void handleConnectTimeout();
  void handleOutputError();
  void handleDisconnected();
  void handleDisconnectRequested(const Event &event);
  void handleShapeChanged();
  void handleClipboardGrabbed(const Event &event);
  void handleHello();
  void handleSuspend();
  void handleResume();
  void sendClipboardThread(void *);
  void bindNetworkInterface(IDataSocket *socket) const;

private:
  // the client tests reach the stream and the proxy setup directly
  friend class ServerProxyTests;
  friend class ClientEdgeSendTests;
  friend class ServerProxy1_10Tests;
  friend class ServerProxy1_11Tests;
  friend class ServerProxySplitArrivalTests;
  friend class ClipboardPasteGateTests;
  friend class ClipboardPasteWiringTests;

  // local input and edge hits sent upstream (protocol 1.9 and later)
  UpstreamInput m_upstreamInput;

  std::string m_name;
  NetworkAddress m_serverAddress;
  ISocketFactory *m_socketFactory = nullptr;
  deskflow::Computer *m_computer = nullptr;
  deskflow::IStream *m_stream = nullptr;
  EventQueueTimer *m_timer = nullptr;
  ServerProxy *m_server = nullptr;
  int16_t m_negotiatedMinor = -1;
  ProxyBinding m_proxyBinding;
  PasteKeys m_pasteKeys;
  deskflow::clipboardpaste::PasteSource *m_pasteSource = nullptr;
  std::unique_ptr<deskflow::clipboardpaste::CopiedFileList> m_copiedFiles;
  bool m_ready = false;
  bool m_active = false;
  bool m_suspended = false;
  bool m_connectOnResume = false;
  bool m_ownClipboard[kClipboardEnd];
  bool m_sentClipboard[kClipboardEnd];
  IClipboard::Time m_timeClipboard[kClipboardEnd];
  std::string m_dataClipboard[kClipboardEnd];
  // the platform clipboard cannot keep a reference of 1.12 to read back, so
  // the client holds the last one each clipboard of the wire arrived with
  std::string m_receivedFileRef[kClipboardEnd];
  IEventQueue *m_events = nullptr;
  bool m_useSecureNetwork = false;
  bool m_enableClipboard = true;
  bool m_relativeMouseMoves = false;
  bool m_hasRelativeRestorePosition = false;
  int32_t m_relativeRestoreX = 0;
  int32_t m_relativeRestoreY = 0;
  size_t m_maximumClipboardSize = INT_MAX;
  size_t m_resolvedAddressesCount = 0;
};
