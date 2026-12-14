add_unit_tests(
  SOURCES
    XrdSutAux.cc
    XrdSutBuckList.cc
    XrdSutBucket.cc
    XrdSutBuffer.cc
    XrdSutCache.cc
    XrdSutCacheEntry.cc
    XrdSutPFEntry.cc
    XrdSutRndm.cc
  LIBRARIES
    XrdUtils
  PROPERTIES
    TIMEOUT 30
)
