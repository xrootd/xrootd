add_library(XrdTinyXml OBJECT
  tinystr.cpp       tinystr.h
  tinyxml.cpp       tinyxml.h
  tinyxmlerror.cpp
  tinyxmlparser.cpp
)

# Do not run clang-tidy on the bundled third-party code
set_target_properties(XrdTinyXml
  PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_CLANG_TIDY ""
)

target_include_directories(XrdTinyXml
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
)
