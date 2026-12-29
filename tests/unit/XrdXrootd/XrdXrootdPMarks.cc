//------------------------------------------------------------------------------
// Unit tests for XrdXrootdPMarks: the file data in a part of a page write, where
// a checksum of 4 bytes precedes the data of each page of 4096 bytes.
//------------------------------------------------------------------------------

#include "XrdXrootd/XrdXrootdPMarks.hh"

#include <algorithm>
#include <climits>

#include <gtest/gtest.h>

TEST(PMarksTest, PageDataLeavesOutTheChecksums)
{
  EXPECT_EQ(XrdXrootdPMarks::PageData(0, 0, 4), 0);
  EXPECT_EQ(XrdXrootdPMarks::PageData(0, 0, 4100), 4096);
  EXPECT_EQ(XrdXrootdPMarks::PageData(0, 4100, 4), 0);
  EXPECT_EQ(XrdXrootdPMarks::PageData(0, 4100, 104), 100);
  // The first page has only the data after the offset
  EXPECT_EQ(XrdXrootdPMarks::PageData(4000, 0, 100), 96);
  EXPECT_EQ(XrdXrootdPMarks::PageData(4000, 100, 4100), 4096);
}

TEST(PMarksTest, PageDataOfPartsAddsUpToTheWhole)
{
  for (int step : {1, 3, 4099, 4101})
    for (int offset : {0, 1, 4095})
    {
      const int size = 10000;
      int total = 0;
      for (int pos = 0; pos < size; pos += step)
        total += XrdXrootdPMarks::PageData(offset, pos,
                                           std::min(step, size - pos));
      EXPECT_EQ(total, XrdXrootdPMarks::PageData(offset, 0, size));
    }
}

// The length is a value of the client, so it can be the largest integer
TEST(PMarksTest, PageDataOfTheLargestWrite)
{
  const int n = 1024 * 1024;
  EXPECT_EQ(XrdXrootdPMarks::PageData(4095, 2146432001, n), 1047552);
  EXPECT_EQ(XrdXrootdPMarks::PageData(4095, INT_MAX - 1, 1), 1);
}
