#include "XrdSut/XrdSutCache.hh"

#include <gtest/gtest.h>

namespace {

bool IsOk(XrdSutCacheEntry *entry, void *)
{
  return entry->status == kCE_ok;
}

bool HasCount(XrdSutCacheEntry *entry, void *arg)
{
  return entry->cnt == *static_cast<int *>(arg);
}

} // namespace

// CondReadLock() and CondWriteLock() give 1 when they get the lock

TEST(CacheTest, GetOfMissingTagGivesNull)
{
  XrdSutCache cache;
  EXPECT_EQ(cache.Get("missing"), nullptr);
  EXPECT_EQ(cache.Num(), 0);
}

TEST(CacheTest, GetWithLockFlagAddsWriteLockedEntry)
{
  XrdSutCache cache;
  bool rdlock = true;
  XrdSutCacheEntry *entry = cache.Get("tag", rdlock);
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(rdlock);
  EXPECT_STREQ(entry->name, "tag");
  EXPECT_EQ(cache.Num(), 1);
  EXPECT_EQ(entry->rwmtx.CondReadLock(), 0);
  entry->rwmtx.UnLock();
}

TEST(CacheTest, GetGivesReadLockedExistingEntry)
{
  XrdSutCache cache;
  bool rdlock = false;
  XrdSutCacheEntry *added = cache.Get("tag", rdlock);
  added->rwmtx.UnLock();

  XrdSutCacheEntry *entry = cache.Get("tag");
  EXPECT_EQ(entry, added);
  EXPECT_EQ(entry->rwmtx.CondWriteLock(), 0);
  entry->rwmtx.UnLock();
}

TEST(CacheTest, GetWithoutConditionGivesReadLockedExistingEntry)
{
  XrdSutCache cache;
  bool rdlock = false;
  XrdSutCacheEntry *added = cache.Get("tag", rdlock);
  added->rwmtx.UnLock();

  XrdSutCacheEntry *entry = cache.Get("tag", rdlock);
  EXPECT_EQ(entry, added);
  EXPECT_TRUE(rdlock);
  EXPECT_EQ(cache.Num(), 1);
  entry->rwmtx.UnLock();
}

TEST(CacheTest, GetWithTrueConditionGivesReadLockedEntry)
{
  XrdSutCache cache;
  bool rdlock = false;
  XrdSutCacheEntry *added = cache.Get("tag", rdlock);
  added->status = kCE_ok;
  added->rwmtx.UnLock();

  XrdSutCacheEntry *entry = cache.Get("tag", rdlock, IsOk);
  EXPECT_EQ(entry, added);
  EXPECT_TRUE(rdlock);
  entry->rwmtx.UnLock();
}

TEST(CacheTest, GetWithFalseConditionGivesWriteLockedEntry)
{
  XrdSutCache cache;
  bool rdlock = false;
  XrdSutCacheEntry *added = cache.Get("tag", rdlock);
  added->cnt = 1;
  added->rwmtx.UnLock();

  int count = 2;
  XrdSutCacheEntry *entry = cache.Get("tag", rdlock, HasCount, &count);
  EXPECT_EQ(entry, added);
  EXPECT_FALSE(rdlock);
  EXPECT_EQ(entry->rwmtx.CondReadLock(), 0);
  entry->rwmtx.UnLock();
}

TEST(CacheTest, ResetRemovesAllEntries)
{
  XrdSutCache cache(8, 13);
  bool rdlock = false;
  cache.Get("a", rdlock)->rwmtx.UnLock();
  cache.Get("b", rdlock)->rwmtx.UnLock();
  EXPECT_EQ(cache.Num(), 2);
  cache.Reset();
  EXPECT_EQ(cache.Num(), 0);
  EXPECT_EQ(cache.Get("a"), nullptr);
}
