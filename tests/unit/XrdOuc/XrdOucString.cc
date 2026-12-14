#include "XrdOuc/XrdOucString.hh"

#include <climits>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

namespace {

// The content of a string, which can have no buffer
std::string Str(const XrdOucString &s)
{
  return s.c_str() ? std::string(s.c_str()) : std::string();
}

// Reset the block size of the allocations at the end of a test
class StringBlockSizeTest : public testing::Test {
protected:
  void TearDown() override { XrdOucString::setblksize(-1); }
};

} // namespace

// Constructors

TEST(StringTest, DefaultConstructorGivesEmptyString)
{
  XrdOucString s;
  EXPECT_EQ(s.c_str(), nullptr);
  EXPECT_EQ(s.length(), 0);
  EXPECT_EQ(s.capacity(), 0);
}

TEST(StringTest, ConstructorWithCapacityGivesEmptyString)
{
  XrdOucString s(10);
  EXPECT_EQ(s.capacity(), 11);
  EXPECT_EQ(s.length(), 0);
  EXPECT_STREQ(s.c_str(), "");
}

TEST(StringTest, ConstructorFromCharGivesOneCharacter)
{
  XrdOucString s('x');
  EXPECT_STREQ(s.c_str(), "x");
  EXPECT_EQ(s.length(), 1);
  EXPECT_EQ(s.capacity(), 2);
  EXPECT_EQ(XrdOucString('x', 5).capacity(), 6);
}

TEST(StringTest, ConstructorFromStringCopiesTheString)
{
  const char text[] = "abc";
  XrdOucString s(text);
  EXPECT_STREQ(s.c_str(), "abc");
  EXPECT_NE(s.c_str(), text);
  EXPECT_EQ(s.length(), 3);
  EXPECT_EQ(s.capacity(), 4);
}

TEST(StringTest, ConstructorFromNullGivesEmptyString)
{
  XrdOucString s(static_cast<const char *>(nullptr));
  EXPECT_EQ(s.length(), 0);
}

TEST(StringTest, ConstructorWithLengthTruncatesTheString)
{
  XrdOucString s("abcdef", 3);
  EXPECT_STREQ(s.c_str(), "abc");
  EXPECT_EQ(s.capacity(), 4);
}

TEST(StringTest, ConstructorWithLengthReadsOnlyThoseBytes)
{
  // A buffer without a null byte, in a heap block of its size
  std::unique_ptr<char[]> buffer(new char[3]);
  std::memcpy(buffer.get(), "abc", 3);
  XrdOucString s(buffer.get(), 3);
  EXPECT_STREQ(s.c_str(), "abc");
}

TEST(StringTest, CopyConstructorCopiesTheString)
{
  XrdOucString s("abc");
  XrdOucString copy(s);
  EXPECT_STREQ(copy.c_str(), "abc");
  EXPECT_NE(copy.c_str(), s.c_str());
}

TEST(StringTest, PortionConstructorCopiesTheRange)
{
  XrdOucString s("abcdef");
  EXPECT_STREQ(XrdOucString(s, 1, 3).c_str(), "bcd");
  EXPECT_STREQ(XrdOucString(s, 2).c_str(), "cdef");
  EXPECT_STREQ(XrdOucString(s, -5, 99).c_str(), "abcdef");
}

TEST(StringTest, PortionConstructorWithLengthTruncatesTheRange)
{
  XrdOucString s("abcdef");
  XrdOucString portion(s, 1, -1, 3);
  EXPECT_STREQ(portion.c_str(), "bcd");
  EXPECT_EQ(portion.capacity(), 4);
}

TEST(StringTest, PortionConstructorOfEmptyStringIsEmpty)
{
  XrdOucString s;
  EXPECT_EQ(XrdOucString(s, 0, 3).length(), 0);
}

// Access to information

TEST(StringTest, IndexOperatorGivesTheCharacter)
{
  XrdOucString s("abc");
  EXPECT_EQ(s[1], 'b');
  s[1] = 'x';
  EXPECT_STREQ(s.c_str(), "axc");
}

TEST(StringTest, IndexOperatorOfStringWithoutBufferGivesNullByte)
{
  XrdOucString s;
  EXPECT_EQ(s[0], '\0');
}

TEST(StringTest, IndexOperatorOutOfRangeAborts)
{
  XrdOucString s("abc");
  EXPECT_DEATH(s[3], "");
  EXPECT_DEATH(s[-1], "");
}

TEST(StringTest, FindCharGivesFirstPositionFromStart)
{
  XrdOucString s("abcabc");
  EXPECT_EQ(s.find('b'), 1);
  EXPECT_EQ(s.find('b', 2), 4);
  EXPECT_EQ(s.find('x'), STR_NPOS);
  EXPECT_EQ(s.find('a', 6), STR_NPOS);
}

TEST(StringTest, FindCharBackwardGivesLastPosition)
{
  XrdOucString s("abcabc");
  EXPECT_EQ(s.find('b', STR_NPOS, false), 4);
  EXPECT_EQ(s.find('b', 3, false), 1);
  EXPECT_EQ(s.rfind('a'), 3);
  EXPECT_EQ(s.rfind('x'), STR_NPOS);
}

TEST(StringTest, FindStringGivesFirstPositionFromStart)
{
  XrdOucString s("abcabc");
  EXPECT_EQ(s.find("bc"), 1);
  EXPECT_EQ(s.find("bc", 2), 4);
  EXPECT_EQ(s.find(XrdOucString("ca")), 2);
  EXPECT_EQ(s.find("c"), 2);
  EXPECT_EQ(s.find("bcd"), STR_NPOS);
  EXPECT_EQ(s.find("abc", 4), STR_NPOS);
  EXPECT_EQ(s.find(static_cast<const char *>(nullptr)), STR_NPOS);
  EXPECT_EQ(s.find("a", -1), STR_NPOS);
}

TEST(StringTest, RfindStringGivesLastPosition)
{
  XrdOucString s("abcabc");
  EXPECT_EQ(s.rfind("ab"), 3);
  EXPECT_EQ(s.rfind("ab", 2), 0);
  EXPECT_EQ(s.rfind(XrdOucString("bc")), 4);
  EXPECT_EQ(s.rfind("c"), 5);
  EXPECT_EQ(s.rfind("abcabcd"), STR_NPOS);
  EXPECT_EQ(s.rfind("xy"), STR_NPOS);
  EXPECT_EQ(s.rfind(static_cast<const char *>(nullptr)), STR_NPOS);
  EXPECT_EQ(s.rfind("ab", 99), STR_NPOS);
}

TEST(StringTest, BeginsWithComparesTheStart)
{
  XrdOucString s("abc");
  EXPECT_TRUE(s.beginswith('a'));
  EXPECT_TRUE(s.beginswith("ab"));
  EXPECT_TRUE(s.beginswith(XrdOucString("abc")));
  EXPECT_FALSE(s.beginswith('b'));
  EXPECT_FALSE(s.beginswith("bc"));
}

TEST(StringTest, EndsWithComparesTheEnd)
{
  XrdOucString s("abc");
  EXPECT_TRUE(s.endswith('c'));
  EXPECT_TRUE(s.endswith("bc"));
  EXPECT_TRUE(s.endswith(XrdOucString("abc")));
  EXPECT_FALSE(s.endswith('b'));
  EXPECT_FALSE(s.endswith("ab"));
  EXPECT_FALSE(s.endswith("xabc"));
  EXPECT_FALSE(XrdOucString().endswith('c'));
}

// matches() gives the number of characters of the pattern which are not
// wildcards, or 0 if the string does not match

TEST(StringTest, MatchesWithoutWildcardComparesTheStrings)
{
  XrdOucString s("mouse.at.home");
  EXPECT_EQ(s.matches("mouse.at.home"), 13);
  EXPECT_EQ(s.matches("mouse.at"), 0);
  EXPECT_EQ(s.matches(nullptr), 0);
  EXPECT_EQ(XrdOucString().matches("a"), 0);
}

TEST(StringTest, MatchesWithWildcardAtTheEnd)
{
  XrdOucString s("mouse.at.home");
  EXPECT_EQ(s.matches("mouse.*"), 6);
  EXPECT_EQ(s.matches("mouse.*.cinema"), 0);
}

TEST(StringTest, MatchesAnchorsThePatternAtTheStart)
{
  EXPECT_EQ(XrdOucString("xmouse.at.home").matches("mouse.*"), 0);
  EXPECT_EQ(XrdOucString("/O=x/DC=ch/DC=cern/CN=y").matches("/DC=ch/DC=cern/*"), 0);
  EXPECT_EQ(XrdOucString("xabc").matches("a*c"), 0);
}

TEST(StringTest, MatchesAnchorsThePatternAtTheEnd)
{
  EXPECT_EQ(XrdOucString("host.cern.ch").matches("*.cern.ch"), 8);
  EXPECT_EQ(XrdOucString("host.cern.ch.org").matches("*.cern.ch"), 0);
  EXPECT_EQ(XrdOucString("abcx").matches("a*c"), 0);
}

TEST(StringTest, MatchesFindsTheLastOccurrenceOfTheEnd)
{
  EXPECT_EQ(XrdOucString("abxab").matches("*ab"), 2);
  EXPECT_EQ(XrdOucString("aXbXb").matches("a*b"), 2);
}

TEST(StringTest, MatchesWithSeveralWildcards)
{
  EXPECT_EQ(XrdOucString("abc").matches("a*b*c"), 3);
  EXPECT_EQ(XrdOucString("a.b.c").matches("a*c"), 2);
  EXPECT_EQ(XrdOucString("ac").matches("a**c"), 2);
  EXPECT_EQ(XrdOucString("acb").matches("a*b*c"), 0);
}

TEST(StringTest, MatchesWithOnlyWildcardMatchesAnyString)
{
  EXPECT_EQ(XrdOucString("anything").matches("*"), 1);
}

TEST(StringTest, MatchesUsesTheGivenWildcard)
{
  EXPECT_EQ(XrdOucString("a*c").matches("a%c", '%'), 2);
  EXPECT_EQ(XrdOucString("abc").matches("a*c", '%'), 0);
}

TEST(StringTest, TokenizeGivesEachToken)
{
  XrdOucString s("a:b::c");
  XrdOucString tok;
  EXPECT_EQ(s.tokenize(tok, 0), 2);
  EXPECT_STREQ(tok.c_str(), "a");
  EXPECT_EQ(s.tokenize(tok, 2), 4);
  EXPECT_STREQ(tok.c_str(), "b");
  EXPECT_EQ(s.tokenize(tok, 4), 5);
  EXPECT_STREQ(tok.c_str(), "");
  EXPECT_EQ(s.tokenize(tok, 5), 6);
  EXPECT_STREQ(tok.c_str(), "c");
  EXPECT_EQ(s.tokenize(tok, 6), -1);
}

TEST(StringTest, TokenizeUsesTheGivenDelimiter)
{
  XrdOucString s("tok1 tok2");
  XrdOucString tok;
  EXPECT_EQ(s.tokenize(tok, 0, ' '), 5);
  EXPECT_STREQ(tok.c_str(), "tok1");
}

TEST(StringTest, TokenizeOfEmptyStringGivesNoToken)
{
  XrdOucString s;
  XrdOucString tok;
  EXPECT_EQ(s.tokenize(tok, 0), -1);
  EXPECT_EQ(XrdOucString("a").tokenize(tok, -1), -1);
}

// Modifiers

TEST(StringTest, ResizeChangesTheCapacity)
{
  XrdOucString s("abc");
  s.resize(10);
  EXPECT_EQ(s.capacity(), 11);
  EXPECT_STREQ(s.c_str(), "abc");
  s.resize(0);
  EXPECT_EQ(s.c_str(), nullptr);
  EXPECT_EQ(s.length(), 0);
}

TEST(StringTest, ResizeOfEmptyStringGivesEmptyString)
{
  XrdOucString s;
  s.resize(10);
  EXPECT_STREQ(s.c_str(), "");
}

TEST(StringTest, ResizeBelowTheLengthTruncates)
{
  XrdOucString s("abcdef");
  s.resize(2);
  EXPECT_EQ(s.capacity(), 3);
  EXPECT_EQ(s.length(), 2);
  EXPECT_STREQ(s.c_str(), "ab");
}

TEST(StringTest, AppendAddsAtTheEnd)
{
  XrdOucString s("x*");
  s.append(5);
  s.append('_');
  s.append("star");
  s.append(XrdOucString("!"));
  EXPECT_STREQ(s.c_str(), "x*5_star!");
}

TEST(StringTest, AppendToEmptyString)
{
  XrdOucString s;
  s.append("abc");
  EXPECT_STREQ(s.c_str(), "abc");
  EXPECT_EQ(s.length(), 3);
}

TEST(StringTest, AssignCopiesTheRange)
{
  XrdOucString s("old content");
  s.assign("abcdef", 1, 3);
  EXPECT_STREQ(s.c_str(), "bcd");
  s.assign(XrdOucString("abcdef"), 4);
  EXPECT_STREQ(s.c_str(), "ef");
  s.assign("abc", -3, 99);
  EXPECT_STREQ(s.c_str(), "abc");
}

TEST(StringTest, AssignOfEmptyRangeEmptiesTheString)
{
  XrdOucString s("abc");
  s.assign("abcdef", 4, 2);
  EXPECT_EQ(s.length(), 0);
  EXPECT_STREQ(s.c_str(), "");
  s.assign(static_cast<const char *>(nullptr), 0);
  EXPECT_STREQ(s.c_str(), "");
}

TEST(StringTest, AssignOfItsOwnContent)
{
  XrdOucString s("abcdef");
  s.assign(s.c_str(), 2);
  EXPECT_STREQ(s.c_str(), "cdef");
  s = s.c_str();
  EXPECT_STREQ(s.c_str(), "cdef");
}

TEST(StringTest, FormGivesTheFormattedString)
{
  XrdOucString s("old");
  EXPECT_EQ(s.form("%d-%s", 5, "x"), 3);
  EXPECT_STREQ(s.c_str(), "5-x");
  EXPECT_EQ(s.length(), 3);
}

TEST(StringTest, FormOfLongStringGivesTheFormattedString)
{
  std::string text(1000, 'a');
  XrdOucString s;
  EXPECT_EQ(s.form("%s!", text.c_str()), 1001);
  EXPECT_EQ(Str(s), text + "!");
}

TEST(StringTest, StaticFormGivesTheFormattedString)
{
  XrdOucString s("old");
  EXPECT_EQ(XrdOucString::form(s, "%s=%d", "n", 42), 4);
  EXPECT_STREQ(s.c_str(), "n=42");
  EXPECT_EQ(s.length(), 4);
}

TEST(StringTest, KeepKeepsTheRange)
{
  XrdOucString s("abcdef");
  EXPECT_EQ(s.keep(1, 2), 2);
  EXPECT_STREQ(s.c_str(), "bc");
}

TEST(StringTest, KeepWithoutSizeKeepsTheRest)
{
  XrdOucString s("abcdef");
  EXPECT_EQ(s.keep(2), 4);
  EXPECT_STREQ(s.c_str(), "cdef");
}

TEST(StringTest, KeepOfAllOrInvalidRangeChangesNothing)
{
  XrdOucString s("abcdef");
  EXPECT_EQ(s.keep(0), 6);
  EXPECT_EQ(s.keep(6), 0);
  EXPECT_EQ(s.keep(1, -1), 0);
  EXPECT_STREQ(s.c_str(), "abcdef");
}

TEST(StringTest, InsertAddsAtThePosition)
{
  XrdOucString s("forth");
  s.insert("backand", 0);
  EXPECT_STREQ(s.c_str(), "backandforth");

  XrdOucString c("pok");
  c.insert('_', 0);
  EXPECT_STREQ(c.c_str(), "_pok");

  XrdOucString i("*x");
  i.insert(5, 0);
  EXPECT_STREQ(i.c_str(), "5*x");

  XrdOucString o("ad");
  o.insert(XrdOucString("bc"), 1);
  EXPECT_STREQ(o.c_str(), "abcd");
}

TEST(StringTest, InsertWithLengthAddsOnlyThoseBytes)
{
  XrdOucString s("ab");
  s.insert("xyz", 1, 2);
  EXPECT_STREQ(s.c_str(), "axyb");
}

TEST(StringTest, InsertAtInvalidPositionAppends)
{
  XrdOucString s("ab");
  s.insert("c", 7);
  s.insert("d", -3);
  EXPECT_STREQ(s.c_str(), "abcd");
}

TEST(StringTest, InsertOfItsOwnContent)
{
  XrdOucString s("abc");
  s.insert(s.c_str(), 1);
  EXPECT_STREQ(s.c_str(), "aabcbc");
  s += s.c_str();
  EXPECT_STREQ(s.c_str(), "aabcbcaabcbc");
}

TEST(StringTest, ReplaceWithShorterString)
{
  XrdOucString s("<host>/<host>");
  EXPECT_EQ(s.replace("<host>", "h"), -10);
  EXPECT_STREQ(s.c_str(), "h/h");
}

TEST(StringTest, ReplaceWithLongerString)
{
  XrdOucString s("a.b.c");
  EXPECT_EQ(s.replace(".", "..."), 4);
  EXPECT_STREQ(s.c_str(), "a...b...c");
}

TEST(StringTest, ReplaceWithStringOfSameLength)
{
  XrdOucString s("a.b.c");
  EXPECT_EQ(s.replace(XrdOucString("."), XrdOucString("/")), 0);
  EXPECT_STREQ(s.c_str(), "a/b/c");
  EXPECT_EQ(s.replace("/", XrdOucString("|")), 0);
  EXPECT_STREQ(s.c_str(), "a|b|c");
}

TEST(StringTest, ReplaceOnlyInsideTheRange)
{
  XrdOucString s("a.b.c.d");
  EXPECT_EQ(s.replace(".", "::", 2, 4), 1);
  EXPECT_STREQ(s.c_str(), "a.b::c.d");
  EXPECT_EQ(s.replace(XrdOucString("::"), "-", 0, 4), -1);
  EXPECT_STREQ(s.c_str(), "a.b-c.d");
}

TEST(StringTest, ReplaceOfOverlappingOccurrencesStartsAtTheBeginning)
{
  // Longer and shorter replacements take the same occurrences
  XrdOucString longer("aaa");
  longer.replace("aa", "xyz");
  EXPECT_STREQ(longer.c_str(), "xyza");
  XrdOucString shorter("aaa");
  shorter.replace("aa", "x");
  EXPECT_STREQ(shorter.c_str(), "xa");
}

TEST(StringTest, ReplaceWithLongerStringKeepsOccurrenceOutsideTheRange)
{
  // The occurrence at the positions 2 and 3 ends after the range
  XrdOucString s("aaXX");
  EXPECT_EQ(s.replace("XX", "YYY", 0, 2), 0);
  EXPECT_STREQ(s.c_str(), "aaXX");
}

TEST(StringTest, ReplaceWithNullStringErases)
{
  XrdOucString s("a.b");
  EXPECT_EQ(s.replace(".", nullptr), -1);
  EXPECT_STREQ(s.c_str(), "ab");
}

TEST(StringTest, ReplaceOfNullOrEmptyStringChangesNothing)
{
  XrdOucString s("abc");
  EXPECT_EQ(s.replace(static_cast<const char *>(nullptr), "x"), 0);
  EXPECT_EQ(s.replace("", "x"), 0);
  EXPECT_EQ(s.replace("a", "x", 5), 0);
  EXPECT_STREQ(s.c_str(), "abc");
  EXPECT_EQ(XrdOucString().replace("a", "x"), 0);
}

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
  // The second "cc", at the positions 8 and 9, is not inside the range
  XrdOucString s("aabbccefccddgg");
  EXPECT_EQ(s.erase("cc", 0, 8), 2);
  EXPECT_STREQ(s.c_str(), "aabbefccddgg");
}

TEST(StringTest, EraseOfMissingStringChangesNothing)
{
  XrdOucString s("abc");
  EXPECT_EQ(s.erase(":"), 0);
  EXPECT_STREQ(s.c_str(), "abc");
}

TEST(StringTest, EraseRemovesTheBytesOfTheRange)
{
  XrdOucString s("abcdef");
  EXPECT_EQ(s.erase(1, 2), 2);
  EXPECT_STREQ(s.c_str(), "adef");
  EXPECT_EQ(s.erase(2), 2);
  EXPECT_STREQ(s.c_str(), "ad");
  EXPECT_EQ(s.erase(1, 99), 1);
  EXPECT_STREQ(s.c_str(), "a");
}

TEST(StringTest, EraseOfInvalidRangeChangesNothing)
{
  XrdOucString s("abc");
  EXPECT_EQ(s.erase(3), 0);
  EXPECT_EQ(s.erase(-1), 0);
  EXPECT_EQ(s.erase(0, -1), 0);
  EXPECT_STREQ(s.c_str(), "abc");
}

TEST(StringTest, EraseFromStartAndFromEnd)
{
  XrdOucString s("abcdef");
  EXPECT_EQ(s.erasefromstart(2), 2);
  EXPECT_STREQ(s.c_str(), "cdef");
  EXPECT_EQ(s.erasefromend(1), 1);
  EXPECT_STREQ(s.c_str(), "cde");
}

TEST(StringTest, LowerChangesTheRangeToLowerCase)
{
  XrdOucString s("ABC-DEF");
  s.lower(4);
  EXPECT_STREQ(s.c_str(), "ABC-def");
  s.lower(0, 2);
  EXPECT_STREQ(s.c_str(), "abC-def");
  s.lower(9);
  s.lower(0, -1);
  EXPECT_STREQ(s.c_str(), "abC-def");
}

TEST(StringTest, UpperChangesTheRangeToUpperCase)
{
  XrdOucString s("abc-def");
  s.upper(4);
  EXPECT_STREQ(s.c_str(), "abc-DEF");
  s.upper(1, 1);
  EXPECT_STREQ(s.c_str(), "aBc-DEF");
  s.upper(9);
  s.upper(0, -1);
  EXPECT_STREQ(s.c_str(), "aBc-DEF");
}

TEST(StringTest, HardresetClearsTheBytes)
{
  XrdOucString s("secret");
  const char *buffer = s.c_str();
  s.hardreset();
  EXPECT_EQ(s.length(), 0);
  EXPECT_EQ(s.c_str(), buffer);
  EXPECT_EQ(std::string(buffer, 6), std::string(6, '\0'));
}

TEST(StringTest, ResetSetsTheRangeToTheCharacter)
{
  XrdOucString s("abc");
  s.reset('x', 1, 1);
  EXPECT_STREQ(s.c_str(), "axc");
  EXPECT_EQ(s.length(), 3);
}

TEST(StringTest, ResetAfterTheEndExtendsTheString)
{
  XrdOucString s(10);
  s = "ab";
  s.reset('x', 2, 3);
  EXPECT_STREQ(s.c_str(), "abxx");
  EXPECT_EQ(s.length(), 4);
}

TEST(StringTest, ResetOfStringWithoutBufferDoesNothing)
{
  XrdOucString s;
  s.reset('x');
  EXPECT_EQ(s.c_str(), nullptr);
  EXPECT_EQ(s.length(), 0);
}

TEST(StringTest, ResetWithNullCharacterClearsTheString)
{
  XrdOucString s("secret");
  s.reset('\0');
  EXPECT_EQ(s.length(), 0);
  EXPECT_STREQ(s.c_str(), "");
}

TEST(StringTest, ResetOfWholeBufferKeepsTheNullByte)
{
  XrdOucString s("abc");
  s.reset('x');
  EXPECT_STREQ(s.c_str(), "xxx");
  EXPECT_EQ(s.length(), 3);
}

TEST(StringTest, SetbufferAdoptsTheBuffer)
{
  XrdOucString s("old");
  char *buffer = static_cast<char *>(malloc(16));
  strcpy(buffer, "hello");
  s.setbuffer(buffer);
  EXPECT_STREQ(s.c_str(), "hello");
  EXPECT_EQ(s.length(), 5);
  EXPECT_EQ(s.capacity(), 6);
  s.setbuffer(nullptr);
  EXPECT_EQ(s.c_str(), nullptr);
}

// Operators

TEST(StringTest, AssignmentOperators)
{
  XrdOucString s;
  s = 42;
  EXPECT_STREQ(s.c_str(), "42");
  s = 'c';
  EXPECT_STREQ(s.c_str(), "c");
  s = "text";
  EXPECT_STREQ(s.c_str(), "text");
  s = XrdOucString("other");
  EXPECT_STREQ(s.c_str(), "other");
}

TEST(StringTest, AdditionOperatorsGiveNewString)
{
  const XrdOucString s("ab");
  EXPECT_STREQ((s + 1).c_str(), "ab1");
  EXPECT_STREQ((s + 'c').c_str(), "abc");
  EXPECT_STREQ((s + "cd").c_str(), "abcd");
  EXPECT_STREQ((s + static_cast<const char *>(nullptr)).c_str(), "ab");
  EXPECT_STREQ((s + XrdOucString("ef")).c_str(), "abef");
  EXPECT_STREQ((s + XrdOucString()).c_str(), "ab");
  EXPECT_STREQ(("x" + s).c_str(), "xab");
  EXPECT_STREQ(('y' + s).c_str(), "yab");
  EXPECT_STREQ((7 + s).c_str(), "7ab");
  EXPECT_STREQ(s.c_str(), "ab");
}

TEST(StringTest, AddAssignmentOperatorsAppend)
{
  XrdOucString s("a");
  s += 1;
  s += 'b';
  s += "cd";
  s += static_cast<const char *>(nullptr);
  s += XrdOucString("ef");
  s += XrdOucString();
  EXPECT_STREQ(s.c_str(), "a1bcdef");
}

TEST(StringTest, EqualityOperators)
{
  XrdOucString s("42");
  EXPECT_TRUE(s == 42);
  EXPECT_TRUE(s == "42");
  EXPECT_TRUE(s == XrdOucString("42"));
  EXPECT_FALSE(s == 4);
  EXPECT_FALSE(s == "4");
  EXPECT_FALSE(s == static_cast<const char *>(nullptr));
  EXPECT_FALSE(s == '4');
  EXPECT_TRUE(XrdOucString("4") == '4');
  EXPECT_TRUE(s != 43);
  EXPECT_TRUE(s != "43");
  EXPECT_TRUE(s != 'x');
  EXPECT_TRUE(s != XrdOucString("43"));
}

TEST(StringTest, EmptyStringsAreEqual)
{
  XrdOucString empty;
  EXPECT_TRUE(empty == "");
  EXPECT_TRUE(empty == XrdOucString());
  EXPECT_TRUE(XrdOucString("") == empty);
  EXPECT_FALSE(empty == 'a');
}

TEST(StringTest, StreamOperatorPrintsTheString)
{
  std::ostringstream out;
  out << XrdOucString("abc") << "|" << XrdOucString();
  EXPECT_EQ(out.str(), "abc|");
}

// Numbers

TEST(StringTest, IsDigitChecksTheRange)
{
  EXPECT_TRUE(XrdOucString("123").isdigit());
  EXPECT_TRUE(XrdOucString("-12").isdigit());
  EXPECT_FALSE(XrdOucString("1a").isdigit());
  EXPECT_FALSE(XrdOucString().isdigit());
  EXPECT_TRUE(XrdOucString("a12").isdigit(1));
  EXPECT_TRUE(XrdOucString("12a").isdigit(0, 1));
}

TEST(StringTest, IsDigitRejectsLoneMinusSign)
{
  EXPECT_FALSE(XrdOucString("-").isdigit());
  EXPECT_FALSE(XrdOucString("a-").isdigit(1));
}

TEST(StringTest, IsDigitStopsAtTheEndOfTheString)
{
  EXPECT_TRUE(XrdOucString("12").isdigit(0, 10));
}

TEST(StringTest, AtoiGivesTheNumberOfTheRange)
{
  EXPECT_EQ(XrdOucString("123").atoi(), 123);
  EXPECT_EQ(XrdOucString("-42").atoi(), -42);
  EXPECT_EQ(XrdOucString("91234").atoi(1, 2), 12);
  EXPECT_EQ(XrdOucString("12").atoi(0, 10), 12);
}

TEST(StringTest, AtoiOfOtherCharactersGivesMaximum)
{
  EXPECT_EQ(XrdOucString("abc").atoi(), LONG_MAX);
  EXPECT_EQ(XrdOucString().atoi(), LONG_MAX);
}

TEST_F(StringBlockSizeTest, BlockSizeRoundsTheCapacity)
{
  XrdOucString::setblksize(16);
  EXPECT_EQ(XrdOucString::getblksize(), 16);
  XrdOucString s("abc");
  EXPECT_EQ(s.capacity(), 16);
  s.append(std::string(20, 'x').c_str());
  EXPECT_EQ(s.capacity(), 32);
  EXPECT_EQ(s.length(), 23);
}
