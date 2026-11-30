#include "XrdSut/XrdSutPFCache.hh"
#include "XrdSut/XrdSutPFile.hh"
#include "XrdSut/XrdSutAux.hh"

#include "Helpers.hh"

#include <sys/time.h>

#include <ctime>
#include <fstream>
#include <string>

#include <gtest/gtest.h>

namespace {

class PFCacheTest : public TempDirTest {
protected:
  void SetUp() override
  {
    TempDirTest::SetUp();
    path = (dir / "pfile").string();
  }

  // Add an entry with the content and unlock it
  static XrdSutPFEntry *Add(XrdSutPFCache &cache, const char *id,
                            const std::string &buf1 = "")
  {
    XrdSutPFCacheRef ref;
    XrdSutPFEntry *entry = cache.Add(ref, id);
    if (entry && !buf1.empty())
      entry->buf1.SetBuf(buf1.data(), buf1.size());
    return entry;
  }

  static XrdSutPFEntry *Get(XrdSutPFCache &cache, const char *id,
                            bool *wild = nullptr)
  {
    XrdSutPFCacheRef ref;
    return cache.Get(ref, id, wild);
  }

  static std::string Buf1(const XrdSutPFEntry *entry)
  {
    if (!entry)
      return "missing";
    return std::string(entry->buf1.buf, entry->buf1.len);
  }

  std::string path;
};

} // namespace

TEST_F(PFCacheTest, NewCacheIsEmpty)
{
  XrdSutPFCache cache;
  EXPECT_TRUE(cache.Empty());
  EXPECT_EQ(cache.Entries(), 0);
  EXPECT_EQ(cache.Get(0), nullptr);
}

TEST_F(PFCacheTest, GetGivesTheAddedEntry)
{
  XrdSutPFCache cache;
  ASSERT_EQ(cache.Init(), 0);
  XrdSutPFEntry *entry = Add(cache, "a", "first");
  ASSERT_NE(entry, nullptr);
  EXPECT_STREQ(entry->name, "a");
  EXPECT_EQ(Get(cache, "a"), entry);
  EXPECT_EQ(cache.Entries(), 1);
  EXPECT_FALSE(cache.Empty());
  EXPECT_EQ(cache.Get(0), entry);
}

TEST_F(PFCacheTest, GetGivesEachOfSeveralEntries)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a", "first");
  Add(cache, "b", "second");
  Add(cache, "c", "third");
  EXPECT_EQ(Buf1(Get(cache, "a")), "first");
  EXPECT_EQ(Buf1(Get(cache, "b")), "second");
  EXPECT_EQ(Buf1(Get(cache, "c")), "third");
}

TEST_F(PFCacheTest, AddWithoutInitAllocatesTheCache)
{
  XrdSutPFCache cache;
  XrdSutPFEntry *entry = Add(cache, "a", "first");
  ASSERT_NE(entry, nullptr);
  EXPECT_EQ(Get(cache, "a"), entry);
}

TEST_F(PFCacheTest, AddGrowsTheCache)
{
  XrdSutPFCache cache;
  cache.Init(2);
  for (const char *id : {"a", "b", "c", "d", "e"})
    ASSERT_NE(Add(cache, id, id), nullptr);
  EXPECT_EQ(cache.Entries(), 5);
  for (const char *id : {"a", "b", "c", "d", "e"})
    EXPECT_EQ(Buf1(Get(cache, id)), id);
}

TEST_F(PFCacheTest, AddOfExistingIdGivesExistingEntry)
{
  XrdSutPFCache cache;
  cache.Init();
  XrdSutPFEntry *entry = Add(cache, "a", "first");
  EXPECT_EQ(Add(cache, "a"), entry);
  EXPECT_EQ(cache.Entries(), 1);
}

TEST_F(PFCacheTest, AddLocksTheEntry)
{
  XrdSutPFCache cache;
  cache.Init();
  XrdSutPFCacheRef ref;
  XrdSutPFEntry *entry = cache.Add(ref, "a");
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->pfeMutex.CondLock());
  ref.UnLock();
  EXPECT_TRUE(entry->pfeMutex.CondLock());
  entry->pfeMutex.UnLock();
}

TEST_F(PFCacheTest, EmptyIdIsRejected)
{
  XrdSutPFCache cache;
  cache.Init();
  EXPECT_EQ(Add(cache, ""), nullptr);
  EXPECT_EQ(Add(cache, nullptr), nullptr);
  EXPECT_EQ(Get(cache, ""), nullptr);
  EXPECT_EQ(Get(cache, nullptr), nullptr);
  EXPECT_FALSE(cache.Remove(""));
}

TEST_F(PFCacheTest, GetWithWildcardFindsBestMatch)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "h*", "short");
  Add(cache, "host*", "long");
  bool wild = false;
  XrdSutPFEntry *entry = Get(cache, "hostA", &wild);
  EXPECT_EQ(Buf1(entry), "long");
  EXPECT_TRUE(wild);
  EXPECT_EQ(Get(cache, "hostA"), nullptr);
}

TEST_F(PFCacheTest, GetWithWildcardPrefersExactMatch)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "host*", "wild");
  Add(cache, "hostA", "exact");
  bool wild = true;
  EXPECT_EQ(Buf1(Get(cache, "hostA", &wild)), "exact");
  EXPECT_FALSE(wild);
}

TEST_F(PFCacheTest, RemoveDeletesTheEntry)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a", "first");
  Add(cache, "b", "second");
  EXPECT_TRUE(cache.Remove("a"));
  EXPECT_EQ(Get(cache, "a"), nullptr);
  EXPECT_EQ(Buf1(Get(cache, "b")), "second");
}

TEST_F(PFCacheTest, RemoveOfLastEntryDeletesTheEntry)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a", "first");
  Add(cache, "b", "second");
  EXPECT_TRUE(cache.Remove("b"));
  EXPECT_EQ(Get(cache, "b"), nullptr);
  EXPECT_EQ(Buf1(Get(cache, "a")), "first");
}

TEST_F(PFCacheTest, RemoveOfMissingIdFails)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a", "first");
  EXPECT_FALSE(cache.Remove("b"));
  EXPECT_EQ(Buf1(Get(cache, "a")), "first");
}

TEST_F(PFCacheTest, RemoveWithOptionZeroDeletesPrefix)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "user1");
  Add(cache, "other", "other");
  Add(cache, "user2");
  EXPECT_TRUE(cache.Remove("user", 0));
  EXPECT_EQ(Get(cache, "user1"), nullptr);
  EXPECT_EQ(Get(cache, "user2"), nullptr);
  EXPECT_EQ(Buf1(Get(cache, "other")), "other");
  EXPECT_FALSE(cache.Remove("user", 0));
}

TEST_F(PFCacheTest, RemoveOfLockedEntryDefersTheDelete)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a");
  Add(cache, "b");
  {
    XrdSutPFCacheRef ref;
    ASSERT_NE(cache.Get(ref, "a"), nullptr);
    EXPECT_TRUE(cache.Remove("a"));
  }
  EXPECT_EQ(Get(cache, "a"), nullptr);
  // The next delete also deletes the deferred entry
  EXPECT_TRUE(cache.Remove("b"));
}

TEST_F(PFCacheTest, TrimRemovesOldEntries)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "old")->mtime = time(nullptr) - 100;
  Add(cache, "new", "new");
  EXPECT_EQ(cache.Trim(10), 1);
  EXPECT_EQ(Get(cache, "old"), nullptr);
  EXPECT_EQ(Buf1(Get(cache, "new")), "new");
}

TEST_F(PFCacheTest, TrimUsesTheLifetime)
{
  XrdSutPFCache cache;
  cache.Init();
  cache.SetLifetime(1000);
  Add(cache, "a")->mtime = time(nullptr) - 100;
  EXPECT_EQ(cache.Trim(), 0);
  cache.SetLifetime(10);
  EXPECT_EQ(cache.Trim(), 1);
}

TEST_F(PFCacheTest, GetAfterTrimDoesNotGiveOtherEntry)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "old")->mtime = time(nullptr) - 100;
  EXPECT_EQ(cache.Trim(10), 1);
  Add(cache, "new", "new");
  EXPECT_EQ(Get(cache, "old"), nullptr);
  EXPECT_EQ(Buf1(Get(cache, "new")), "new");
}

TEST_F(PFCacheTest, ResetRemovesAllEntries)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a");
  Add(cache, "b");
  EXPECT_EQ(cache.Reset(), 0);
  EXPECT_TRUE(cache.Empty());
  EXPECT_EQ(Get(cache, "a"), nullptr);
  Add(cache, "c", "third");
  EXPECT_EQ(Buf1(Get(cache, "c")), "third");
}

TEST_F(PFCacheTest, ResetWithSizeAllocatesNewCache)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a");
  EXPECT_EQ(cache.Reset(3), 0);
  EXPECT_TRUE(cache.Empty());
  for (const char *id : {"b", "c", "d", "e"})
    ASSERT_NE(Add(cache, id, id), nullptr);
  EXPECT_EQ(Buf1(Get(cache, "e")), "e");
}

TEST_F(PFCacheTest, SecondInitKeepsTheEntries)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a", "first");
  EXPECT_EQ(cache.Init(), 0);
  EXPECT_EQ(Buf1(Get(cache, "a")), "first");
}

TEST_F(PFCacheTest, RehashKeepsTheEntries)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a", "first");
  EXPECT_EQ(cache.Rehash(true), 0);
  EXPECT_EQ(Buf1(Get(cache, "a")), "first");
}

TEST_F(PFCacheTest, LoadGivesTheEntriesOfFlush)
{
  {
    XrdSutPFCache cache;
    cache.Init();
    Add(cache, "a", "first")->status = kPFE_crypt;
    Add(cache, "b", "second");
    ASSERT_EQ(cache.Flush(path.c_str()), 0);
  }
  XrdSutPFCache cache;
  ASSERT_EQ(cache.Load(path.c_str()), 0);
  EXPECT_EQ(cache.Entries(), 2);
  XrdSutPFEntry *a = Get(cache, "a");
  EXPECT_EQ(Buf1(a), "first");
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(a->status, kPFE_crypt);
  EXPECT_EQ(Buf1(Get(cache, "b")), "second");
}

TEST_F(PFCacheTest, FlushUpdatesOlderEntriesOfTheFile)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a", "first")->mtime = 1000;
  ASSERT_EQ(cache.Flush(path.c_str()), 0);
  XrdSutPFEntry *a = Get(cache, "a");
  ASSERT_NE(a, nullptr);
  a->buf1.SetBuf("changed", 7);
  a->mtime = 2000;
  ASSERT_EQ(cache.Flush(), 0);

  XrdSutPFile file(path.c_str());
  XrdSutPFEntry entry;
  ASSERT_GT(file.ReadEntry("a", entry), 0);
  EXPECT_EQ(std::string(entry.buf1.buf, entry.buf1.len), "changed");
}

TEST_F(PFCacheTest, FlushWithoutFileNameFails)
{
  XrdSutPFCache cache;
  cache.Init();
  EXPECT_EQ(cache.Flush(), -1);
}

TEST_F(PFCacheTest, LoadOfMissingFileFails)
{
  XrdSutPFCache cache;
  EXPECT_EQ(cache.Load(path.c_str()), -1);
  EXPECT_EQ(cache.Load(nullptr), -1);
}

TEST_F(PFCacheTest, LoadOfOtherFileFails)
{
  { std::ofstream(path) << "short"; }
  XrdSutPFCache cache;
  EXPECT_EQ(cache.Load(path.c_str()), -1);
}

TEST_F(PFCacheTest, LoadOfEmptyFileGivesEmptyCache)
{
  { XrdSutPFile file(path.c_str()); }
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a");
  EXPECT_EQ(cache.Load(path.c_str()), 0);
  EXPECT_TRUE(cache.Empty());
  EXPECT_EQ(Get(cache, "a"), nullptr);
}

TEST_F(PFCacheTest, RefreshLoadsChangedFile)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a", "first");
  ASSERT_EQ(cache.Flush(path.c_str()), 0);
  ASSERT_EQ(cache.Load(path.c_str()), 0);
  {
    XrdSutPFile file(path.c_str());
    XrdSutPFEntry entry("b", kPFE_ok, 0, 1000);
    entry.buf1.SetBuf("second", 6);
    file.WriteEntry(entry);
  }
  // Give the file a time after the time of the load
  struct timeval times[2];
  gettimeofday(&times[0], nullptr);
  times[0].tv_sec += 10;
  times[1] = times[0];
  ASSERT_EQ(utimes(path.c_str(), times), 0);

  EXPECT_EQ(cache.Refresh(), 0);
  EXPECT_EQ(Buf1(Get(cache, "b")), "second");
}

TEST_F(PFCacheTest, RefreshWithoutFileFails)
{
  XrdSutPFCache cache;
  cache.Init();
  EXPECT_EQ(cache.Refresh(), -1);
}

TEST_F(PFCacheTest, DumpShowsTheEntries)
{
  XrdSutPFCache cache;
  cache.Init();
  Add(cache, "a", "first");
  XrdSutSetTrace(sutTRACE_ALL);
  testing::internal::CaptureStderr();
  cache.Dump("message");
  std::string output = testing::internal::GetCapturedStderr();
  XrdSutSetTrace(0);
  EXPECT_NE(output.find("message"), std::string::npos) << output;
  EXPECT_NE(output.find("Capacity:         100"), std::string::npos) << output;
  EXPECT_NE(output.find("buf:5,0,0,0"), std::string::npos) << output;
  EXPECT_NE(output.find("name:a"), std::string::npos) << output;
}

TEST(PFCacheRefTest, LockAndUnlock)
{
  XrdSysMutex first, second;
  XrdSutPFCacheRef ref;
  ref.Lock(&first);
  EXPECT_FALSE(first.CondLock());
  ref.Lock(&second);
  EXPECT_TRUE(first.CondLock());
  first.UnLock();
  EXPECT_FALSE(second.CondLock());
  ref.UnLock();
  EXPECT_TRUE(second.CondLock());
  second.UnLock();
}

TEST(PFCacheRefTest, DestructorUnlocks)
{
  XrdSysMutex mutex;
  {
    XrdSutPFCacheRef ref;
    mutex.Lock();
    ref.Set(&mutex);
  }
  EXPECT_TRUE(mutex.CondLock());
  mutex.UnLock();
}
