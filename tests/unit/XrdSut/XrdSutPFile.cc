#include "XrdSut/XrdSutPFile.hh"
#include "XrdSut/XrdSutPFEntry.hh"

#include "Helpers.hh"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include <gtest/gtest.h>

namespace fs = std::filesystem;

namespace {

class PFileTest : public TempDirTest {
protected:
  void SetUp() override
  {
    TempDirTest::SetUp();
    path = (dir / "pfile").string();
  }

  static XrdSutPFEntry Entry(const char *name, const std::string &buf1,
                             short status = kPFE_ok, short cnt = 0)
  {
    XrdSutPFEntry entry(name, status, cnt, 1000);
    entry.buf1.SetBuf(buf1.data(), buf1.size());
    return entry;
  }

  static std::string Buf1(const XrdSutPFEntry &entry)
  {
    return std::string(entry.buf1.buf, entry.buf1.len);
  }

  // The content of buf1 of the entry with the name, or "missing"
  static std::string Read(XrdSutPFile &file, const char *name)
  {
    XrdSutPFEntry entry;
    if (file.ReadEntry(name, entry) <= 0)
      return "missing";
    return Buf1(entry);
  }

  static XrdSutPFHeader Header(XrdSutPFile &file)
  {
    XrdSutPFHeader header;
    EXPECT_GT(file.RetrieveHeader(header), 0);
    return header;
  }

  // Write 4 bytes at the offset of the file
  void Patch(off_t offset, kXR_int32 value)
  {
    int fd = open(path.c_str(), O_WRONLY);
    ASSERT_GE(fd, 0);
    ASSERT_EQ(pwrite(fd, &value, sizeof(value), offset),
              static_cast<ssize_t>(sizeof(value)));
    close(fd);
  }

  static int OpenDescriptors()
  {
    int count = 0;
    if (DIR *d = opendir("/dev/fd")) {
      while (readdir(d))
        count++;
      closedir(d);
    }
    return count;
  }

  static std::string Browse(XrdSutPFile &file)
  {
    FILE *out = tmpfile();
    EXPECT_NE(out, nullptr);
    EXPECT_EQ(file.Browse(out), 0);
    std::string text;
    rewind(out);
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), out)) > 0)
      text.append(chunk, n);
    fclose(out);
    return text;
  }

  std::string path;
};

// The layout of a file with one entry: the header of 32 bytes, the entry
// (status, count, time and 4 lengths: 24 bytes, then the buffers), and the
// index (length of name, next index, offset and size of entry: 16 bytes,
// then the name).
const off_t firstEntry = 32;
const off_t firstBuf1Length = firstEntry + 8;

} // namespace

TEST_F(PFileTest, CreateMakesFileWithEmptyHeader)
{
  XrdSutPFile file(path.c_str());
  ASSERT_TRUE(file.IsValid()) << file.LastErrStr();
  EXPECT_TRUE(fs::exists(path));
  EXPECT_STREQ(file.Name(), path.c_str());

  XrdSutPFHeader header = Header(file);
  EXPECT_STREQ(header.fileID, kDefFileID);
  EXPECT_EQ(header.version, kXrdIFVersion);
  EXPECT_EQ(header.entries, 0);
  EXPECT_EQ(header.indofs, 0);
  EXPECT_EQ(header.jnksiz, 0);
}

TEST_F(PFileTest, CreateGivesPermissionsOfMode)
{
  mode_t old = umask(022);
  XrdSutPFile file(path.c_str(), kPFEcreate, 0640);
  umask(old);
  ASSERT_TRUE(file.IsValid());
  EXPECT_EQ(fs::status(path).permissions() & fs::perms::all,
            fs::perms::owner_read | fs::perms::owner_write |
            fs::perms::group_read);
}

TEST_F(PFileTest, MissingFileWithoutCreateIsNotValid)
{
  XrdSutPFile file(path.c_str(), kPFEopen);
  EXPECT_FALSE(file.IsValid());
  EXPECT_EQ(file.LastError(), kPFErrNoFile);
  EXPECT_NE(std::string(file.LastErrStr()).find("does not exist"),
            std::string::npos) << file.LastErrStr();
}

TEST_F(PFileTest, FileWithoutNameIsNotValid)
{
  XrdSutPFile file(nullptr);
  EXPECT_FALSE(file.IsValid());
  EXPECT_EQ(file.Name(), nullptr);
}

TEST_F(PFileTest, ExistingFileIsValid)
{
  { XrdSutPFile create(path.c_str()); }
  XrdSutPFile file(path.c_str(), kPFEopen);
  EXPECT_TRUE(file.IsValid());
}

TEST_F(PFileTest, InitAttachesToOtherFile)
{
  XrdSutPFile file(path.c_str());
  std::string other = (dir / "other").string();
  EXPECT_TRUE(file.Init(other.c_str()));
  EXPECT_STREQ(file.Name(), other.c_str());
  EXPECT_TRUE(fs::exists(other));
}

TEST_F(PFileTest, NameWithXXXXXXMakesTemporaryFile)
{
  std::string pattern = (dir / "tmpXXXXXX").string();
  XrdSutPFile file(pattern.c_str());
  ASSERT_TRUE(file.IsValid());
  EXPECT_NE(std::string(file.Name()), pattern);
  EXPECT_TRUE(fs::exists(file.Name()));
}

TEST_F(PFileTest, ReadEntryGivesTheWrittenEntry)
{
  XrdSutPFile file(path.c_str());
  XrdSutPFEntry entry("alice", kPFE_crypt, 4, 1000);
  entry.buf1.SetBuf("one", 3);
  entry.buf2.SetBuf("two", 3);
  entry.buf3.SetBuf("three", 5);
  entry.buf4.SetBuf("four", 4);
  EXPECT_EQ(file.WriteEntry(entry), entry.Length());

  XrdSutPFEntry read;
  EXPECT_EQ(file.ReadEntry("alice", read), entry.Length());
  EXPECT_STREQ(read.name, "alice");
  EXPECT_EQ(read.status, kPFE_crypt);
  EXPECT_EQ(read.cnt, 4);
  EXPECT_EQ(read.mtime, 1000);
  EXPECT_EQ(Buf1(read), "one");
  EXPECT_EQ(std::string(read.buf2.buf, read.buf2.len), "two");
  EXPECT_EQ(std::string(read.buf3.buf, read.buf3.len), "three");
  EXPECT_EQ(std::string(read.buf4.buf, read.buf4.len), "four");
  EXPECT_EQ(Header(file).entries, 1);
}

TEST_F(PFileTest, ReadEntryGivesEachOfSeveralEntries)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  file.WriteEntry(Entry("b", "second"));
  file.WriteEntry(Entry("c", "third"));
  EXPECT_EQ(Read(file, "a"), "first");
  EXPECT_EQ(Read(file, "b"), "second");
  EXPECT_EQ(Read(file, "c"), "third");
  EXPECT_EQ(Header(file).entries, 3);
}

TEST_F(PFileTest, ReadEntryWithoutHashTableGivesTheEntry)
{
  { XrdSutPFile create(path.c_str()); create.WriteEntry(Entry("a", "first")); }
  XrdSutPFile file(path.c_str(), kPFEopen, 0600, false);
  file.Close();
  EXPECT_EQ(Read(file, "a"), "first");
}

TEST_F(PFileTest, ReadEntryOfMissingNameGivesZero)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  XrdSutPFEntry entry;
  EXPECT_EQ(file.ReadEntry("b", entry), 0);
  EXPECT_EQ(file.ReadEntry(nullptr, entry), -1);
}

TEST_F(PFileTest, ReadEntryWithOptionOneFindsWildcardEntry)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("host*", "any host"));
  file.WriteEntry(Entry("other", "other"));

  XrdSutPFEntry entry;
  EXPECT_EQ(file.ReadEntry("hostA", entry), 0);
  EXPECT_GT(file.ReadEntry("hostA", entry, 1), 0);
  EXPECT_STREQ(entry.name, "host*");
  EXPECT_EQ(Buf1(entry), "any host");
}

TEST_F(PFileTest, ReadEntryKeepsOpenFileOpen)
{
  XrdSutPFile file(path.c_str(), kPFEcreate | kPFEopen);
  file.WriteEntry(Entry("a", "first"));
  int before = OpenDescriptors();
  XrdSutPFEntry entry;
  file.ReadEntry("a", entry);
  EXPECT_EQ(OpenDescriptors(), before);
}

TEST_F(PFileTest, WriteEntryWithoutNameFails)
{
  XrdSutPFile file(path.c_str());
  XrdSutPFEntry entry;
  EXPECT_EQ(file.WriteEntry(entry), -1);
  EXPECT_EQ(file.LastError(), kPFErrBadInputs);
}

TEST_F(PFileTest, WriteEntryToReadOnlyOpenFileFails)
{
  XrdSutPFile file(path.c_str());
  ASSERT_GE(file.Open(0), 0);
  EXPECT_EQ(file.WriteEntry(Entry("a", "first")), -1);
  EXPECT_EQ(file.LastError(), kPFErrFileAlreadyOpen);
  file.Close();
}

TEST_F(PFileTest, UpdateOfSameSizeOverwritesEntry)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  file.WriteEntry(Entry("a", "FIRST"));
  EXPECT_EQ(Read(file, "a"), "FIRST");
  EXPECT_EQ(Header(file).entries, 1);
  EXPECT_EQ(Header(file).jnksiz, 0);
}

TEST_F(PFileTest, UpdateOfLargerSizeMovesEntry)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  file.WriteEntry(Entry("b", "second"));
  file.WriteEntry(Entry("a", "a longer first"));
  EXPECT_EQ(Read(file, "a"), "a longer first");
  EXPECT_EQ(Read(file, "b"), "second");
  EXPECT_EQ(Header(file).entries, 2);
  EXPECT_EQ(Header(file).jnksiz, 29);
}

TEST_F(PFileTest, RemoveEntryHidesTheEntry)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  file.WriteEntry(Entry("b", "second"));
  EXPECT_EQ(file.RemoveEntry("a"), 0);
  EXPECT_EQ(Read(file, "a"), "missing");
  EXPECT_EQ(Read(file, "b"), "second");
  EXPECT_EQ(Header(file).entries, 1);
  EXPECT_EQ(Header(file).jnksiz, 29);
}

TEST_F(PFileTest, RemoveEntryOfMissingNameFails)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  EXPECT_EQ(file.RemoveEntry("b"), -1);
  EXPECT_EQ(file.RemoveEntry(""), -1);
  EXPECT_EQ(Header(file).entries, 1);
}

TEST_F(PFileTest, SecondRemoveOfEntryFailsAndKeepsOtherEntries)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", std::string(64, 'a')));
  file.WriteEntry(Entry("b", "second"));
  EXPECT_EQ(file.RemoveEntry("a"), 0);
  EXPECT_EQ(file.RemoveEntry("a"), -1);
  EXPECT_EQ(Header(file).entries, 1);
  EXPECT_STREQ(Header(file).fileID, kDefFileID);
  EXPECT_EQ(Read(file, "b"), "second");
}

TEST_F(PFileTest, WriteAfterRemoveGivesNewEntry)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  file.RemoveEntry("a");
  file.WriteEntry(Entry("a", "again"));
  EXPECT_EQ(Read(file, "a"), "again");
  EXPECT_EQ(Header(file).entries, 1);
}

TEST_F(PFileTest, RemoveEntryByOffset)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  file.WriteEntry(Entry("b", "second"));
  kXR_int32 ofs = 0;
  ASSERT_EQ(file.SearchEntries("b", 0, &ofs, 1), 1);
  EXPECT_EQ(file.RemoveEntry(ofs), 0);
  EXPECT_EQ(Read(file, "b"), "missing");
  EXPECT_EQ(Read(file, "a"), "first");
  EXPECT_EQ(file.RemoveEntry(0), -1);
}

TEST_F(PFileTest, ReadEntryByOffset)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  file.WriteEntry(Entry("b", "second"));
  kXR_int32 ofs = 0;
  ASSERT_EQ(file.SearchEntries("b", 0, &ofs, 1), 1);
  XrdSutPFEntry entry;
  EXPECT_GT(file.ReadEntry(ofs, entry), 0);
  EXPECT_STREQ(entry.name, "b");
  EXPECT_EQ(Buf1(entry), "second");
  EXPECT_EQ(file.ReadEntry(0, entry), -1);
}

TEST_F(PFileTest, UpdateCountChangesTheCounter)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first", kPFE_ok, 2));
  int cnt = 0;
  EXPECT_EQ(file.UpdateCount("a", &cnt), 0);
  EXPECT_EQ(cnt, 3);
  EXPECT_EQ(file.UpdateCount("a", &cnt, 5), 0);
  EXPECT_EQ(cnt, 8);
  EXPECT_EQ(file.ReadCount("a", cnt), 0);
  EXPECT_EQ(cnt, 8);
  EXPECT_EQ(file.ResetCount("a"), 0);
  EXPECT_EQ(file.ReadCount("a", cnt), 0);
  EXPECT_EQ(cnt, 0);
}

TEST_F(PFileTest, UpdateCountWithoutHashTableChangesTheCounter)
{
  { XrdSutPFile create(path.c_str()); create.WriteEntry(Entry("a", "first")); }
  XrdSutPFile file(path.c_str(), kPFEopen, 0600, false);
  int cnt = 0;
  EXPECT_EQ(file.UpdateCount("a", &cnt), 0);
  EXPECT_EQ(cnt, 1);
}

TEST_F(PFileTest, UpdateCountOfMissingNameChangesNothing)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  int cnt = 7;
  EXPECT_EQ(file.UpdateCount("b", &cnt), 0);
  EXPECT_EQ(cnt, 7);
  EXPECT_EQ(file.UpdateCount(nullptr), -1);
}

TEST_F(PFileTest, SearchEntriesWithOptionZeroFindsPrefix)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("user1", "1"));
  file.WriteEntry(Entry("other", "2"));
  file.WriteEntry(Entry("user2", "3"));
  EXPECT_EQ(file.SearchEntries("user", 0), 2);
  EXPECT_EQ(file.SearchEntries("nobody", 0), 0);
  EXPECT_EQ(file.SearchEntries(nullptr, 0), -1);
}

TEST_F(PFileTest, SearchEntriesWithOptionOneFindsWildcardEntries)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("us*", "1"));
  file.WriteEntry(Entry("user1", "2"));
  file.WriteEntry(Entry("x*", "3"));
  EXPECT_EQ(file.SearchEntries("user1", 1), 2);
}

TEST_F(PFileTest, SearchEntriesWithOptionTwoMatchesWildcardTag)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("user1", "1"));
  file.WriteEntry(Entry("other", "2"));
  file.WriteEntry(Entry("user2", "3"));
  EXPECT_EQ(file.SearchEntries("user*", 2), 2);
}

TEST_F(PFileTest, SearchEntriesGivesAtMostTheRequestedOffsets)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("user1", "1"));
  file.WriteEntry(Entry("user2", "2"));
  file.WriteEntry(Entry("user3", "3"));
  kXR_int32 ofs[2] = {0, 0};
  EXPECT_EQ(file.SearchEntries("user", 0, ofs, 2), 2);
  EXPECT_GT(ofs[0], 0);
  EXPECT_GT(ofs[1], ofs[0]);
}

TEST_F(PFileTest, SearchSpecialEntriesCountsSpecialEntries)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "1", kPFE_special));
  file.WriteEntry(Entry("b", "2"));
  file.WriteEntry(Entry("c", "3", kPFE_special));
  EXPECT_EQ(file.SearchSpecialEntries(), 2);
  kXR_int32 ofs = 0;
  EXPECT_EQ(file.SearchSpecialEntries(&ofs, 1), 1);
  XrdSutPFEntry entry;
  file.ReadEntry(ofs, entry);
  EXPECT_STREQ(entry.name, "a");
}

TEST_F(PFileTest, TrimRemovesUnreachableBytes)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  file.WriteEntry(Entry("b", "second"));
  file.WriteEntry(Entry("c", "third"));
  file.RemoveEntry("b");
  file.WriteEntry(Entry("a", "a longer first"));
  auto before = fs::file_size(path);

  EXPECT_EQ(file.Trim(), 0);
  EXPECT_TRUE(fs::exists(path + ".bak"));
  EXPECT_EQ(fs::file_size(path + ".bak"), before);
  EXPECT_LT(fs::file_size(path), before);
  EXPECT_EQ(Header(file).jnksiz, 0);
  EXPECT_EQ(Header(file).entries, 2);
  EXPECT_EQ(Read(file, "a"), "a longer first");
  EXPECT_EQ(Read(file, "b"), "missing");
  EXPECT_EQ(Read(file, "c"), "third");
}

TEST_F(PFileTest, TrimWithBackupNameUsesTheName)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  file.WriteEntry(Entry("b", "second"));
  file.RemoveEntry("a");
  std::string backup = (dir / "backup").string();
  EXPECT_EQ(file.Trim(backup.c_str()), 0);
  EXPECT_TRUE(fs::exists(backup));
  EXPECT_EQ(Read(file, "b"), "second");
}

TEST_F(PFileTest, TrimWithoutUnreachableBytesDoesNothing)
{
  XrdSutPFile file(path.c_str());
  file.WriteEntry(Entry("a", "first"));
  EXPECT_EQ(file.Trim(), -1);
  EXPECT_FALSE(fs::exists(path + ".bak"));
}

TEST_F(PFileTest, UpdateHeaderWritesTheHeader)
{
  XrdSutPFile file(path.c_str());
  XrdSutPFHeader header("TestID", 3, 100, 200, 0, 0);
  EXPECT_EQ(file.UpdateHeader(header), XrdSutPFHeader::Length());
  XrdSutPFHeader read = Header(file);
  EXPECT_STREQ(read.fileID, "TestID");
  EXPECT_EQ(read.version, 3);
  EXPECT_EQ(read.ctime, 100);
  EXPECT_EQ(read.itime, 200);
}

TEST_F(PFileTest, HeaderKeepsOnlyEightBytesOfId)
{
  XrdSutPFHeader header("0123456789");
  EXPECT_EQ(std::string(header.fileID, kFileIDSize), "01234567");
  XrdSutPFHeader copy(header);
  EXPECT_EQ(std::string(copy.fileID, kFileIDSize), "01234567");
}

TEST_F(PFileTest, HeaderPrintShowsTheFields)
{
  XrdSutPFHeader header(kDefFileID, 1, 0, 0, 5, 28);
  testing::internal::CaptureStdout();
  header.Print();
  std::string output = testing::internal::GetCapturedStdout();
  EXPECT_NE(output.find("File ID:          XrdIF"), std::string::npos) << output;
  EXPECT_NE(output.find("entries:          5"), std::string::npos) << output;
}

TEST_F(PFileTest, BrowseShowsTheEntries)
{
  XrdSutPFile file(path.c_str());
  XrdSutPFEntry special("special", kPFE_special, 1, 1000);
  special.buf1.SetBuf("abc", 3);
  special.buf2.SetBuf("def", 3);
  file.WriteEntry(special);
  file.WriteEntry(Entry("normal", "first"));

  std::string output = Browse(file);
  EXPECT_NE(output.find("Number of Entries: 2"), std::string::npos) << output;
  EXPECT_NE(output.find("Special entries (1):"), std::string::npos) << output;
  EXPECT_NE(output.find("name:special"), std::string::npos) << output;
  EXPECT_NE(output.find("//    buf: abc: def"), std::string::npos) << output;
  EXPECT_NE(output.find("Normal entries (1):"), std::string::npos) << output;
  EXPECT_NE(output.find("st:1 cn:0  buf:5,0,0,0"), std::string::npos) << output;
  EXPECT_NE(output.find("name:normal"), std::string::npos) << output;
}

TEST_F(PFileTest, BrowseShowsProtectedSpecialEntry)
{
  XrdSutPFile file(path.c_str());
  XrdSutPFEntry special("special", kPFE_special, 0, 1000);
  special.buf1.SetBuf("secret", 6);
  file.WriteEntry(special);

  std::string output = Browse(file);
  EXPECT_NE(output.find("//    buf:6:0:0:0 (protected)"), std::string::npos)
    << output;
  EXPECT_EQ(output.find("secret"), std::string::npos) << output;
}

TEST_F(PFileTest, BrowseShowsLongSpecialEntry)
{
  XrdSutPFile file(path.c_str());
  std::string name(3000, 'n');
  std::string data(3000, 'd');
  XrdSutPFEntry special(name.c_str(), kPFE_special, 1, 1000);
  special.buf1.SetBuf(data.data(), data.size());
  special.buf2.SetBuf(data.data(), data.size());
  file.WriteEntry(special);

  std::string output = Browse(file);
  EXPECT_NE(output.find("name:" + name), std::string::npos);
  EXPECT_NE(output.find(": " + data + ": " + data), std::string::npos);
}

TEST_F(PFileTest, CopyAttachesToTheSameFile)
{
  XrdSutPFile file(path.c_str(), kPFEcreate | kPFEopen);
  file.WriteEntry(Entry("a", "first"));
  {
    XrdSutPFile copy(file);
    EXPECT_STREQ(copy.Name(), path.c_str());
    EXPECT_EQ(Read(copy, "a"), "first");
  }
  EXPECT_EQ(Read(file, "a"), "first");
}

TEST_F(PFileTest, ReadEntryRejectsNegativeBufferLength)
{
  { XrdSutPFile create(path.c_str()); create.WriteEntry(Entry("a", "first")); }
  Patch(firstBuf1Length, -5);
  XrdSutPFile file(path.c_str());
  XrdSutPFEntry entry;
  EXPECT_EQ(file.ReadEntry("a", entry), -1);
}

TEST_F(PFileTest, ReadEntryRejectsBufferLongerThanTheFile)
{
  { XrdSutPFile create(path.c_str()); create.WriteEntry(Entry("a", "first")); }
  Patch(firstBuf1Length, 0x7fffffff);
  XrdSutPFile file(path.c_str());
  XrdSutPFEntry entry;
  EXPECT_EQ(file.ReadEntry("a", entry), -1);
}

TEST_F(PFileTest, ReadEntryRejectsNameLongerThanTheFile)
{
  XrdSutPFEntry entry = Entry("a", "first");
  { XrdSutPFile create(path.c_str()); create.WriteEntry(entry); }
  Patch(firstEntry + entry.Length(), 0x7fffffff);
  XrdSutPFile file(path.c_str(), kPFEcreate, 0600, false);
  EXPECT_EQ(Read(file, "a"), "missing");
}

TEST_F(PFileTest, SearchEntriesStopsAtIndexThatPointsBack)
{
  XrdSutPFEntry entry = Entry("a", "first");
  { XrdSutPFile create(path.c_str()); create.WriteEntry(entry); }
  off_t index = firstEntry + entry.Length();
  Patch(index + 4, index);
  XrdSutPFile file(path.c_str(), kPFEcreate, 0600, false);
  EXPECT_EQ(file.SearchEntries("b", 0), -1);
}
