#include "XrdOuc/XrdOucString.hh"

#include <gtest/gtest.h>

TEST(StringTest, EraseRemovesEachOccurrence)
{
  XrdOucString s("a:b:c:");
  EXPECT_EQ(s.erase(":"), 3);
  EXPECT_STREQ(s.c_str(), "abc");
  EXPECT_EQ(s.length(), 3);
}

TEST(StringTest, EraseOfStringRemovesEachOccurrence)
{
  XrdOucString s("a//b//c");
  EXPECT_EQ(s.erase(XrdOucString("//")), 4);
  EXPECT_STREQ(s.c_str(), "abc");
}

TEST(StringTest, EraseRemovesOnlyInsideTheRange)
{
  XrdOucString s("$x$y$");
  EXPECT_EQ(s.erase("$", 0, 2), 2);
  EXPECT_STREQ(s.c_str(), "xy$");
}

TEST(StringTest, EraseOfMissingStringChangesNothing)
{
  XrdOucString s("abc");
  EXPECT_EQ(s.erase(":"), 0);
  EXPECT_STREQ(s.c_str(), "abc");
}

TEST(StringTest, ReplaceWithShorterString)
{
  XrdOucString s("<host>/<host>");
  EXPECT_EQ(s.replace("<host>", "h"), -10);
  EXPECT_STREQ(s.c_str(), "h/h");
}

TEST(StringTest, ReplaceWithLongerString)
{
  XrdOucString s("a.b");
  EXPECT_EQ(s.replace(".", "..."), 2);
  EXPECT_STREQ(s.c_str(), "a...b");
}

TEST(StringTest, ReplaceWithNullStringErases)
{
  XrdOucString s("a.b");
  EXPECT_EQ(s.replace(".", nullptr), -1);
  EXPECT_STREQ(s.c_str(), "ab");
}

TEST(StringTest, ReplaceOfNullStringChangesNothing)
{
  XrdOucString s("abc");
  EXPECT_EQ(s.replace(static_cast<const char *>(nullptr), "x"), 0);
  EXPECT_STREQ(s.c_str(), "abc");
}
