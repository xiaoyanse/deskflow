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
  NAME ServerProxy1_10Tests
  DEPENDS client
  LIBS arch base io mt net platform server app ${extra_libs}
  SOURCE ServerProxy1_10Tests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/client"
)
