//------------------------------------------------------------------------------
// Unit tests for the CGI of a third-party copy.
//------------------------------------------------------------------------------

#include "XrdOuc/XrdOucTPC.hh"

#include <gtest/gtest.h>

#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace {

// The text needs one more byte for its end. A buffer without it is too small,
// and the result must not be a text without its last character.
void ExpectExactFit(const std::function<const char *(char *, int)> &make)
{
  char big[1024];
  const std::string full = make(big, sizeof(big));
  ASSERT_NE(full[0], '!') << full;

  const int length = full.size();
  std::vector<char> buff(length + 1);
  EXPECT_EQ(make(buff.data(), length + 1), full);
  EXPECT_EQ(make(buff.data(), length)[0], '!');
  EXPECT_EQ(make(buff.data(), length - 1)[0], '!');
}

} // namespace

TEST(XrdOucTPCTest, TheCgiOfTheServerIsNotTruncated)
{
  ExpectExactFit([](char *buff, int size) {
    return XrdOucTPC::cgiD2Src("key", "user.1:2@host", buff, size);
  });
}

TEST(XrdOucTPCTest, TheCgiForTheSourceIsNotTruncated)
{
  ExpectExactFit([](char *buff, int size) {
    return XrdOucTPC::cgiC2Src("key", "127.0.0.1", 60, buff, size);
  });
}

TEST(XrdOucTPCTest, TheCgiForTheDestinationIsNotTruncated)
{
  ExpectExactFit([](char *buff, int size) {
    return XrdOucTPC::cgiC2Dst("key", "127.0.0.1:1094", "/file", nullptr, buff,
                               size);
  });
}
