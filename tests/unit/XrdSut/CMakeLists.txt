add_unit_tests(
  SOURCES
    XrdSutAux.cc
    XrdSutBuckList.cc
    XrdSutBucket.cc
    XrdSutBuffer.cc
    XrdSutCache.cc
    XrdSutCacheEntry.cc
    XrdSutPFCache.cc
    XrdSutPFEntry.cc
    XrdSutPFile.cc
    XrdSutRndm.cc
  LIBRARIES
    XrdUtils
  PROPERTIES
    TIMEOUT 30
)
