/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "FakePlatformComputer.h"
#include "FakeStreams.h"
#include "deskflow/ProtocolUtil.h"
#include "server/Config.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

class ClientProxy1_9;
class PrimaryClient;
class Server;
namespace deskflow {
class Computer;
}

//! Test support code; not part of any shipped library.
namespace deskflow::test {

//! A secondary computer of the fixture and its name.
enum class Peer : uint8_t
{
  A, ///< Right of S
  B  ///< Below S
};

//! Number of peers in a fixture.
constexpr int kPeerCount = 2;

//! Name of the primary computer in the layout.
constexpr char kPrimaryName[] = "S";

//! How the computers are linked.
enum class Layout : uint8_t
{
  Default, ///< The layout drawn below

  /*!
  A row, S | A | B, with the same sizes.  S and A are linked both ways as
  below.  B's left edge leads to A, but A's right edge leads nowhere: the
  link exists in one direction only.
  */
  Chain
};

/*!
The real server on fakes: a FakeEventQueue, a Computer over a
FakePlatformComputer set as primary, a PrimaryClient, a Config layout and a
Server, with one ClientProxy1_9 per peer on a FakeStream.

Layout, with the sizes fed to the proxies:

    +--------------+-----+
    |      S       |  A  |   S: 1920x1080   A: 1024x768
    | 1920 x 1080  |1024 |
    |              | x   |
    |              | 768 |
    +-------+------+-----+
    |   B   |                 B: 800x600
    +-------+

The left and top edges of S have no neighbour.  Layout::Chain puts B to the
right of A instead, see Layout.

One fixture is one server; a test builds its own. The test object owns one
Arch, one Log and one FakeAppUtil and calls Arch::init() before the first
fixture is built (see ServerSmokeTests.cpp).

Nothing here waits on a clock: timers fire on advanceTime().
*/
class RealServerFixture
{
public:
  using ScreenOptions = deskflow::server::Config::ScreenOptions;

  //! Options added to the layout before the server is built.
  struct Options
  {
    Options();

    ScreenOptions global;
    std::map<std::string, ScreenOptions> computers; ///< By canonical name

    /*!
    The platform of S. The server's computer object owns and deletes it. Null:
    the fixture builds a FakePlatformComputer.
    */
    FakePlatformComputer *primaryPlatform;

    /*!
    The protocol minor version the peers negotiate, 9, 10 or 11. At 10 the
    fixture builds a ClientProxy1_10 for every peer, at 11 a ClientProxy1_11,
    and sets the version the proxy reports, as the unknown proxy of a real
    connection does after the hello.
    */
    int peerMinorVersion = 9;
  };

  //! One message read from the stream of a peer.
  struct ReceivedMessage
  {
    std::string code;            ///< Four characters
    std::vector<int32_t> values; ///< Integers and list items in wire order
    std::string text;            ///< String argument, empty when there is none
  };

  //! \p layout selects the links between the computers.
  explicit RealServerFixture(const Options &options = Options(), Layout layout = Layout::Default);
  ~RealServerFixture();

  RealServerFixture(const RealServerFixture &) = delete;
  RealServerFixture(RealServerFixture &&) = delete;
  RealServerFixture &operator=(const RealServerFixture &) = delete;
  RealServerFixture &operator=(RealServerFixture &&) = delete;

  //! @name parts
  //@{
  FakeEventQueue &events() const;
  Server &server() const;
  FakePlatformComputer &primary() const;

  //! The proxy of \p peer, or nullptr once the server dropped the client.
  ClientProxy1_9 *proxy(Peer peer) const;
  //! Bytes the proxy of \p peer has not read yet.
  uint32_t pendingUpstream(Peer peer) const;
  bool isConnected(Peer peer) const;
  //@}

  //! @name driving
  //@{
  //! Dispatches events until the queue is quiet.
  void settle();

  //! The physical cursor of S moves to \p x, \p y.
  void movePrimaryCursor(int32_t x, int32_t y);

  //! The cursor of the active secondary moves by \p dx, \p dy.
  void moveRelative(int32_t dx, int32_t dy);

  //! moveRelative() one pixel at a time, as a mouse does, until the server
  //! switches computers or the whole distance is moved. \p dx or \p dy is
  //! zero. Returns true when it switched.
  bool moveRelativeInSteps(int32_t dx, int32_t dy);

  //! The physical cursor of S enters the jump zone of \p direction.
  void postLocalEdgeHit(Direction direction, int32_t x, int32_t y);

  //! Local input is detected on S. There is no event data.
  void postLocalInputActivity();

  //! A mouse button of S goes down or up: a physical button event of S.
  void postPrimaryButton(ButtonID button, bool press);

  //! A hotkey of S fires: switch to the computer in \p direction.
  void postSwitchInDirection(Direction direction);

  //! A hotkey of S fires: toggle to the next computer.
  void postToggleComputer();

  //! A hotkey of S fires: lock the cursor to its computer, or unlock it.
  void postLockToComputer(bool lock);

  //! A hotkey event reaches the server with \p info as its data.  \p info is
  //! not owned by the event and lives as long as this call.
  void postHotkey(EventTypes type, void *info);

  //! The screen saver of S starts or ends.
  void postScreensaver(bool activated);

  //! Does nothing once the server dropped the client.
  template <typename... Args> int sendUpstream(Peer peer, const char *fmt, const Args &...args)
  {
    if (!isConnected(peer)) {
      return 0;
    }
    ProtocolUtil::writef(&clientStream(peer), fmt, args...);
    return deliverUpstream(peer);
  }

  //! Moves the clock forward; the timers fire on the next round.
  void advanceTime(double seconds);

  //! \p peer closes its end of the connection. The server drops the client
  //! while this returns, unless the client is already gone.
  void disconnectPeer(Peer peer);

  //! \p peer connects again under its name, as after a restart. The layout
  //! must know the name. What it got is left unread.
  void reconnectPeer(Peer peer);

  //! The layout of Layout::Default loses \p peer, so the server tells it to
  //! close and forgets it while this returns. The proxy lives on until the
  //! peer disconnects or the close timeout of the server fires.
  void dropPeerFromLayout(Peer peer);

  //! The layout of Layout::Default again, with every computer and link.
  void restoreLayout();
  //@}

  //! @name reading
  //@{
  //! Takes the next message \p peer received, body included. False when
  //! there is none, when its code is unknown to the fixture or when it is
  //! incomplete; the code is consumed in the last two cases.
  bool takeMessage(Peer peer, ReceivedMessage &message);

  //! Drops every byte \p peer has not read yet.
  void discardMessages(Peer peer);

  //! \p peer sends raw bytes, a whole message or more, as it writes them.
  int sendUpstreamBytes(Peer peer, const std::string &bytes);
  //! Takes everything the server sent \p peer and the test has not read.
  std::string takeWritten(Peer peer);

  //! True when the server sent \p peer something the test has not taken.
  bool hasUnread(Peer peer) const;

  //! The server sends every client its options again, on a layout with the
  //! same computers and no links.
  void resendOptions();

  //! Name of the computer the server last switched to: S until it switches.
  std::string activeComputer() const;
  //! Number of times the server switched computers.
  int switchCount() const;

  LocalMode primaryMode() const;
  const std::vector<FakeInput> &primaryInput() const;
  void clearPrimaryInput();
  //@}

private:
  class FixtureEventQueue;
  struct Secondary;

  void addSecondary(Peer peer, const std::string &name, int32_t width, int32_t height);
  //! Changes the layout to the computers \p withA and \p withB, linked as in
  //! Layout::Default.
  void setLayout(bool withA, bool withB);
  int deliverUpstream(Peer peer);
  FakeStream &clientStream(Peer peer) const;
  Secondary &peerAt(Peer peer) const;
  void onProxyDropped(void *target);
  void countSwitch(const Event &event);

  std::unique_ptr<FixtureEventQueue> m_events;
  deskflow::server::Config m_config;
  FakePlatformComputer *m_primaryPlatform = nullptr;
  std::unique_ptr<Computer> m_computer;
  std::unique_ptr<PrimaryClient> m_primaryClient;
  std::unique_ptr<Server> m_server;
  std::unique_ptr<Secondary[]> m_peers;
  std::string m_activeComputer = kPrimaryName;
  int m_peerMinorVersion = 9;
  int m_switchCount = 0;
  //! Streams of replaced peers whose proxy the server has not deleted yet
  std::vector<std::unique_ptr<FakeStream>> m_retired;
};

} // namespace deskflow::test
