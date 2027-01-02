/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "ClientTestFakes.h"
#include "FileTransferManagerFixture.h"

#include "../shared/ClipboardPasteWire.h"

#include "arch/Arch.h"
#include "base/Event.h"
#include "base/Log.h"
#include "client/Client.h"
#include "client/ServerProxy1_12.h"
#include "deskflow/Computer.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"

#include <QTemporaryDir>
#include <QTest>

#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <new>
#include <string>

using deskflow::test::Body;
using deskflow::test::FakeEventQueue;
using deskflow::test::offerOf;
using deskflow::test::StubSocketFactory;
using deskflow::test::TestAppUtil;
using deskflow::filetransfer::FileCancelMsg;
using deskflow::filetransfer::FileChunkMsg;
using deskflow::filetransfer::FileOfferMsg;
using namespace deskflow::clipboardpaste;
namespace paste = deskflow::test::paste;
namespace payload = ::deskflow::ipc;

//! Whether this build has a safe way to open a copied file, probed on a real
//! one; nothing is read from the platform macro, so a build that gains an
//! opener runs the cases without a change here.
bool opensPasteFiles()
{
  const bool wasOn = isEnabled();
  setEnabled(true);
  QTemporaryDir dir;
  bool opens = false;
  QFile file(dir.filePath("probe.txt"));
  if (file.open(QIODevice::WriteOnly)) {
    file.write("abc");
    file.close();
    PasteRefTable table;
    PasteSource source{table};
    const auto copied = source.onCopy({{dir.filePath("probe.txt").toStdString(), "probe.txt"}});
    if (!copied.reference.empty()) {
      const auto ref = decodeFileRef(copied.reference);
      opens = source.resolveAndOpen(ref.token, 0, Requester::fromConnection(1)).status == PasteRequestStatus::Available;
    }
  }
  setEnabled(wasOn);
  return opens;
}

//! Skips the cases where the peer asks for a copy of this computer: on a
//! platform without a safe opener every request is refused as unreadable.
#define REQUIRE_OPENER \
  if (!opensPasteFiles()) { \
    QSKIP("this platform refuses every paste file: it has no safe opener yet"); \
  }

//! The paste wired into the client and its manager, over fake streams and platforms
class ClipboardPasteWiringTests : public QObject
{
  Q_OBJECT

  //! V, the paste key of the applications
  static constexpr KeyID kPasteKeyV = 0x0076;

  //! The file list of a platform, as the test sets it
  class FakeCopiedFiles : public deskflow::clipboardpaste::CopiedFileList
  {
  public:
    bool isSupported() const override
    {
      return supported;
    }
    std::vector<PasteSourceFile> read() override
    {
      ++reads;
      return files;
    }
    bool supported = true;
    int reads = 0;
    std::vector<PasteSourceFile> files;
  };

  //! Where the manager puts the paste messages of a connection
  class FakePasteWire : public deskflow::client::FilePasteWire
  {
  public:
    void sendRequest(const Request &msg) override
    {
      requests.push_back(msg);
    }
    void sendRefusal(const Refusal &msg) override
    {
      refusals.push_back(msg);
    }
    std::vector<Request> requests;
    std::vector<Refusal> refusals;
  };

  //! A manager that stands where another went away, in the very same storage;
  //! it counts the refusals of a server that reach it there
  class StandInManager final : public deskflow::client::FileTransferManager
  {
  public:
    using FileTransferManager::FileTransferManager;

    void pasteInvalid(const PasteInvalidMsg &) override
    {
      ++refusals;
    }
    int refusals = 0;
  };

  //! A proxy of 1.11 that is told of the handshake in the way of the product,
  //! without the stream: it reads the answer of the server to the hello as
  //! the parser of the proxy would
  class HandshakeSpy final : public ServerProxy1_11
  {
  public:
    using ServerProxy1_11::ServerProxy1_11;

    void completeHandshake()
    {
      uint8_t code[4];
      memcpy(code, kMsgDSetOptions, 4);
      parseHandshakeMessage(code);
    }
  };

  //! A manager bound to a server of 1.10, with a paste wire behind it
  struct PasteRig : deskflow::test::ManagerRig
  {
    PasteRig()
    {
      QFile file(entryPath());
      // the fixture file is the copy the requests of the server ask for
      if (!file.open(QIODevice::WriteOnly)) {
        QFAIL("could not write the file of the paste fixture");
      }
      file.write(deskflow::test::Body.data(), static_cast<qint64>(deskflow::test::Body.size()));
      ownedWire = std::make_unique<FakePasteWire>();
      wire = ownedWire.get();
      manager.setPasteClipboardReader([this] { return refBytes; });
      manager.setPasteClock([this] { return nowMs; });
    }

    //! tick moves the clock of the paste by \p ms and lets the owner tick
    void tick(uint64_t ms)
    {
      nowMs += ms;
      manager.tick();
    }

    uint64_t nowMs = 100000;

    QString entryPath() const
    {
      return dir.filePath("a.bin");
    }
    PasteSourceFile entry() const
    {
      return {entryPath().toStdString(), "a.bin"};
    }
    //! connectAs binds the proxy, with the paste wire of the connection
    void connectAs()
    {
      connect();
      manager.setPasteWire(std::make_unique<BorrowedWire>(*wire));
    }
    //! pasteOn pushes the settings of a computer that lets a paste fetch files
    void pasteOn(bool askFirst)
    {
      auto settings = deskflow::test::enabledSettings();
      settings.pasteEnabled = true;
      settings.askBeforeReceive = askFirst;
      manager.applySettings(settings);
      states.clear();
      asks.clear();
    }
    void pasteOff()
    {
      auto settings = deskflow::test::enabledSettings();
      settings.pasteEnabled = false;
      manager.applySettings(settings);
    }
    //! copy registers \p name as copied here and answers its reference
    FileRef copy(const std::string &name = "a.bin")
    {
      const auto path = dir.filePath(QString::fromStdString(name)).toStdString();
      const auto copied = manager.pasteSource().onCopy({{path, name}});
      return decodeFileRef(copied.reference);
    }
    //! paste presses the paste key with the reference of \p ref on the clipboard
    uint32_t paste(const FileRef &ref)
    {
      refBytes = encodeFileRef(ref);
      const size_t before = wire->requests.size();
      manager.pasteKeyDown(kPasteKeyV, KeyModifierControl);
      manager.pasteKeyUp(kPasteKeyV);
      return wire->requests.size() == before ? 0 : wire->requests.back().transferId;
    }
    //! ask sends the request of a paste of the copy as a server would
    uint32_t ask(const FileRef &ref, uint32_t index = 0)
    {
      return askAs(77, ref, index);
    }
    //! askAs sends the request of a paste; 0 when it was refused
    uint32_t askAs(uint32_t id, const FileRef &ref, uint32_t index)
    {
      const size_t before = wire->refusals.size();
      manager.onPasteRequest(PasteRequestMsg{id, index, tokenWords(ref.token)});
      return before == wire->refusals.size() ? id : 0;
    }
    bool wasRefused(PasteRefusal reason) const
    {
      return wire->refusals.size() == 1 && wire->refusals.back().reason == reason;
    }

    //! received is how many messages went to the server since the last take
    size_t received()
    {
      return deskflow::test::ManagerRig::proxy.count();
    }

    QTemporaryDir dir;
    std::unique_ptr<FakePasteWire> ownedWire;
    FakePasteWire *wire = nullptr;
    std::string refBytes;

  private:
    //! The wire the manager is given: it borrows \p wire, which outlives it,
    //! as bind() drops whatever wire it finds
    class BorrowedWire : public deskflow::client::FilePasteWire
    {
    public:
      explicit BorrowedWire(FakePasteWire &target) : m_target(target)
      {
      }
      void sendRequest(const Request &msg) override
      {
        m_target.requests.push_back(msg);
      }
      void sendRefusal(const Refusal &msg) override
      {
        m_target.refusals.push_back(msg);
      }

    private:
      FakePasteWire &m_target;
    };
  };

  //! A queue that keeps what was posted until the test hands it over.
  class ChunkQueue : public FakeEventQueue
  {
  public:
    void addEvent(Event &&event) override
    {
      m_pending.emplace_back(std::move(event));
    }
    void deliver(EventTypes type)
    {
      for (auto it = m_pending.begin(); it != m_pending.end();) {
        if (it->getType() == type) {
          Event event = std::move(*it);
          it = m_pending.erase(it);
          dispatchEvent(event);
          Event::deleteData(event);
        } else {
          ++it;
        }
      }
    }

  private:
    std::deque<Event> m_pending;
  };

  //! A platform whose clipboard is set by the test and counts its grabs.
  class ClipboardPlatform : public deskflow::test::FakePlatform
  {
  public:
    using deskflow::test::FakePlatform::FakePlatform;

    bool getClipboard(ClipboardID, IClipboard *clipboard) const override
    {
      ++clipboardReads;
      return IClipboard::copy(clipboard, &m_owned);
    }
    bool setClipboard(ClipboardID, const IClipboard *clipboard) override
    {
      if (clipboard == nullptr) {
        ++grabs;
        return true;
      }
      return IClipboard::copy(&m_lastSet, clipboard);
    }

    mutable Clipboard m_owned;
    mutable Clipboard m_lastSet;
    mutable int grabs = 0;
    mutable int clipboardReads = 0;
  };

  //! A client over a fake stream that negotiated 1.\p minor, with the file
  //! list of its platform and a paste source of its own
  struct Harness
  {
    explicit Harness(int minor)
        : platform(new ClipboardPlatform(&events)), // ~Computer deletes the platform
          computer(platform, &events),
          factory(new StubSocketFactory()), // ~Client deletes the factory
          client(&events, "stub", NetworkAddress(), factory, &computer)
    {
      client.m_stream = stream;
      QVERIFY(client.setupComputer(static_cast<int16_t>(minor)));
      QVERIFY(client.m_server != nullptr);
      for (ClipboardID id = 0; id < kClipboardEnd; ++id) {
        client.m_timeClipboard[id] = 0;
        client.m_sentClipboard[id] = false;
        client.m_ownClipboard[id] = false;
      }
      stream->push(std::string(kMsgDSetOptions, 4) + deskflow::test::toolMessage("%4i", 0));
      QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget())));
      stream->takeWritten();
      client.setCopiedFileListFactory([this] {
        auto list = std::make_unique<FakeCopiedFiles>();
        files = list.get();
        return std::unique_ptr<CopiedFileList>(std::move(list));
      });
      client.setPasteSource(&source);
    }

    //! Feeds \p bytes as one arrival and answers whether it was taken.
    bool feed(const std::string &bytes)
    {
      stream->push(bytes);
      return events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget()));
    }

    //! Feeds \p bytes and the grab of a clipboard behind it, as one arrival.
    bool feedWithGrab(const std::string &bytes)
    {
      return feed(bytes + deskflow::test::toolMessage(kMsgCClipboard, static_cast<uint32_t>(kClipboardClipboard), 0u));
    }

    //! Puts \p text on the platform clipboard and makes the client send it.
    std::unique_ptr<Clipboard> sendText(const std::string &text, IClipboard::Time time)
    {
      platform->m_owned.unmarshall(paste::marshalled(text, ""), time);
      client.sendClipboard(kClipboardClipboard);
      events.deliver(EventTypes::ClipboardSending);
      lastWritten = paste::bytes(stream->takeWritten());
      return paste::receivedClipboard(lastWritten);
    }

    ChunkQueue events;
    deskflow::test::FakeStream *stream = new deskflow::test::FakeStream;
    ClipboardPlatform *platform;
    deskflow::Computer computer;
    StubSocketFactory *factory;
    Client client;
    std::string lastWritten;
    PasteRefTable table;
    PasteSource source{table};
    FakeCopiedFiles *files = nullptr;
  };

  //! A paste receiver over the proxy of \p client, wired to its keys; \p readRef
  //! is how the paste reads the reference of the clipboard
  struct KeyRig
  {
    explicit KeyRig(Harness &h, std::function<std::string()> readRef)
        : waiter(
              [](const std::string &) { return nextId++; },
              [&h](const std::string &, const PasteRequestMsg &msg) {
                auto *proxy = dynamic_cast<ServerProxy1_12 *>(h.client.m_server);
                if (proxy != nullptr) {
                  proxy->sendPasteRequest(msg);
                }
              }
          ),
          receiver(
              waiter, std::move(readRef), [] { return std::string(deskflow::client::kPasteConnection); },
              [this] { return localSource; }
          )
    {
      receiver.setResultReport([](const PasteResult &) {});
      // what the manager does with a key: the paste key, or other input
      const auto down = [this](KeyID keyId, KeyModifierMask mask) {
        if (receiver.noteKeyDown(keyId, mask)) {
          return true;
        }
        return !PasteReceiver::isPasteKey(keyId, mask) && receiver.noteOtherInput();
      };
      const auto up = [this](KeyID keyId) { receiver.noteKeyUp(keyId); };
      h.client.setPasteKeys({down, up});
    }

    static uint32_t nextId;
    PasteWaiter waiter;
    PasteReceiver receiver;
    bool localSource = false;
  };

  //! Whether the stream holds a paste message anywhere.
  static bool holdsPasteMessage(const std::string &bytes)
  {
    return bytes.find(kMsgFPasteRequest, 0, 4) != std::string::npos ||
           bytes.find(kMsgFPasteInvalid, 0, 4) != std::string::npos;
  }

  //! \p msg as the wire carries it.
  static std::string encoded(const PasteRequestMsg &msg)
  {
    deskflow::test::KeepStream stream;
    encode(stream, msg);
    return stream.takeWritten();
  }

private Q_SLOTS:
  void initTestCase();
  void cleanup();

  // the source: a copy here
  void copy_onAn11Connection_sendsNoReferenceAndReadsNoFileList();
  void copy_onA12Connection_sendsAReferenceWithoutThePath();
  void copy_ofTextAfterAFileCopy_dropsTheReference();
  void copy_sentAgainOnLeave_keepsItsToken();
  void disconnect_unbindsTheClient_whichEndsTheCopy();
  void unbind_afterACopy_makesTheReferenceExpired();

  // the source: a request of the server
  void request_forTheCopy_offersUnderItsNumber();
  void request_withAnUnknownToken_indexOrTwice_isRefusedWithItsReason();
  void request_forATooLargeFile_orWhileBusy_isRefusedAsTheEndpointSays();
  void request_whileOffOrWithoutA12Wire_isAnsweredNothing();

  // the receiver: a paste here
  void pasteKey_asksForTheFirstFile_andItsOfferIsTakenUnasked();
  void pasteKey_otherOffersStillAsk();
  void paste_withoutAnAnswer_failsAfterFiveSecondsAndNothingElseTimesOut();
  void paste_refusedByTheServer_endsAtOnce();
  void paste_withAnotherKey_endsAndALaterOfferAsks();
  void paste_switchedOffWhileWaiting_endsAndAsksNoMore();
  void paste_switchedOffWhileReceiving_cancelsTheTransfer();
  void pasteKey_onTheSourceComputer_asksForNothing();
  void pasteKey_elsewhere_asksTheServer_andLeavesTheClipboardAlone();
  // the receiver: a reference that arrived over the wire
  void pasteKey_afterAReceivedReference_asksForTheServer();
  void pasteKey_afterTheReferenceIsReplaced_asksForNothing();
  void pasteKey_afterTheGrabDropsIt_orSwitchOff_asksForNothing();
  void pasteKey_belowA12Connection_noReferenceArrives();
  void disconnect_dropsTheReceivedReference();
  void localFileRef_withNoReferenceInHand_doesNotReadThePlatformClipboard();

  // the numbers of the paste on the wire
  void pasteKey_afterAnOrdinaryOfferOfTheServer_asksAboveIt();
  void request_answeredWithAnOffer_theNextUploadNumbersAboveIt();
  void pasteKey_onAFreshConnection_asksAboveTheServerBand();
  void pasteKey_whenNoNumberIsLeft_endsUnanswered_andAsksNothing();
  void request_fromTheServer_isParsedToItsEnd_whateverTheSwitch();
  void manager_goneWhileItsProxyLives_isNotReachedAnyMore();
  void manager_reboundWhileTheOldProxyLives_isNotAnsweredThroughTheOldOne();
  void binding_endedAfterItsProxyIsGone_writesNothingWhereTheProxyWas();

private:
  Arch m_arch;
  Log m_log;
};

uint32_t ClipboardPasteWiringTests::KeyRig::nextId = 500;

void ClipboardPasteWiringTests::initTestCase()
{
  m_arch.init();
  // the client reads its settings on construction: the application utilities
  // have to be there first
  static TestAppUtil util;
  (void)util;
}

void ClipboardPasteWiringTests::cleanup()
{
  setEnabled(false);
}


void ClipboardPasteWiringTests::copy_onAn11Connection_sendsNoReferenceAndReadsNoFileList()
{
  Harness h(11);
  setEnabled(true);
  h.files->files = {{"/nowhere/a.bin", "a.bin"}};
  const auto sent = h.sendText("hello", 3);
  QVERIFY(sent != nullptr);
  sent->open(0);
  QVERIFY(!sent->has(IClipboard::Format::FileRef));
  QCOMPARE(sent->get(IClipboard::Format::Text), std::string("hello"));
  sent->close();
  QCOMPARE(h.files->reads, 0);
  QVERIFY(!holdsPasteMessage(h.lastWritten));
}

void ClipboardPasteWiringTests::copy_onA12Connection_sendsAReferenceWithoutThePath()
{
  Harness h(12);
  QTemporaryDir dir;
  QFile file(dir.filePath("a.bin"));
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write(Body.data(), static_cast<qint64>(Body.size()));
  file.close();
  setEnabled(true);
  h.files->files = {{(dir.filePath("a.bin")).toStdString(), "a.bin"}};
  const auto sent = h.sendText("hello", 3);
  QVERIFY(sent != nullptr);
  sent->open(0);
  QVERIFY(sent->has(IClipboard::Format::FileRef));
  const FileRef ref = decodeFileRef(sent->get(IClipboard::Format::FileRef));
  QCOMPARE(ref.entries.size(), size_t{1});
  QCOMPARE(ref.entries.front().name, std::string("a.bin"));
  QCOMPARE(ref.entries.front().size, uint64_t{Body.size()});
  // the folder of the file is nowhere on the wire
  QVERIFY(h.lastWritten.find(dir.path().toStdString()) == std::string::npos);
  QVERIFY(!holdsPasteMessage(h.lastWritten));
}

void ClipboardPasteWiringTests::copy_ofTextAfterAFileCopy_dropsTheReference()
{
  Harness h(12);
  QTemporaryDir dir;
  QFile file(dir.filePath("a.bin"));
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write(Body.data(), static_cast<qint64>(Body.size()));
  file.close();
  setEnabled(true);
  h.files->files = {{(dir.filePath("a.bin")).toStdString(), "a.bin"}};
  const auto first = h.sendText("hello", 3);
  first->open(0);
  QVERIFY(first->has(IClipboard::Format::FileRef));
  const auto token = tokenWords(decodeFileRef(first->get(IClipboard::Format::FileRef)).token);
  first->close();

  // text was copied: the clipboard of the platform holds nothing of the file
  h.files->files.clear();
  const auto second = h.sendText("just text", 4);
  second->open(0);
  QVERIFY(!second->has(IClipboard::Format::FileRef));
  second->close();
  // and the copy before is over
  const auto held = h.source.resolveAndOpen(tokenFromWords(token), 0, Requester::fromConnection(1));
  QCOMPARE(held.status, PasteRequestStatus::Expired);
}

void ClipboardPasteWiringTests::copy_sentAgainOnLeave_keepsItsToken()
{
  REQUIRE_OPENER
  Harness h(12);
  QTemporaryDir dir;
  QFile file(dir.filePath("a.bin"));
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write(Body.data(), static_cast<qint64>(Body.size()));
  file.close();
  setEnabled(true);
  h.files->files = {{(dir.filePath("a.bin")).toStdString(), "a.bin"}};
  h.client.m_ownClipboard[kClipboardClipboard] = true; // what a grab of the clipboard does
  h.client.m_sentClipboard[kClipboardClipboard] = false;
  const auto first = h.sendText("hello", 3);
  first->open(0);
  QVERIFY(first->has(IClipboard::Format::FileRef));
  const auto token = decodeFileRef(first->get(IClipboard::Format::FileRef)).token;
  first->close();
  QCOMPARE(h.files->reads, 1);

  // leaving again sends the same clipboard: the file list is not read again,
  // and the token of the copy is the one it was
  h.stream->takeWritten();
  h.client.m_sentClipboard[kClipboardClipboard] = false;
  h.client.leave();
  h.events.deliver(EventTypes::ClipboardSending);
  QCOMPARE(h.files->reads, 1);
  const std::string again = paste::bytes(h.stream->takeWritten());
  if (!again.empty()) {
    const auto resent = paste::receivedClipboard(again);
    resent->open(0);
    QVERIFY(resent->has(IClipboard::Format::FileRef));
    QCOMPARE(decodeFileRef(resent->get(IClipboard::Format::FileRef)).token, token);
  }
  const auto held = h.source.resolveAndOpen(token, 0, Requester::fromConnection(1));
  QCOMPARE(held.status, PasteRequestStatus::Available);
}

void ClipboardPasteWiringTests::disconnect_unbindsTheClient_whichEndsTheCopy()
{
  Harness h(12);
  bool unbound = false;
  h.client.setProxyBinding([&unbound](ServerProxy *proxy) {
    if (proxy == nullptr) {
      unbound = true;
    }
  });
  h.client.handleDisconnected();
  QVERIFY(unbound);
  QVERIFY(h.client.m_server == nullptr);
}

void ClipboardPasteWiringTests::unbind_afterACopy_makesTheReferenceExpired()
{
  PasteRig rig;
  rig.connectAs();
  setEnabled(true);
  const FileRef ref = rig.copy();
  // the connection went down and came back
  rig.manager.unbind();
  rig.connectAs();
  rig.pasteOn(false);
  QCOMPARE(rig.askAs(5, ref, 0), 0u);
  QCOMPARE(rig.wire->refusals.size(), size_t{1});
  QVERIFY(rig.wasRefused(PasteRefusal::Expired));
  QCOMPARE(rig.received(), size_t{0});
}

void ClipboardPasteWiringTests::request_forTheCopy_offersUnderItsNumber()
{
  REQUIRE_OPENER
  PasteRig rig;
  rig.connectAs();
  rig.pasteOn(false);
  const FileRef ref = rig.copy();
  QVERIFY(rig.ask(ref) == 77);
  QCOMPARE(rig.received(), size_t{1});
  QCOMPARE(rig.proxy.at<FileOfferMsg>(0).transferId, 77u);
  QCOMPARE(rig.proxy.at<FileOfferMsg>(0).fileName, std::string("a.bin"));
  QCOMPARE(rig.wire->refusals.size(), size_t{0});
  // nothing is told to the GUI until the transfer moves, as with any send
  QCOMPARE(rig.states.size(), size_t{0});
}

void ClipboardPasteWiringTests::request_withAnUnknownToken_indexOrTwice_isRefusedWithItsReason()
{
  REQUIRE_OPENER
  PasteRig rig;
  rig.connectAs();
  rig.pasteOn(false);
  const FileRef ref = rig.copy();
  auto other = ref;
  other.token[0] ^= 0xff;
  rig.askAs(1, other, 0);
  QVERIFY(rig.wasRefused(PasteRefusal::Expired));
  rig.wire->refusals.clear();
  rig.askAs(2, ref, 5);
  QVERIFY(rig.wasRefused(PasteRefusal::Expired));
  rig.wire->refusals.clear();
  rig.ask(ref);
  rig.wire->refusals.clear();
  // the token was spent by the first request, whatever became of the transfer
  rig.askAs(3, ref, 0);
  QVERIFY(rig.wasRefused(PasteRefusal::Used));
  QCOMPARE(rig.received(), size_t{1});
}

void ClipboardPasteWiringTests::request_forATooLargeFile_orWhileBusy_isRefusedAsTheEndpointSays()
{
  REQUIRE_OPENER
  PasteRig rig;
  rig.connectAs();
  rig.pasteOn(false);
  auto settings = deskflow::test::enabledSettings();
  settings.enabled = true;
  settings.pasteEnabled = true;
  settings.maxSizeMb = 1;
  rig.manager.applySettings(settings);
  const std::string big(2u * 1024u * 1024u, 'b');
  QFile file(rig.dir.filePath("big.bin"));
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write(big.data(), static_cast<qint64>(big.size()));
  file.close();
  const FileRef tooLarge = rig.copy("big.bin");
  rig.askAs(8, tooLarge, 0);
  QVERIFY(rig.wasRefused(PasteRefusal::TooLarge));

  rig.wire->refusals.clear();
  // a send of the GUI runs: the same direction is busy
  rig.manager.sendFile("C:/tmp/long.bin");
  rig.askAs(9, rig.copy(), 0);
  QVERIFY(rig.wasRefused(PasteRefusal::Busy));
}

void ClipboardPasteWiringTests::request_whileOffOrWithoutA12Wire_isAnsweredNothing()
{
  // a connection of 1.10 has no wire for the paste: the request is dropped
  PasteRig low;
  low.connect();
  setEnabled(true);
  const FileRef ref = low.copy();
  low.manager.onPasteRequest(PasteRequestMsg{6, 0, tokenWords(ref.token)});
  QCOMPARE(low.received(), size_t{0});

  // the switch is off: nothing is offered and nothing refused
  PasteRig off;
  off.connectAs();
  off.pasteOn(false);
  off.pasteOff();
  off.manager.onPasteRequest(PasteRequestMsg{6, 0, tokenWords(ref.token)});
  QCOMPARE(off.wire->refusals.size(), size_t{0});
  QCOMPARE(off.received(), size_t{0});
}

void ClipboardPasteWiringTests::pasteKey_asksForTheFirstFile_andItsOfferIsTakenUnasked()
{
  PasteRig rig;
  rig.connectAs();
  rig.askKnowingServer();
  rig.pasteOn(true);
  const FileRef ref = rig.copy();
  const uint32_t id = rig.paste(ref);
  QVERIFY(id != 0);
  // the request numbers above the offers of the server, as any paste here does
  QVERIFY(id > 0x80000000u);
  QCOMPARE(rig.wire->requests.back().index, 0u);
  QVERIFY(rig.wire->requests.back().token == tokenWords(ref.token));
  QCOMPARE(rig.asks.size(), size_t{0});

  // the offer of that very transfer is taken without a question
  rig.proxy.arrive(offerOf(id, Body.size(), "a.bin"));
  QCOMPARE(rig.asks.size(), size_t{0});
  // taken by the endpoint, which answers the offer; the GUI hears of it with
  // the first chunk, as with any receive
  QCOMPARE(rig.received(), size_t{1});
  QVERIFY(rig.proxy.codes().find("FTAR") != std::string::npos);
}

void ClipboardPasteWiringTests::pasteKey_otherOffersStillAsk()
{
  PasteRig rig;
  rig.connectAs();
  rig.askKnowingServer();
  rig.pasteOn(true);
  const FileRef ref = rig.copy();
  const uint32_t id = rig.paste(ref);

  // another number: an ordinary offer, questioned as always
  rig.proxy.arrive(offerOf(id + 1, Body.size(), "a.bin"));
  QCOMPARE(rig.asks.size(), size_t{1});
  // the same file but another number, as one number is held by one request
  rig.proxy.arrive(offerOf(id + 2, Body.size(), "a.bin"));
  QCOMPARE(rig.asks.size(), size_t{2});
}

void ClipboardPasteWiringTests::paste_withoutAnAnswer_failsAfterFiveSecondsAndNothingElseTimesOut()
{
  PasteRig rig;
  rig.connectAs();
  rig.pasteOn(false);
  const uint32_t id = rig.paste(rig.copy());
  QVERIFY(id != 0);
  QCOMPARE(rig.states.size(), size_t{0});
  // four seconds and 999 ms: not yet, whatever the rate of the owner's ticks
  for (int i = 0; i < 4; ++i) {
    rig.tick(1249);
    QCOMPARE(rig.states.size(), size_t{0});
  }
  rig.tick(3);
  QCOMPARE(rig.states.size(), size_t{0});
  rig.tick(2);
  QCOMPARE(rig.states.size(), size_t{1});
  QCOMPARE(rig.lastState(), payload::TransferStates::Failed);
  QCOMPARE(rig.lastError(), QStringLiteral("paste-no-answer"));
  QCOMPARE(rig.states.back().name, QStringLiteral("a.bin"));
  // nothing was received, so no transfer of the chunks was ever filed
  QCOMPARE(rig.received(), size_t{0});
}

void ClipboardPasteWiringTests::paste_refusedByTheServer_endsAtOnce()
{
  const struct
  {
    PasteRefusal refusal;
    QString error;
  } rows[] = {
      {PasteRefusal::Expired, QStringLiteral("paste-expired")},
      {PasteRefusal::Used, QStringLiteral("paste-used")},
      {PasteRefusal::SourceOff, QStringLiteral("paste-source-off")}
  };
  for (const auto &row : rows) {
    PasteRig rig;
    rig.connectAs();
    rig.pasteOn(false);
    const uint32_t id = rig.paste(rig.copy());
    QVERIFY(id != 0);
    rig.manager.pasteInvalid(PasteInvalidMsg{id, row.refusal});
    QCOMPARE(rig.states.size(), size_t{1});
    QCOMPARE(rig.lastState(), payload::TransferStates::Failed);
    QCOMPARE(rig.lastError(), row.error);
    // it ended with the refusal: no clock runs on
    rig.manager.tick();
    rig.manager.tick();
    rig.manager.tick();
    rig.manager.tick();
    rig.manager.tick();
    rig.manager.tick();
    QCOMPARE(rig.states.size(), size_t{1});
  }
}

void ClipboardPasteWiringTests::paste_withAnotherKey_endsAndALaterOfferAsks()
{
  PasteRig rig;
  rig.connectAs();
  rig.askKnowingServer();
  rig.pasteOn(true);
  const uint32_t id = rig.paste(rig.copy());
  QVERIFY(id != 0);

  // the user pressed another key while the paste waited
  const KeyID otherKey = 0x0061; // A
  QVERIFY(rig.manager.pasteKeyDown(otherKey, 0));
  rig.manager.pasteKeyUp(otherKey);
  QCOMPARE(rig.states.size(), size_t{1});
  QCOMPARE(rig.lastError(), QStringLiteral("paste-aborted"));
  // the offer that comes anyway is an ordinary one again
  rig.proxy.arrive(offerOf(id, Body.size(), "a.bin"));
  QCOMPARE(rig.asks.size(), size_t{1});
}

void ClipboardPasteWiringTests::paste_switchedOffWhileWaiting_endsAndAsksNoMore()
{
  PasteRig rig;
  rig.connectAs();
  rig.pasteOn(false);
  const FileRef ref = rig.copy();
  const uint32_t id = rig.paste(ref);
  QVERIFY(id != 0);
  rig.pasteOff();
  QCOMPARE(rig.states.size(), size_t{1});
  QCOMPARE(rig.lastError(), QStringLiteral("paste-aborted"));
  // no request goes out for a paste under the switch that is off
  QCOMPARE(rig.paste(ref), 0u);
  QCOMPARE(rig.wire->requests.size(), size_t{1});
  QCOMPARE(rig.wire->refusals.size(), size_t{0});
}

void ClipboardPasteWiringTests::paste_switchedOffWhileReceiving_cancelsTheTransfer()
{
  PasteRig rig;
  rig.connectAs();
  rig.pasteOn(false);
  const uint32_t id = rig.paste(rig.copy());
  QVERIFY(id != 0);
  rig.proxy.arrive(offerOf(id, Body.size(), "a.bin"));
  rig.proxy.arrive(FileChunkMsg{id, 0, "abc"});
  rig.pasteOff();
  bool cancelled = false;
  for (const auto &state : rig.states) {
    cancelled = cancelled || state.state == payload::TransferStates::Cancelled;
  }
  QVERIFY(cancelled);
  for (const auto &state : rig.states) {
    QVERIFY(state.state != payload::TransferStates::Received);
  }
}

void ClipboardPasteWiringTests::pasteKey_onTheSourceComputer_asksForNothing()
{
  Harness h(12);
  setEnabled(true);
  // the reference of the server is on the clipboard of this computer
  h.platform->m_owned.unmarshall(paste::marshalled("", paste::sampleBody()), 3);
  KeyRig keys(h, [bytes = paste::sampleBody()] { return bytes; });
  keys.localSource = true;
  h.client.keyDown(kPasteKeyV, KeyModifierControl, 0, "");
  h.client.keyUp(kPasteKeyV, KeyModifierControl, 0);
  QVERIFY(!holdsPasteMessage(paste::bytes(h.stream->takeWritten())));

  // not this computer's copy: the paste asks the server for its first file
  keys.localSource = false;
  h.client.keyDown(kPasteKeyV, KeyModifierControl, 0, "");
  h.client.keyUp(kPasteKeyV, KeyModifierControl, 0);
  const std::string written = paste::bytes(h.stream->takeWritten());
  QVERIFY(holdsPasteMessage(written));
  // the repeat of another key ends the paste that waits; the repeat of the
  // paste key itself does not
  keys.receiver.transferEnded(KeyRig::nextId - 1, TransferEnd::Cancelled);
  const KeyID otherKey = 0x0061; // A
  h.client.keyRepeat(otherKey, 0, 1, 0, "");
  keys.receiver.tick(2000);
  QVERIFY(!keys.receiver.isWaiting());
  h.client.keyDown(kPasteKeyV, KeyModifierControl, 0, "");
  h.client.keyUp(kPasteKeyV, KeyModifierControl, 0);
  h.stream->takeWritten();
  QVERIFY(keys.receiver.isWaiting());
  h.client.keyRepeat(kPasteKeyV, KeyModifierControl, 1, 0, "");
  keys.receiver.tick(3000);
  QVERIFY(keys.receiver.isWaiting());
  // the landing of the file changes nothing about the clipboard: no grab, no
  // clipboard message, and the server still owns it
  const int grabs = h.platform->grabs;
  keys.receiver.transferEnded(KeyRig::nextId - 1, TransferEnd::Success);
  keys.receiver.tick(1000);
  QCOMPARE(h.platform->grabs, grabs);
  QVERIFY(!h.client.ownsClipboard(kClipboardClipboard));
  QVERIFY(paste::bytes(h.stream->takeWritten()).empty());
}

void ClipboardPasteWiringTests::pasteKey_elsewhere_asksTheServer_andLeavesTheClipboardAlone()
{
  // the key is seen through the client: an unbound paste starts nothing
  Harness h(12);
  setEnabled(true);
  h.client.keyDown(kPasteKeyV, KeyModifierControl, 0, "");
  h.client.keyUp(kPasteKeyV, KeyModifierControl, 0);
  QVERIFY(!holdsPasteMessage(paste::bytes(h.stream->takeWritten())));
}

void ClipboardPasteWiringTests::pasteKey_afterAReceivedReference_asksForTheServer()
{
  Harness h(12);
  setEnabled(true);
  // the host copies a file: the clipboard with its reference arrives here
  QVERIFY(h.feed(paste::clipboardWire(kClipboardClipboard, paste::marshalled("hello", paste::sampleBody()))));
  // the clipboard the client received holds the text and the reference alike
  h.platform->m_lastSet.open(0);
  QCOMPARE(h.platform->m_lastSet.get(IClipboard::Format::Text), std::string("hello"));
  QVERIFY(h.platform->m_lastSet.has(IClipboard::Format::FileRef));
  h.platform->m_lastSet.close();
  // a paste here reads the reference back and asks the server for the file
  KeyRig keys(h, [&h] { return h.client.localFileRef(kClipboardClipboard); });
  h.client.keyDown(kPasteKeyV, KeyModifierControl, 0, "");
  h.client.keyUp(kPasteKeyV, KeyModifierControl, 0);
  QVERIFY(holdsPasteMessage(paste::bytes(h.stream->takeWritten())));
}

void ClipboardPasteWiringTests::pasteKey_afterTheReferenceIsReplaced_asksForNothing()
{
  Harness h(12);
  setEnabled(true);
  QVERIFY(h.feed(paste::clipboardWire(kClipboardClipboard, paste::marshalled("", paste::sampleBody()))));
  // then the host copies plain text: the clipboard that arrives holds no
  // reference, and nothing of the file is left to ask for
  QVERIFY(h.feed(paste::clipboardWire(kClipboardClipboard, paste::marshalled("just text", ""))));
  KeyRig keys(h, [&h] { return h.client.localFileRef(kClipboardClipboard); });
  h.client.keyDown(kPasteKeyV, KeyModifierControl, 0, "");
  h.client.keyUp(kPasteKeyV, KeyModifierControl, 0);
  QVERIFY(!holdsPasteMessage(paste::bytes(h.stream->takeWritten())));
}

void ClipboardPasteWiringTests::pasteKey_afterTheGrabDropsIt_orSwitchOff_asksForNothing()
{
  Harness h(12);
  setEnabled(true);
  QVERIFY(h.feed(paste::clipboardWire(kClipboardClipboard, paste::marshalled("", paste::sampleBody()))));
  // the grab of the clipboard ends what the wire had brought
  QVERIFY(h.feed(deskflow::test::toolMessage(kMsgCClipboard, static_cast<uint32_t>(kClipboardClipboard), 0u)));
  KeyRig keys(h, [&h] { return h.client.localFileRef(kClipboardClipboard); });
  h.client.keyDown(kPasteKeyV, KeyModifierControl, 0, "");
  h.client.keyUp(kPasteKeyV, KeyModifierControl, 0);
  QVERIFY(!holdsPasteMessage(paste::bytes(h.stream->takeWritten())));

  // a reference arrives again, but the switch is off: nothing is asked
  QVERIFY(h.feed(paste::clipboardWire(kClipboardClipboard, paste::marshalled("", paste::sampleBody()))));
  setEnabled(false);
  h.client.keyDown(kPasteKeyV, KeyModifierControl, 0, "");
  h.client.keyUp(kPasteKeyV, KeyModifierControl, 0);
  QVERIFY(!holdsPasteMessage(paste::bytes(h.stream->takeWritten())));
}

void ClipboardPasteWiringTests::pasteKey_belowA12Connection_noReferenceArrives()
{
  // below 1.12 the arrival gate takes the reference off the clipboard
  Harness h(11);
  setEnabled(true);
  QVERIFY(h.feed(paste::clipboardWire(kClipboardClipboard, paste::marshalled("hello", paste::sampleBody()))));
  QVERIFY(h.client.localFileRef(kClipboardClipboard).empty());
}

void ClipboardPasteWiringTests::disconnect_dropsTheReceivedReference()
{
  Harness h(12);
  setEnabled(true);
  QVERIFY(h.feed(paste::clipboardWire(kClipboardClipboard, paste::marshalled("", paste::sampleBody()))));
  QVERIFY(!h.client.localFileRef(kClipboardClipboard).empty());
  h.client.handleDisconnected();
  QVERIFY(h.client.localFileRef(kClipboardClipboard).empty());
}

void ClipboardPasteWiringTests::localFileRef_withNoReferenceInHand_doesNotReadThePlatformClipboard()
{
  Harness h(12);
  setEnabled(true);
  // no reference of the wire is in hand, and the platform clipboard is where a
  // slow selection owner would be waited for: it must not be read at all
  QVERIFY(h.client.localFileRef(kClipboardClipboard).empty());
  QCOMPARE(h.platform->clipboardReads, 0);
}

void ClipboardPasteWiringTests::pasteKey_afterAnOrdinaryOfferOfTheServer_asksAboveIt()
{
  PasteRig rig;
  rig.connectAs();
  rig.pasteOn(false);
  setEnabled(true);
  // an ordinary file of the server arrived and was answered
  rig.proxy.arrive(offerOf(0x8000'0000u, Body.size(), "a.bin"));
  const FileRef ref = rig.copy();
  // a paste here asks above the offer it answered, not at one again
  const uint32_t id = rig.paste(ref);
  QVERIFY(id != 0);
  QVERIFY(id > 0x8000'0000u);
  QCOMPARE(rig.wire->requests.back().transferId, id);
}

void ClipboardPasteWiringTests::request_answeredWithAnOffer_theNextUploadNumbersAboveIt()
{
  REQUIRE_OPENER
  PasteRig rig;
  rig.connectAs();
  rig.pasteOn(false);
  setEnabled(true);
  const FileRef ref = rig.copy();
  // the server asks for the copy and the answer offers under its number
  QCOMPARE(rig.ask(ref), 77u);
  QCOMPARE(rig.proxy.at<FileOfferMsg>(0).transferId, 77u);
  // the transfer is over without a byte: the peer cancels it
  rig.proxy.arrive(FileCancelMsg{77u, 1});
  // the next upload numbers above the number it answered with; nothing notes
  // the answer anywhere, the lift is what startTransfer made when it offered
  rig.manager.sendFile("C:/tmp/notes.txt");
  QVERIFY(rig.proxy.at<FileOfferMsg>(1).transferId > 77u);
}

void ClipboardPasteWiringTests::pasteKey_onAFreshConnection_asksAboveTheServerBand()
{
  PasteRig rig;
  rig.connectAs();
  rig.pasteOn(false);
  setEnabled(true);
  // nothing of the server arrived yet: the first paste still asks in the band
  // of the server, above the offers it makes on the connection
  const FileRef ref = rig.copy();
  const uint32_t id = rig.paste(ref);
  QVERIFY(id != 0);
  QVERIFY(id > 0x8000'0000u);
}

void ClipboardPasteWiringTests::pasteKey_whenNoNumberIsLeft_endsUnanswered_andAsksNothing()
{
  Harness h(12);
  setEnabled(true);
  // the numbers ran out: the allocator has none to give
  int sent = 0;
  PasteWaiter waiter(
      [](const std::string &) { return 0u; }, [&sent](const std::string &, const PasteRequestMsg &) { ++sent; }
  );
  PasteReceiver receiver(
      waiter, [] { return paste::sampleBody(); }, [] { return std::string(deskflow::client::kPasteConnection); },
      [] { return false; }
  );
  bool done = false;
  PasteResult result;
  receiver.setResultReport([&done, &result](const PasteResult &r) {
    done = true;
    result = r;
  });
  h.client.setPasteKeys(
      {[&](KeyID keyId, KeyModifierMask mask) { return receiver.noteKeyDown(keyId, mask); },
       [&](KeyID keyId) { receiver.noteKeyUp(keyId); }}
  );
  h.client.keyDown(kPasteKeyV, KeyModifierControl, 0, "");
  h.client.keyUp(kPasteKeyV, KeyModifierControl, 0);
  // nothing went on the wire, and the paste ended at once, unanswered
  QCOMPARE(sent, 0);
  QVERIFY(done);
  QVERIFY(!receiver.isWaiting());
  QVERIFY(!holdsPasteMessage(paste::bytes(h.stream->takeWritten())));
}

void ClipboardPasteWiringTests::request_fromTheServer_isParsedToItsEnd_whateverTheSwitch()
{
  Harness h(12);
  auto *proxy = dynamic_cast<ServerProxy1_12 *>(h.client.m_server);
  QVERIFY(proxy != nullptr);
  int got = 0;
  const auto handler = [&got](const PasteRequestMsg &) { ++got; };
  proxy->setPasteRequestHandler(handler);
  setEnabled(true);
  const int grabs = h.platform->grabs;
  // the request, then a grab of a clipboard behind it: the grab shows that the
  // proxy found where the next message starts
  QVERIFY(h.feedWithGrab(encoded(PasteRequestMsg{9, 0, {1, 2, 3, 4}})));
  QCOMPARE(h.platform->grabs - grabs, 1);
  QCOMPARE(got, 1);

  // the switch is off: the request is read to its end and handed to nobody
  setEnabled(false);
  QVERIFY(h.feedWithGrab(encoded(PasteRequestMsg{10, 1, {5, 6, 7, 8}})));
  QCOMPARE(h.platform->grabs - grabs, 2);
  QCOMPARE(got, 1);
}

void ClipboardPasteWiringTests::manager_goneWhileItsProxyLives_isNotReachedAnyMore()
{
  using deskflow::client::FileTransferManager;
  Harness h(12);
  auto *proxy = dynamic_cast<ServerProxy1_12 *>(h.client.m_server);
  QVERIFY(proxy != nullptr);
  deskflow::test::ManagerRig rig;
  // The manager is placed by hand, so that what stands where it was is known
  // to the test: a proxy that still holds it would reach whatever is there.
  alignas(StandInManager) std::byte storage[sizeof(StandInManager)];
  auto *gone = new (storage) FileTransferManager(rig.makeDeps(), rig.makeReports());
  gone->bind(*proxy);
  auto settings = deskflow::test::enabledSettings();
  settings.pasteEnabled = true;
  gone->applySettings(settings);
  QVERIFY(proxy->pasteIsWired());
  setEnabled(true);
  // The manager goes without a word to its proxy, which stays: no unbind
  // told that the proxy is live.
  gone->~FileTransferManager();
  auto *standIn = new (storage) StandInManager(rig.makeDeps(), rig.makeReports());
  QVERIFY(h.feed(deskflow::test::toolMessage(kMsgFPasteInvalid, 5u, 2u)));
  QCOMPARE(standIn->refusals, 0);
  QVERIFY(h.feed(encoded(PasteRequestMsg{9, 0, {1, 2, 3, 4}})));
  QVERIFY(!holdsPasteMessage(paste::bytes(h.stream->takeWritten())));
  standIn->~StandInManager();
}

void ClipboardPasteWiringTests::manager_reboundWhileTheOldProxyLives_isNotAnsweredThroughTheOldOne()
{
  using deskflow::client::FileTransferManager;
  Harness old(12);
  Harness fresh(12);
  auto *oldProxy = dynamic_cast<ServerProxy1_12 *>(old.client.m_server);
  auto *freshProxy = dynamic_cast<ServerProxy1_12 *>(fresh.client.m_server);
  QVERIFY(oldProxy != nullptr);
  QVERIFY(freshProxy != nullptr);
  deskflow::test::ManagerRig rig;
  FileTransferManager manager(rig.makeDeps(), rig.makeReports());
  manager.bind(*oldProxy);
  // A second binding unbinds the first one without telling that its proxy
  // is live; that proxy is still here, with what the manager registered.
  manager.bind(*freshProxy);
  auto settings = deskflow::test::enabledSettings();
  settings.pasteEnabled = true;
  manager.applySettings(settings);
  setEnabled(true);
  QVERIFY(old.feed(encoded(PasteRequestMsg{9, 0, {1, 2, 3, 4}})));
  // A request of the connection that went is not answered on the other one
  QVERIFY(paste::bytes(fresh.stream->takeWritten()).empty());
  QVERIFY(fresh.feed(encoded(PasteRequestMsg{10, 0, {1, 2, 3, 4}})));
  QVERIFY(holdsPasteMessage(paste::bytes(fresh.stream->takeWritten())));
}

void ClipboardPasteWiringTests::binding_endedAfterItsProxyIsGone_writesNothingWhereTheProxyWas()
{
  using deskflow::client::FileTransferManager;
  Harness h(11);
  deskflow::test::ManagerRig rig;
  FileTransferManager manager(rig.makeDeps(), rig.makeReports());
  // The proxy is placed by hand: what stands where it was is known to the
  // test, and the binding is ended after the proxy went without a word.
  alignas(HandshakeSpy) std::byte storage[sizeof(HandshakeSpy)];
  auto *proxy = new (storage) ServerProxy1_11(&h.client, h.stream, &h.events);
  manager.bind(*proxy);
  proxy->~ServerProxy1_11();
  int told = 0;
  auto *standIn = new (storage) HandshakeSpy(&h.client, h.stream, &h.events);
  standIn->setHandshakeCompleteHandler([&told] { ++told; });
  // A handshake that is complete reaches the handler the stand-in was given
  standIn->completeHandshake();
  QCOMPARE(told, 1);

  manager.unbind();
  standIn->completeHandshake();
  // The binding that ended took nothing off the proxy that went: the handler
  // of the stand-in is still told.
  QCOMPARE(told, 2);
  standIn->~HandshakeSpy();
}

QTEST_MAIN(ClipboardPasteWiringTests)

#include "ClipboardPasteWiringTests.moc"
