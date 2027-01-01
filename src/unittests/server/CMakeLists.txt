# SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
# SPDX-License-Identifier: MIT

if(WIN32)
  set(extra_libs version app mt net)
endif()

create_test(
  NAME ServerConfigTests
  DEPENDS server
  LIBS base arch ${extra_libs}
  SOURCE ServerConfigTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)

create_test(
  NAME EdgeSwitchArbiterTests
  DEPENDS server
  LIBS base arch ${extra_libs}
  SOURCE EdgeSwitchArbiterTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)

create_test(
  NAME PrimaryClientTests
  DEPENDS server
  LIBS app arch base io ${extra_libs}
  SOURCE PrimaryClientTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(PrimaryClientTests PRIVATE FakePlatformComputer.cpp FakeStreams.cpp)

create_test(
  NAME ClientProxy1_9HeartbeatTests
  DEPENDS server
  LIBS app arch base io ${extra_libs}
  SOURCE ClientProxy1_9HeartbeatTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ClientProxy1_9HeartbeatTests PRIVATE FakeStreams.cpp)

create_test(
  NAME ServerTests
  DEPENDS server
  LIBS base arch ${extra_libs}
  SOURCE ServerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)

create_test(
  NAME ClientListenerTests
  DEPENDS server
  LIBS base arch io mt net ${extra_libs}
  SOURCE ClientListenerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)

create_test(
  NAME ClientProxyTests
  DEPENDS server
  LIBS base arch io mt net platform app ${extra_libs}
  SOURCE ClientProxyTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)

create_test(
  NAME FakePlatformComputerTests
  DEPENDS server
  LIBS app arch base ${extra_libs}
  SOURCE FakePlatformComputerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(FakePlatformComputerTests PRIVATE FakePlatformComputer.cpp)

create_test(
  NAME FakeStreamsTests
  DEPENDS server
  LIBS app arch base io ${extra_libs}
  SOURCE FakeStreamsTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(FakeStreamsTests PRIVATE FakeStreams.cpp)

create_test(
  NAME ServerSmokeTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerSmokeTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerSmokeTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerEdgeHitTests1
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerEdgeHitTests1.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerEdgeHitTests1 PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerMotionTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerMotionTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerMotionTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerSessionEndTests1
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerSessionEndTests1.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerSessionEndTests1 PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerSessionEndTests2
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerSessionEndTests2.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerSessionEndTests2 PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerKeepAliveTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerKeepAliveTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerKeepAliveTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerInjectionTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerInjectionTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerInjectionTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerSecondaryReleaseTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerSecondaryReleaseTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerSecondaryReleaseTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerSecondaryActivityTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerSecondaryActivityTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerSecondaryActivityTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ClientProxyFileSinkTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ClientProxyFileSinkTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ClientProxyFileSinkTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ClientProxy1_10Tests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ClientProxy1_10Tests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ClientProxy1_10Tests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ClientProxy1_11Tests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ClientProxy1_11Tests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ClientProxy1_11Tests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerFileLayoutTests
  DEPENDS app
  LIBS app arch mt server net platform base io Qt6::Network Qt6::Core ${extra_libs}
  SOURCE ServerFileLayoutTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerFileLayoutTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ClientProxy1_10SplitArrivalTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ClientProxy1_10SplitArrivalTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ClientProxy1_10SplitArrivalTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerFileTransferTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerFileTransferTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(
  ServerFileTransferTests
  PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp
          ../deskflow/ServerFileTransferManagerFixture.cpp
)

create_test(
  NAME ServerFileRelayTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerFileRelayTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(
  ServerFileRelayTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp
                            ../deskflow/ServerFileTransferManagerFixture.cpp
)

create_test(
  NAME ServerFileTransferProductTests
  DEPENDS app
  LIBS arch mt server net base io Qt6::Core ${extra_libs}
  SOURCE ServerFileTransferProductTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)

create_test(
  NAME ClipboardPasteServerTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ClipboardPasteServerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ClipboardPasteServerTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerPasteWiringTests
  DEPENDS app
  LIBS arch base io Qt6::Core ${extra_libs}
  SOURCE ServerPasteWiringTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerPasteWiringTests PRIVATE ../deskflow/ServerFileTransferManagerFixture.cpp)

create_test(
  NAME ServerPasteGrabTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerPasteGrabTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerPasteGrabTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ServerPauseTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ServerPauseTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(ServerPauseTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp)

create_test(
  NAME ClientProxyUnknownSplitArrivalTests
  DEPENDS server
  LIBS app arch base io mt net platform ${extra_libs}
  SOURCE ClientProxyUnknownSplitArrivalTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/server"
)
target_sources(
  ClientProxyUnknownSplitArrivalTests PRIVATE RealServerFixture.cpp FakeStreams.cpp FakePlatformComputer.cpp
)
