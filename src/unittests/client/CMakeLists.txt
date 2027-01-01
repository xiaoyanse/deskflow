# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

if(WIN32)
  set(extra_libs version)
endif()

create_test(
  NAME ServerProxyTests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE ServerProxyTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME ClientEdgeSendTests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE ClientEdgeSendTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME ServerProxySplitArrivalTests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE ServerProxySplitArrivalTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME ServerProxyFileSinkTests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE ServerProxyFileSinkTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME FileTransferReceiveTests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE FileTransferReceiveTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME FileTransferSendTests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE FileTransferSendTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME FileTransferAskTests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE FileTransferAskTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME FileTransferIpcBridgeTests
  DEPENDS client
  LIBS arch base io mt net platform server app gui Qt6::Network ${extra_libs}
  SOURCE FileTransferIpcBridgeTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME FileTargetQueryTests
  DEPENDS client
  LIBS arch base io mt net platform server app gui Qt6::Network ${extra_libs}
  SOURCE FileTargetQueryTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME ServerProxy1_10Tests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE ServerProxy1_10Tests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME ClipboardPasteClientTests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE ClipboardPasteClientTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME ClipboardPasteWiringTests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE ClipboardPasteWiringTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)

create_test(
  NAME ServerProxy1_11Tests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE ServerProxy1_11Tests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)
