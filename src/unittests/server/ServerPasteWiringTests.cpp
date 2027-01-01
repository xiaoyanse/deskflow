/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

//! The paste-to-send-files feature behind the manager of the primary.

#include "../deskflow/ServerFileTransferManagerFixture.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/KeyTypes.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteFileRef.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"
#include "deskflow/clipboardpaste/PasteRefTable.h"
#include "deskflow/clipboardpaste/PasteSource.h"
#include "deskflow/filetransfer/FileMessages.h"
#include "deskflow/filetransfer/FileSettings.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <string>
#include <vector>

namespace {

using deskflow::test::ManagerWorld;
using deskflow::test::TestFilePeerPort;
namespace clipboard = deskflow::clipboardpaste;
namespace paste = deskflow::clipboardpaste;
namespace server = deskflow::server;

constexpr KeyID kKeyV = 0x0076;

/**
 * @brief opensPasteFiles tells by a try whether this build has a safe way to
 * open a copied file: a file is copied into a table and asked back as a paste
 * would. Nothing is read from the platform macro, so a build that gains an
 * opener runs the cases without a change here.
 */
bool opensPasteFiles()
{
  const bool wasOn = paste::isEnabled();
  paste::setEnabled(true);
  QTemporaryDir dir;
  bool opens = false;
  QFile file(dir.filePath("probe.txt"));
  if (file.open(QIODevice::WriteOnly)) {
    file.write("abc");
    file.close();
    clipboard::PasteRefTable table;
    clipboard::PasteSource source{table};
    const auto copied = source.onCopy(std::vector<clipboard::PasteSourceFile>{
        {dir.filePath("probe.txt").toStdString(), "probe.txt"}
    });
    if (!copied.reference.empty()) {
      const auto ref = clipboard::decodeFileRef(copied.reference);
      opens = source.resolveAndOpen(ref.token, 0, clipboard::Requester::fromConnection(1)).status ==
              clipboard::PasteRequestStatus::Available;
    }
  }
  paste::setEnabled(wasOn);
  return opens;
}

//! A manager on the world of the fixture, with the paste bound to a real
//! table and a real file. The secondary speaks 1.12 unless told otherwise.
struct PasteWorld
{
  explicit PasteWorld(int minor = 12) : secondaryKey(minor)
  {
    env = world.environment();
    env.clipboardReference = [this](ClipboardID) { return reference; };
    env.clipboardOwner = [this](ClipboardID) { return owner; };
    world.manager = std::make_unique<server::ServerFileTransferManager>(QString("s"), env);
    // the settings ask before any file is taken
    world.enable(deskflow::filetransfer::kMaxSizeMbDefault, true);
    world.manager->setPasteSource(&source);
    secondary = world.connect(&secondaryKey, "secondary", minor);
    secondary->carriesPaste = minor >= 12;
    ok = write("notes.txt", "abc");
  }

  ~PasteWorld()
  {
    world.manager->setPasteSource(nullptr);
  }

  //! Writes \p bytes to the file of \p name; false when it could not
  bool write(const QString &name, const QByteArray &bytes)
  {
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::WriteOnly)) {
      return false;
    }
    const bool written = file.write(bytes) == static_cast<qint64>(bytes.size());
    file.close();
    return written;
  }

  //! Registers the copy of \p name as the primary made it
  bool copy(const QString &name)
  {
    owner = "s";
    reference = source.onCopy(std::vector<clipboard::PasteSourceFile>{
                                   {dir.filePath(name).toStdString(), name.toStdString()}
    }).reference;
    return !reference.empty();
  }

  //! The words of the token of the copy
  clipboard::TokenWords words() const
  {
    return clipboard::tokenWords(clipboard::decodeFileRef(reference).token);
  }

  //! The paste key goes down and up, as the key of the local user does
  void pressPaste()
  {
    world.manager->noteLocalKey(kKeyV, KeyModifierControl, true);
    world.manager->noteLocalKey(kKeyV, KeyModifierControl, false);
  }

  bool ok = false;
  QTemporaryDir dir;
  ManagerWorld world;
  server::ServerFileEnvironment env;
  clipboard::PasteRefTable table;
  clipboard::PasteSource source{table};
  int secondaryKey = 12;
  TestFilePeerPort *secondary = nullptr;
  std::string owner = "secondary";
  std::string reference;
};

/**
 * @brief REQUIRE_OPENER skips the case on a platform that has no safe way to
 * open a copied file yet: there a request is always refused as unreadable, so
 * no paste can be answered and none can be waited for.
 */
#define REQUIRE_OPENER \
  if (!opensPasteFiles()) { \
    QSKIP("this platform refuses every paste file: it has no safe opener yet"); \
  }

//! The reason of the last transfer the GUI was told of
QString lastError(const ManagerWorld &world)
{
  return world.guiStates.empty() ? QString() : world.guiStates.back().error;
}

} // namespace

class ServerPasteWiringTests : public QObject
{
  Q_OBJECT

private:
  Arch m_arch;
  Log m_log;

private Q_SLOTS:
  void initTestCase();
  void init();
  void cleanup();

  // the paste of the local user
  void pasteKey_asksTheOwnerOfTheClipboardForTheFirstFile();
  void pasteKey_thisComputerIsTheSource_asksNothing();
  void pasteKey_connectionBelow12_asksNothing();
  void pasteKey_switchedOffWhileWaiting_isGivenUp();
  void refusal_ofTheSource_endsThePaste();
  void refusal_fromThePeerRouter_endsThePaste_andIgnoresAnotherId();

  // what the peers ask of the files copied here
  void request_ofTheCopy_sendsTheFileUnderTheAskedNumber();
  void request_again_isRefusedAsUsed_andAnUnknownTokenAsExpired();
  void request_overTheLimit_isRefusedAsTooLarge();
  void request_ofAChangedFile_isRefusedAsChanged();
  void request_whileOff_isNotAnswered();
  void request_fromBelow12_isNotAnswered();

  // the offer of a paste
  void offer_ofTheAskedTransfer_isTakenWithoutAsking();
  void offer_ofAnotherTransfer_asksAsAlways();
  void offer_fromBelow12_asksAsAlways();
  void offer_whileOff_asksAsAlways();
  void pasteKey_theFirstTickAfterIt_doesNotEndThePaste();

  // the numbers of the paste on the wire
  void pasteKey_twiceOnOneConnection_theSecondOfferIsTaken();
  void upload_afterAPasteOfItsConnection_isTaken();
  void pasteKey_asksAboveEverythingAnsweredOnItsConnection();
};

void ServerPasteWiringTests::pasteKey_theFirstTickAfterIt_doesNotEndThePaste()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the secondary owns the clipboard the user pastes from
  w.owner = "secondary";
  // the waiter started from a time of zero, and the machine is up for long
  w.world.now = 50000.0;

  w.pressPaste();
  QVERIFY(w.world.manager->isPasteWaiting());
  // the first tick after the request is one second later, as the timer runs
  w.world.now += 1.0;
  w.world.manager->tick();
  QVERIFY(w.world.manager->isPasteWaiting());

  // five seconds without an answer end it
  w.world.now += 5.0;
  w.world.manager->tick();
  QVERIFY(!w.world.manager->isPasteWaiting());
}

void ServerPasteWiringTests::offer_fromBelow12_asksAsAlways()
{
  // the owner speaks 1.12; another connection, on 1.11, offers meanwhile
  REQUIRE_OPENER
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the secondary owns the clipboard the user pastes from
  w.owner = "secondary";
  w.pressPaste();
  QCOMPARE(w.secondary->pasteRequests.size(), static_cast<size_t>(1));
  int oldKey = 11;
  auto *old = w.world.connect(&oldKey, "old", 11);

  old->router->fileOffer(deskflow::filetransfer::FileOfferMsg{w.secondary->pasteRequests[0].transferId, 0, 3, "notes.txt"});

  QCOMPARE(w.world.asks(), static_cast<size_t>(1));
  // nothing is let through: the one message is the answer that makes the sender wait
  QCOMPARE(old->sink.codes(), std::string("FTAR"));
  QCOMPARE(old->sink.at<deskflow::filetransfer::FileAcceptMsg>(0).result, deskflow::filetransfer::AnswerAsked);
  QVERIFY(w.world.manager->isPasteWaiting());
}

void ServerPasteWiringTests::offer_whileOff_asksAsAlways()
{
  REQUIRE_OPENER
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the secondary owns the clipboard the user pastes from
  w.owner = "secondary";
  w.pressPaste();
  // the switch goes off; the settings of the files still ask
  paste::setEnabled(false);

  w.secondary->router->fileOffer(deskflow::filetransfer::FileOfferMsg{w.secondary->pasteRequests[0].transferId, 0, 3, "notes.txt"});

  QCOMPARE(w.world.asks(), static_cast<size_t>(1));
  // nothing is let through: the one message is the answer that makes the sender wait
  QCOMPARE(w.secondary->sink.codes(), std::string("FTAR"));
  QCOMPARE(
      w.secondary->sink.at<deskflow::filetransfer::FileAcceptMsg>(0).result, deskflow::filetransfer::AnswerAsked);
}

void ServerPasteWiringTests::initTestCase()
{
  // the locks of the arch, which the ask path takes
  m_arch.init();
}

void ServerPasteWiringTests::init()
{
  // on for every case: one that needs it off says so itself
  paste::setEnabled(true);
}

void ServerPasteWiringTests::cleanup()
{
  paste::setEnabled(false);
}

void ServerPasteWiringTests::pasteKey_asksTheOwnerOfTheClipboardForTheFirstFile()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  w.owner = "secondary";

  w.pressPaste();

  QCOMPARE(w.secondary->pasteRequests.size(), static_cast<size_t>(1));
  const auto &request = w.secondary->pasteRequests[0];
  QVERIFY(request.transferId != 0);
  QCOMPARE(request.index, 0u);
  QCOMPARE(request.token, w.words());
}

void ServerPasteWiringTests::pasteKey_thisComputerIsTheSource_asksNothing()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the primary owns the clipboard: its own paste is the right one (#11)
  w.owner = "s";

  w.pressPaste();

  QVERIFY(w.secondary->pasteRequests.empty());
  QVERIFY(!w.world.manager->isPasteWaiting());
}

void ServerPasteWiringTests::pasteKey_connectionBelow12_asksNothing()
{
  PasteWorld w(11);
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));

  w.pressPaste();

  QVERIFY(w.secondary->pasteRequests.empty());
  QVERIFY(!w.world.manager->isPasteWaiting());
}

void ServerPasteWiringTests::pasteKey_switchedOffWhileWaiting_isGivenUp()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the secondary owns the clipboard the user pastes from
  w.owner = "secondary";
  w.pressPaste();
  QVERIFY(w.world.manager->isPasteWaiting());

  // the switch goes off (S4): the paste is given up at once, not by the clock
  w.world.manager->pasteFeatureOff();
  QVERIFY(!w.world.manager->isPasteWaiting());
  QCOMPARE(w.secondary->pasteRequests.size(), static_cast<size_t>(1));
  QVERIFY(w.secondary->pasteRefusals.empty());
}

void ServerPasteWiringTests::refusal_ofTheSource_endsThePaste()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the secondary owns the clipboard the user pastes from
  w.owner = "secondary";
  w.pressPaste();
  QVERIFY(w.world.manager->isPasteWaiting());

  // the source says the reference is past its lifetime
  w.world.manager->onPasteInvalid(&w.secondaryKey, paste::PasteInvalidMsg{w.secondary->pasteRequests[0].transferId, paste::PasteRefusal::Expired});

  QVERIFY(!w.world.manager->isPasteWaiting());
  QVERIFY(!lastError(w.world).isEmpty());
}

void ServerPasteWiringTests::refusal_fromThePeerRouter_endsThePaste_andIgnoresAnotherId()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the secondary owns the clipboard the user pastes from
  w.owner = "secondary";
  w.pressPaste();
  QVERIFY(w.world.manager->isPasteWaiting());
  const uint32_t asked = w.secondary->pasteRequests[0].transferId;

  // the refusal arrives the way the proxy hands it over: through the router
  // of the peer. A refusal of another transfer is not the answer to this one
  auto *router = w.world.manager->peerPasteMessages(&w.secondaryKey);
  QVERIFY(router != nullptr);
  router->pasteInvalid(paste::PasteInvalidMsg{asked + 1, paste::PasteRefusal::Expired});
  QVERIFY(w.world.manager->isPasteWaiting());

  router->pasteInvalid(paste::PasteInvalidMsg{asked, paste::PasteRefusal::Used});
  QVERIFY(!w.world.manager->isPasteWaiting());
  QVERIFY(!lastError(w.world).isEmpty());
}

void ServerPasteWiringTests::request_ofTheCopy_sendsTheFileUnderTheAskedNumber()
{
  REQUIRE_OPENER
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  w.secondary->sink.takeBytes();

  w.world.manager->onPasteRequest(&w.secondaryKey, paste::PasteRequestMsg{4321, 0, w.words()});

  // the offer goes out under the number the request gave, and the transfer is
  // in the ledger of the GUI as one with the secondary
  QCOMPARE(w.secondary->sink.count(), static_cast<size_t>(1));
  QCOMPARE(w.secondary->sink.at<deskflow::filetransfer::FileOfferMsg>(0).transferId, 4321u);
  QVERIFY(w.secondary->pasteRefusals.empty());
  QVERIFY(std::any_of(w.world.guiStates.begin(), w.world.guiStates.end(), [](const auto &state) {
    return state.id != 0 && state.peer == QString("secondary");
  }));
}

void ServerPasteWiringTests::request_again_isRefusedAsUsed_andAnUnknownTokenAsExpired()
{
  REQUIRE_OPENER
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  w.world.manager->onPasteRequest(&w.secondaryKey, paste::PasteRequestMsg{4321, 0, w.words()});

  // the token is spent by the first request that passed every check
  w.world.manager->onPasteRequest(&w.secondaryKey, paste::PasteRequestMsg{4322, 0, w.words()});
  w.world.manager->onPasteRequest(&w.secondaryKey, paste::PasteRequestMsg{4323, 0, clipboard::TokenWords{1, 2, 3, 4}});

  QCOMPARE(w.secondary->pasteRefusals.size(), static_cast<size_t>(2));
  QCOMPARE(w.secondary->pasteRefusals[0], (paste::PasteInvalidMsg{4322, paste::PasteRefusal::Used}));
  QCOMPARE(w.secondary->pasteRefusals[1], (paste::PasteInvalidMsg{4323, paste::PasteRefusal::Expired}));
}

void ServerPasteWiringTests::request_overTheLimit_isRefusedAsTooLarge()
{
  REQUIRE_OPENER
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.write("big.txt", QByteArray(2 * 1024 * 1024, 'x')));
  QVERIFY(w.copy("big.txt"));
  deskflow::filetransfer::FileSettings settings;
  settings.enabled = true;
  settings.receiveDir = QString("receive");
  settings.maxSizeMb = 1;
  w.world.manager->applySettings(settings);

  w.world.manager->onPasteRequest(&w.secondaryKey, paste::PasteRequestMsg{4321, 0, w.words()});

  QCOMPARE(w.secondary->pasteRefusals.size(), static_cast<size_t>(1));
  QCOMPARE(w.secondary->pasteRefusals[0].reason, paste::PasteRefusal::TooLarge);
}

void ServerPasteWiringTests::request_ofAChangedFile_isRefusedAsChanged()
{
  REQUIRE_OPENER
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the file is written again after the copy, in another second of its time
  QTest::qWait(1100);
  QVERIFY(w.write("notes.txt", "abcd"));

  w.world.manager->onPasteRequest(&w.secondaryKey, paste::PasteRequestMsg{4321, 0, w.words()});

  QCOMPARE(w.secondary->pasteRefusals.size(), static_cast<size_t>(1));
  QCOMPARE(w.secondary->pasteRefusals[0].reason, paste::PasteRefusal::Changed);
}

void ServerPasteWiringTests::request_whileOff_isNotAnswered()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  paste::setEnabled(false);
  w.secondary->sink.takeBytes();

  w.world.manager->onPasteRequest(&w.secondaryKey, paste::PasteRequestMsg{4321, 0, w.words()});

  QVERIFY(w.secondary->pasteRefusals.empty());
  QCOMPARE(w.secondary->sink.count(), static_cast<size_t>(0));
}

void ServerPasteWiringTests::request_fromBelow12_isNotAnswered()
{
  PasteWorld w(11);
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));

  w.world.manager->onPasteRequest(&w.secondaryKey, paste::PasteRequestMsg{4321, 0, w.words()});

  QVERIFY(w.secondary->pasteRefusals.empty());
  QCOMPARE(w.secondary->sink.count(), static_cast<size_t>(0));
}

void ServerPasteWiringTests::offer_ofTheAskedTransfer_isTakenWithoutAsking()
{
  REQUIRE_OPENER
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the secondary owns the clipboard the user pastes from
  w.owner = "secondary";
  w.pressPaste();
  QCOMPARE(w.secondary->pasteRequests.size(), static_cast<size_t>(1));

  // the settings ask before any file, but this offer is the one asked for (E1)
  const auto id = w.secondary->pasteRequests[0].transferId;
  w.secondary->router->fileOffer(deskflow::filetransfer::FileOfferMsg{id, 0, 3, "notes.txt"});

  QCOMPARE(w.world.asks(), static_cast<size_t>(0));
  // the paste is now a transfer that runs
  QVERIFY(w.world.manager->isPasteWaiting());
}

void ServerPasteWiringTests::offer_ofAnotherTransfer_asksAsAlways()
{
  REQUIRE_OPENER
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the secondary owns the clipboard the user pastes from
  w.owner = "secondary";
  w.pressPaste();

  // another number than the one the paste asked under
  w.secondary->router->fileOffer(deskflow::filetransfer::FileOfferMsg{7, 0, 3, "notes.txt"});

  QCOMPARE(w.world.asks(), static_cast<size_t>(1));
  // nothing is let through: the one message is the answer that makes the sender wait
  QCOMPARE(w.secondary->sink.codes(), std::string("FTAR"));
  QCOMPARE(
      w.secondary->sink.at<deskflow::filetransfer::FileAcceptMsg>(0).result, deskflow::filetransfer::AnswerAsked);
}

void ServerPasteWiringTests::pasteKey_twiceOnOneConnection_theSecondOfferIsTaken()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  // the secondary owns the clipboard the user pastes from
  w.owner = "secondary";
  w.world.now = 50000.0;

  // the first paste is asked and answered whole
  w.pressPaste();
  QCOMPARE(w.secondary->pasteRequests.size(), static_cast<size_t>(1));
  const uint32_t first = w.secondary->pasteRequests[0].transferId;
  deskflow::test::receiveAll(*w.secondary->router, first, "abc");
  QVERIFY(!w.world.manager->isPasteWaiting());

  // the second paste on the same connection asks above what was answered
  w.pressPaste();
  QCOMPARE(w.secondary->pasteRequests.size(), static_cast<size_t>(2));
  const uint32_t second = w.secondary->pasteRequests[1].transferId;
  QVERIFY(second > first);
  // and its offer is taken: the batch is over, not left waiting for an answer
  deskflow::test::receiveAll(*w.secondary->router, second, "abc");
  QVERIFY(!w.world.manager->isPasteWaiting());
}

void ServerPasteWiringTests::upload_afterAPasteOfItsConnection_isTaken()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  w.owner = "secondary";
  w.world.now = 50000.0;
  // files are taken without a question, so an upload lands at once
  w.world.enable(deskflow::filetransfer::kMaxSizeMbDefault, false);

  w.pressPaste();
  const uint32_t first = w.secondary->pasteRequests[0].transferId;
  deskflow::test::receiveAll(*w.secondary->router, first, "abc");
  QVERIFY(!w.world.manager->isPasteWaiting());

  // the upload the secondary numbers above the paste it answered is taken:
  // nothing of the paste silences it
  w.secondary->router->fileOffer(deskflow::filetransfer::FileOfferMsg{first + 1, 0, 3, "other.txt"});
  w.secondary->router->fileChunk(deskflow::filetransfer::FileChunkMsg{first + 1, 0, "abc"});
  w.secondary->router->fileDataEnd(deskflow::test::endOf(first + 1, 1, "abc"));
  QCOMPARE(w.world.landed.count("other.txt"), size_t{1});
}

void ServerPasteWiringTests::pasteKey_asksAboveEverythingAnsweredOnItsConnection()
{
  PasteWorld w;
  QVERIFY(w.ok);
  QVERIFY(w.copy("notes.txt"));
  w.owner = "secondary";
  w.world.now = 50000.0;
  w.world.enable(deskflow::filetransfer::kMaxSizeMbDefault, false);

  // a paste asked and answered, then an ordinary upload of the same connection
  w.pressPaste();
  const uint32_t first = w.secondary->pasteRequests[0].transferId;
  deskflow::test::receiveAll(*w.secondary->router, first, "abc");
  QVERIFY(!w.world.manager->isPasteWaiting());
  w.secondary->router->fileOffer(deskflow::filetransfer::FileOfferMsg{first + 1, 0, 3, "other.txt"});
  w.secondary->router->fileChunk(deskflow::filetransfer::FileChunkMsg{first + 1, 0, "abc"});
  w.secondary->router->fileDataEnd(deskflow::test::endOf(first + 1, 1, "abc"));
  QCOMPARE(w.world.landed.count("other.txt"), size_t{1});

  // the next paste asks above the number answered last on this connection
  w.pressPaste();
  QCOMPARE(w.secondary->pasteRequests.size(), static_cast<size_t>(2));
  QVERIFY(w.secondary->pasteRequests[1].transferId > first + 1);
}

QTEST_GUILESS_MAIN(ServerPasteWiringTests)

#include "ServerPasteWiringTests.moc"
