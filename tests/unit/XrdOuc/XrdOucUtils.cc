#undef NDEBUG

#include "XrdOuc/XrdOucString.hh"
#include "XrdOuc/XrdOucJson.hh"
#include "XrdOuc/XrdOucUtils.hh"
#include "XrdOuc/XrdOucTUtils.hh"
#include "XrdOuc/XrdOucPrivateUtils.hh"

#include <array>
#include <cstring>
#include <map>
#include <string>
#include <stdexcept>
#include <unordered_set>

#include <gtest/gtest.h>

#include <grp.h>
#include <pwd.h>

TEST(UtilsTest, JoinUrlAddsOneSlashBetweenParts)
{
  EXPECT_EQ(XrdOucUtils::JoinUrl("https://example.org", "/api/v1"),
            "https://example.org/api/v1");
  EXPECT_EQ(XrdOucUtils::JoinUrl("https://example.org/", "///api/v1"),
            "https://example.org/api/v1");
  EXPECT_EQ(XrdOucUtils::JoinUrl("https://example.org", "api/v1"),
            "https://example.org/api/v1");
  EXPECT_EQ(XrdOucUtils::JoinUrl("", "/api/v1"), "/api/v1");
  EXPECT_EQ(XrdOucUtils::JoinUrl("https://example.org", ""),
            "https://example.org");
}

TEST(UtilsTest, NormalizePathMergesRepeatedSlashes)
{
  EXPECT_EQ(XrdOucUtils::NormalizePath("/foo/bar"), "/foo/bar");
  EXPECT_EQ(XrdOucUtils::NormalizePath("//foo////bar"), "/foo/bar");
  EXPECT_EQ(XrdOucUtils::NormalizePath("///"), "/");
  EXPECT_EQ(XrdOucUtils::NormalizePath("/foo/bar/"), "/foo/bar/");
  EXPECT_EQ(XrdOucUtils::NormalizePath("/foo/baz//../bar"),
            "/foo/baz/../bar");
  EXPECT_EQ(XrdOucUtils::NormalizePath("/foo/./bar"), "/foo/./bar");
  EXPECT_EQ(XrdOucUtils::NormalizePath(""), "");
}

TEST(UtilsTest, ToUint8ParsesZeroTo255AndThrowsOnOtherInput)
{
  EXPECT_EQ(XrdOucUtils::touint8_t("0"), 0);
  EXPECT_EQ(XrdOucUtils::touint8_t("255"), 255);
  EXPECT_THROW(XrdOucUtils::touint8_t("1x"), std::invalid_argument);
  EXPECT_THROW(XrdOucUtils::touint8_t("256"), std::out_of_range);
}

/* String we replace token values with */
static const std::string redacted = "REDACTED";

/*
 * These checks are meant to ensure tokens as described in sections below are
 * not leaked into the output of either the server or the client in log lines.
 *
 * Access Token Types:   https://datatracker.ietf.org/doc/html/rfc6749#section-7.1
 * Authorization Header: https://datatracker.ietf.org/doc/html/rfc6750#section-2.1
 *
 */

static const std::string token_prefixes[] = {
  "",
  "Bearer",
  "Bearer ",
  "Bearer%20",
  "Bearertoken",
  "Bearertoken ",
  "Bearer token",
  "Bearer token ",
  "Bearer%20token",
  "Bearer%20token%20",
};

static const std::string tokens[] = {
  /* short tokens */
  "my_secret_token",
  "my.secret.token/with~special+chars==",

  /* macaroon */
  "MDAxY2xvY2F0aW9uIE9wdGlvbmFsLmVtcHR5CjAwMThpZGVudGlmaWVyIGh"
  "sQ0kremlRCjAwMTVjaWQgaWlkOnBGTTA1MnJTCjAwMjFjaWQgaWQ6MjAwMj"
  "sxMDAxLDIwMDIsMDtwzXVsCjAwMjhjaWQgYmVmb3JlOjIwMTktMDQtMTdUM"
  "Dk6NTE6MjIuODQwWgowMDE5Y2lkIGhvbWU6L1VzZXJzL3BhdWwKMDAyZnNp"
  "Z25hdHVyZSCT6Lea6oBIEpiF2KOsZ1FQvLeoXve_a3q38TZTBWhM1Qo",

  /* eos token */
  "zteos64:MDAwMDAyMGN4nON6z8jFXFReIbBj16edbBqMRmL6qfnF-snJiWlplfoZJSUF8SWpxSX6F"
  "oxeKqlmhiapqWZGuonGpkm6hoapaboW5iaWummJhmbGqaamKZaJqUHzGaPdijIV_PLLFAxNgcjK0M"
  "TK0EzByMDIJFahNDPFyiC6KD-_JFYhHYldkpmSmldiBeLoGRuYmBobW1iZGJs65OQnJ-Zk5BeXKOQ"
  "l5qaC5RVS8qwUCoryS6xK8zIrFBILCqwUQCqsEGpT8nMTM_MgAhC2QnpqvpVCcWlKvpWhkIKUmL3V"
  "4wPOwTNXqXcybNGTYjp9eOrjQr",

  /* encoded eos token */
  "zteos64%3AMDAwMDAyMGN4nON6z8jFXFReIbBj16edbBqMRmL6qfnF-snJiWlplfoZJSUF8SWpxSX6F"
  "oxeKqlmhiapqWZGuonGpkm6hoapaboW5iaWummJhmbGqaamKZaJqUHzGaPdijIV_PLLFAxNgcjK0M"
  "TK0EzByMDIJFahNDPFyiC6KD-_JFYhHYldkpmSmldiBeLoGRuYmBobW1iZGJs65OQnJ-Zk5BeXKOQ"
  "l5qaC5RVS8qwUCoryS6xK8zIrFBILCqwUQCqsEGpT8nMTM_MgAhC2QnpqvpVCcWlKvpWhkIKUmL3V"
  "4wPOwTNXqXcybNGTYjp9eOrjQr",

  /* demo scitoken */
  "eyJhbGciOiJSUzI1NiIsImtpZCI6ImtleS1yczI1NiIsInR5cCI6IkpXVCJ9.eyJ2ZXIiOiJzY2l0"
  "b2tlbjoyLjAiLCJhdWQiOiJodHRwczovL2RlbW8uc2NpdG9rZW5zLm9yZyIsImlzcyI6Imh0dHBzO"
  "i8vZGVtby5zY2l0b2tlbnMub3JnIiwiZXhwIjoxNzMwODk3NTU1LCJpYXQiOjE3MzA4OTY5NTUsIm"
  "5iZiI6MTczMDg5Njk1NSwianRpIjoiYzUxOTM0OWEtMzRlMi00MTg2LTljMTMtNDU3Njk1ZjQwNTk"
  "3In0.q0aLuqK8BpI7FqPw7VJYym2B3SLyYiU_7xH_y_dD-jmdOUuH8pySgvsCzlrKcqgVY6-E8ggq"
  "fM09HqAMJCe5MRiOpZj34D8zSU3kgTC8bh9fjy6sYgTwnmzkCGXO5xdf_H7Xw1VO2eVOPJUHtsmc7"
  "pa6_geLmHiJvSthKgd9XceRyQ5R8q9T5E03LsAmks4rhTC1dJaCGB2EUguKxXhos2dBk09MhPQOB7"
  "jvQKFPXu9tdJb7eWNMPETxnWTJF7kn5zKIs1by2bcHtpdEpOIQ3qfGZhThzUeZ9NZC0FXsyKhoKoJ"
  "EAkevGtNbs72NqZr3scxVUj_zHK6QIWe2UI7dKg",

  /* malicious "tokens" */
  std::string(65536, 'X'),
  std::string(65536, '.'),
};

static const std::string plain_urls[] = {
  /* empty URL */
  "",

  /* some realistic URLs */
  "root://eos.cern.ch//eos/",
  "https://my.cdash.org/index.php?project=XRootD",
  "https://gcc.gnu.org/bugzilla/show_bug.cgi?id=86164",
  "https://zoom.us/j/6215903872?pwd=MzErQXJNXXXXX.RsS2VLSVgzVmtrdz09&omn=62242940660#success",
  "https://p0@F4HP7QL65F.local:61631//first/namespace/token_gen/test1171569942?&timeout=9.5s",
  "root://localhost:10940//data/cb4aacf1-6f28-42f2-b68a-90a73460f424.dat?xrdcl.requuid=26dab270-6d8a-43b1-8ebc-befb372c0d60",

  /* malicious "URLs" */
  std::string(65536, 'A'),
  std::string(65536, '.'),
  std::string(65536, '&'),
  std::string(65536, ' '),
};

static const std::string authz_strings[] = {
  "authz=REDACTED",
  " authz=REDACTED ",
  " 'authz=REDACTED' ",
  " \"authz=REDACTED\" ",
  "authz=REDACTED&scitag.flow=144&test=abcd",
  "scitag.flow=144&authz=REDACTED&test=abcd",
  "scitag.flow=144&test=abcd&authz=REDACTED",
  "authz=REDACTED&test=test2&authz=REDACTED",
  "authz=REDACTED&test=test2&authz=REDACTED&authz=REDACTED&test=test2&authz=REDACTED",
  "/path/test.txt?scitag.flow=44&authz=REDACTED done close.",
  "/path/test.txt?authz=REDACTED&scitag.flow=44 done close.",
  "(message: kXR_stat (path: /tmp/xrootd/public/foo?authz=REDACTED&pelican.timeout=3s, flags: none) ).",
  "(message: kXR_stat (path: /tmp/xrootd/public/foo?pelican.timeout=3s&authz=REDACTED, flags: none) ).",
  "Appended header field to opaque info: 'authz=REDACTED'",
  "Processing source entry: /etc/passwd, target file: root://localhost:1094//tmp/passwd?authz=REDACTED",
  "240919 08:11:07 20995 unknown.3:33@[::1] Pss_Stat: url=pelican://p0@F4HP7QL65F.local:" /* no comma! */
  "61631//first/namespace/token_gen/test1171569942?&authz=REDACTED&pelican.timeout=9.5s"
};

static const std::unordered_set<std::string> strip_authz_cgi_keys = {"authz"};

static const std::string authz_headers[] = {
  "authorization:REDACTED",
  "authorization :REDACTED",
  "authorization : REDACTED",
  "Authorization:REDACTED",
  "Authorization: REDACTED",
  "Authorization :REDACTED",
  "Authorization : REDACTED",
  "Authorization REDACTED",
  "Authorization  REDACTED",
  "Authorization\t REDACTED",
  "transferHeaderauthorization: REDACTED",
  "transferHeaderauthorization :REDACTED",
  "transferHeaderauthorization : REDACTED",
  "TransferHeaderAuthorization: REDACTED",
  "TransferHeaderAuthorization :REDACTED",
  "TransferHeaderAuthorization : REDACTED",
  "WWW-Authenticate: REDACTED",
  "Proxy-Authenticate: REDACTED",
  "WWW-Authenticate : REDACTED",
  "Proxy-Authenticate : REDACTED",
};

/* Check that plain URLs not containing a token remain intact */

TEST(UtilsTest, ObfuscateAuthKeepsUrlsWithoutTokensIntact)
{
  for (std::string str : plain_urls)
    ASSERT_EQ(str, obfuscateAuth(str));
}

/* Check URLs with an empty token as a special case. This is needed
 * because in the case an empty token is provided with prefix "Bearer ",
 * that is, containing a space at the end, a word from the actual output
 * will be redacted as if it were the value of the token.
 *
 * Example:
 *   "/test.txt?scitag.flow=44&authz=Bearer done close."
 * Becomes:
 *   "/test.txt?scitag.flow=44&authz=REDACTED close."
 *
 * In this special case, whenever the prefix ends with a space, we check
 * only that the word "REDACTED" appears in the output.
 */

TEST(UtilsTest, ObfuscateAuthRedactsAnEmptyAuthzToken)
{
  for (std::string authz : authz_strings) {
    for (std::string prefix : token_prefixes) {
      std::string str = authz;

      size_t pos = 0;
      while ((pos = str.find(redacted, pos)) != std::string::npos)
        str = str.replace(pos, redacted.size(), prefix);

      std::string obfuscated_str = obfuscateAuth(str);

      /* Assert that we do find the word "REDACTED" in the output */
      ASSERT_TRUE(obfuscated_str.find(redacted) != std::string::npos);

      /* Skip input/output equality check since when prefix ends with a
       * space, or input contains "REDACTED " with a space, an extra word
       * will be consumed as if it were the token value. */
    }
  }
}

TEST(UtilsTest, ObfuscateAuthRedactsTheAuthzTokenInCgi)
{
  size_t pos = 0;
  for (std::string authz : authz_strings) {
    for (std::string prefix : token_prefixes) {
      for (std::string token : tokens) {
        std::string str = authz;

        pos = 0;
        /* Replace all "REDACTED" strings with a token value in the test string */
        while ((pos = str.find(redacted, pos)) != std::string::npos)
          str = str.replace(pos, redacted.size(), prefix + token);

        /* Call obfuscateAuth(str) to redact token values */
        std::string obfuscated_str = obfuscateAuth(str);

        pos = 0;
        /* Replace all token values back with "REDACTED" in the test string */
        while ((pos = str.find(token, pos)) != std::string::npos)
          str = str.replace(pos, token.size(), redacted);

        /* Assert that we do not find the token value in the output */
        ASSERT_TRUE(obfuscated_str.find(token) == std::string::npos)
          << "\ntoken = '" << token << "'\n str = '" << obfuscated_str << "'" << std::endl;

        /* Assert that we do find the word "REDACTED" in the output */
        ASSERT_TRUE(obfuscated_str.find(redacted) != std::string::npos);

        /* Assert that we get back the original string after redaction */
        ASSERT_EQ(str, obfuscated_str);
      }
    }
  }
}

TEST(UtilsTest, StripCgiRemovesTheAuthzKeyAndItsValue)
{
  size_t pos = 0;
  for (std::string authz : authz_strings) {
    for (std::string prefix : token_prefixes) {
      for (std::string token : tokens) {
        std::string str = authz;

        pos = 0;
        /* Replace all "REDACTED" strings with a token value in the test string */
        while ((pos = str.find(redacted, pos)) != std::string::npos)
          str = str.replace(pos, redacted.size(), prefix + token);

        /* Check also with XrdOucString */
        XrdOucString ostr = str.c_str();

        /* Erase all "authz=REDACTED" from input strings */
        while ((pos = authz.find("authz=REDACTED")) != std::string::npos)
          authz.erase(pos, 14 /* strlen("authz=REDACTED") */);

        /* Remove ?& in case authz was the first element */
        if ((pos = authz.find("?&")) != std::string::npos)
          authz.erase(pos + 1, 1);

        /* If authz was the only query parameter, avoid leaving a dangling '?' */
        if (!authz.empty() && authz.back() == '?')
          authz.pop_back();

        stripCgi(str, strip_authz_cgi_keys);

        /* Assert that we do not find "authz=" in the output */
        ASSERT_TRUE(str.find("authz=") == std::string::npos)
          << "str = '" << str << "'" << std::endl;

        /* Assert that we do not find the token value in the output */
        ASSERT_TRUE(str.find(token) == std::string::npos)
          << "\ntoken = '" << token << "'\n str = '" << str << "'" << std::endl;

        /* Assert that we get the expected string after stripping */
        ASSERT_EQ(str, authz)
          << "\nref = '" << authz << "'\nstr = '" << str << "'" << std::endl;

        stripCgi(ostr, strip_authz_cgi_keys);

        /* Assert that we do not find "authz=" in the output */
        ASSERT_TRUE(ostr.find("authz=") == STR_NPOS)
          << "str = '" << ostr << "'" << std::endl;

        /* Assert that we do not find the token value in the output */
        ASSERT_TRUE(ostr.find(token.c_str()) == STR_NPOS)
          << "str = '" << ostr << "'" << std::endl;

        /* Assert that we get the expected string after stripping */
        ASSERT_STREQ(ostr.c_str(), authz.c_str())
          << "\nref = '" << authz << "'\nstr = '" << ostr << "'" << std::endl;
      }
    }
  }
}

TEST(UtilsTest, ObfuscateAuthRedactsTheTokenInAuthHeaders)
{
  size_t pos = 0;
  for (std::string header : authz_headers) {
    for (std::string prefix : token_prefixes) {
      for (std::string token : tokens) {
        std::string str = header;

        pos = 0;
        /* replace all "REDACTED" strings with a token value in the test string */
        while ((pos = str.find(redacted, pos)) != std::string::npos)
          str = str.replace(pos, redacted.size(), prefix + token);

        /* Call obfuscateAuth(str) to redact token values */
        std::string obfuscated_str = obfuscateAuth(str);

        pos = 0;
        /* Replace all token values back with "REDACTED" in the test string */
        while ((pos = str.find(token, pos)) != std::string::npos)
          str = str.replace(pos, token.size(), redacted);

        /* Assert that we do not find the token value in the output */
        ASSERT_TRUE(obfuscated_str.find(token) == std::string::npos)
          << "\ntoken = '" << token << "'\n str = '" << obfuscated_str << "'" << std::endl;

        /* Assert that we do find the word "REDACTED" in the output */
        ASSERT_TRUE(obfuscated_str.find(redacted) != std::string::npos);

        /* Assert that we get back the original string after redaction */
        ASSERT_EQ(str, obfuscated_str);
      }
    }
  }
}

TEST(UtilsTest, CaseInsensitiveFindIgnoresTheCaseOfTheKey) {
  {
    std::map<std::string, std::string> map;
    ASSERT_EQ(map.end(), XrdOucTUtils::caseInsensitiveFind(map, "test"));
  }
  {
    std::map<std::string, std::string> map { {"test","lowercase"}, {"TEST2","uppercase"},{"AnotherTest", "UpperCamelCase"}};

    ASSERT_EQ("lowercase", XrdOucTUtils::caseInsensitiveFind(map, "test")->second);
    ASSERT_EQ("uppercase", XrdOucTUtils::caseInsensitiveFind(map, "test2")->second);
    ASSERT_EQ("UpperCamelCase", XrdOucTUtils::caseInsensitiveFind(map, "anothertest")->second);
    map[""] = "empty";
    ASSERT_EQ("empty", XrdOucTUtils::caseInsensitiveFind(map, "")->second);
  }
}

TEST(UtilsTest, Hex2binDecodesHexDigitsAndRejectsBadInput)
{
  struct testcase {
    const char *input;
    const char *output;
    int result;
  };

  constexpr struct testcase testcases[] = {
    /* good inputs */
    { "01", "\x01", 1 },
    { "ff", "\xff", 1 },
    { "FF", "\xFF", 1 },
    { "0123456789", "\x01\x23\x45\x67\x89", 5 },
    { "aabbccddee", "\xaa\xbb\xcc\xdd\xee", 5 },
    { "ff000000ff", "\xff\x00\x00\x00\xff", 5 },
    { "0a1b2c  3d4e", "\x0a\x1b\x2c", 3 }, // stop at a space
    { "aabbcc\nddee", "\xaa\xbb\xcc", 3 }, // stop at newline
    { "0123456789abcdef", "\x01\x23\x45\x67\x89\xab\xcd\xef", 8 }, // max size
    { "0123456789ABCDEF", "\x01\x23\x45\x67\x89\xab\xcd\xef", 8 }, // uppercase
    /* bad inputs */
    {  "" , "", -EINVAL }, // empty input
    { "XX", "", -EINVAL }, // X not allowed
    { "0X", "", -EINVAL }, // X not allowed, but in second place
    { "FX", "", -EINVAL }, // X in second place, with first place >10
    { "aa:bb:cc", "", -EINVAL }, // illegal characters
    { "123456789", "", -EINVAL }, // odd number of characters
    { "0123456789abcdefAB", "", -EOVERFLOW } // input one byte too long
  };

  for (auto& t : testcases) {
    char output[8] = "";
    int len = XrdOucUtils::hex2bin(t.input, output, sizeof(output));

    ASSERT_EQ(t.result, len) << t.input;

    if (len > 0) {
      for (int i = 0; i < len; i++) {
        ASSERT_EQ(t.output[i], output[i]) << t.input;
      }
    }
  }
}

static const std::map<uint64_t,std::string> size_to_human = {
  {0,"0"},
  {1,"1"},
  {1023,"1023"},
  {1024,"1.0K"},
  {1073741845,"1.1G"},
  {1573741845,"1.5G"},
  {10ULL*1024ULL,"10K"},
  {11ULL * 1024ULL * 1024ULL + 1ULL,"12M"},
  {1088576,"1.1M"}
};


TEST(UtilsTest, GenHumanSizeFormatsBytesWithBinaryUnits) {
  for (const auto & sizeToHuman: size_to_human) {
    ASSERT_EQ(sizeToHuman.second,XrdOucUtils::genHumanSize(sizeToHuman.first,1024));
  }
}

// Table of splitHostCgi cases: each row is { input, expected host, expected
// cgi }.  The cgi keeps its leading '?'; it is empty when the input has no '?'
// and the split is always made at the first '?'.
struct splitHostCgiCase {
  const char *input;
  const char *expectedHost;
  const char *expectedCgi;
};

static const std::array split_host_cgi_cases = {
  splitHostCgiCase{ "data.example.org?tpc.key=test", "data.example.org", "?tpc.key=test" },
  splitHostCgiCase{ "data.example.org",              "data.example.org", ""              },
  splitHostCgiCase{ "data.example.org?",             "data.example.org", "?"             },
  splitHostCgiCase{ "data.example.org?a?b",          "data.example.org", "?a?b"          },
  splitHostCgiCase{ "?cgi-only",                     "",                 "?cgi-only"     },
  splitHostCgiCase{ "",                              "",                 ""              }
};

TEST(UtilsTest, SplitHostCgiSplitsAtTheFirstQuestionMark) {
  for (const auto & t : split_host_cgi_cases) {
    std::string host;
    std::string cgi;
    splitHostCgi(t.input, host, cgi);
    ASSERT_EQ(t.expectedHost, host) << t.input;
    ASSERT_EQ(t.expectedCgi,  cgi)  << t.input;
  }
}

// The path checks of a native request, which the HTTP third-party-copy
// handler also applies before it opens a local file

TEST(UtilsTest, RpCheckSplitsAtTheFirstQuestionMark)
{
  char path[] = "/data/file?a=1?b=2";
  char *opaque;
  EXPECT_FALSE(XrdOucUtils::rpCheck(path, &opaque));
  EXPECT_STREQ(path, "/data/file");
  EXPECT_STREQ(opaque, "a=1?b=2");
}

TEST(UtilsTest, RpCheckGivesNoOpaquePartForAnEmptyOne)
{
  char path[] = "/data/file?";
  char *opaque;
  EXPECT_FALSE(XrdOucUtils::rpCheck(path, &opaque));
  EXPECT_EQ(opaque, nullptr);
}

TEST(UtilsTest, RpCheckFindsADotDotComponent)
{
  char inside[] = "/data/dir/../file", last[] = "/data/..";
  char *opaque;
  EXPECT_TRUE(XrdOucUtils::rpCheck(inside, &opaque));
  EXPECT_TRUE(XrdOucUtils::rpCheck(last, &opaque));
}

TEST(UtilsTest, RpCheckAcceptsANameThatStartsWithDotDot)
{
  char path[] = "/data/..file";
  char *opaque;
  EXPECT_FALSE(XrdOucUtils::rpCheck(path, &opaque));
}

TEST(UtilsTest, SquashRemovesDuplicateSlashesAndDotComponents)
{
  char path[] = "/./data//./private///file";
  EXPECT_EQ(XrdOucUtils::Squash(path), strlen("/data/private/file"));
  EXPECT_STREQ(path, "/data/private/file");
}

TEST(UtilsTest, SquashKeepsAPathThatIsNotAbsolute)
{
  char path[] = "data//file";
  EXPECT_EQ(XrdOucUtils::Squash(path), strlen("data//file"));
  EXPECT_STREQ(path, "data//file");
}

// The exports "/data" and "/store/user", with the prefix rule of
// XrdXrootdXPath::Validate. The check records the path and the length that
// it gets, and returns 1 for an exported path.
struct Exports {
  std::string checked;
  int Validate(const char *path, int plen)
  {
    checked.assign(path, plen);
    for (const char *e : {"/data", "/store/user"})
      if (plen >= int(strlen(e)) && !strncmp(path, e, strlen(e))) return 1;
    return 0;
  }
};

// The normalized path, or "refused"
static std::string Checked(std::string path)
{
  Exports exports;
  auto validate = [&exports](const char *p, int l) { return exports.Validate(p, l); };
  return XrdOucUtils::CheckExportPath(path, validate) ? path : "refused";
}

TEST(UtilsTest, CheckExportPathKeepsAPathInsideAnExport)
{
  EXPECT_EQ(Checked("/store/user/file"), "/store/user/file");
}

TEST(UtilsTest, CheckExportPathKeepsTheSlashAtTheEnd)
{
  EXPECT_EQ(Checked("/data/dir/"), "/data/dir/");
}

TEST(UtilsTest, CheckExportPathRemovesDuplicateSlashesAndDotComponents)
{
  EXPECT_EQ(Checked("/./data//./private/file"), "/data/private/file");
}

TEST(UtilsTest, CheckExportPathRemovesTheOpaquePart)
{
  EXPECT_EQ(Checked("/data/file?a=1&b=2"), "/data/file");
}

TEST(UtilsTest, CheckExportPathIgnoresDotDotInTheOpaquePart)
{
  EXPECT_EQ(Checked("/data?/../etc"), "/data");
}

// A path with duplicate slashes must not escape the prefix rule
TEST(UtilsTest, CheckExportPathChecksTheNormalizedPath)
{
  Exports exports;
  std::string path = "//etc/./passwd?a=1";
  auto validate = [&exports](const char *p, int l) { return exports.Validate(p, l); };
  EXPECT_EQ(XrdOucUtils::CheckExportPath(path, validate), 0);
  EXPECT_EQ(exports.checked, "/etc/passwd");
}

TEST(UtilsTest, CheckExportPathReturnsTheResultOfTheCheck)
{
  std::string path = "/data/file";
  EXPECT_EQ(XrdOucUtils::CheckExportPath(path, [](const char *, int) { return 5; }), 5);
}

TEST(UtilsTest, CheckExportPathRefusesAPathOutsideTheExports)
{
  EXPECT_EQ(Checked("/etc/passwd"), "refused");
}

TEST(UtilsTest, CheckExportPathRefusesADotDotComponent)
{
  EXPECT_EQ(Checked("/data/../etc/passwd"), "refused");
  EXPECT_EQ(Checked("/data/dir/../file"), "refused");
}

// A decoded "%3F" in an HTTP request path is a '?'; it must not hide a ".."
TEST(UtilsTest, CheckExportPathRefusesADotDotComponentBeforeTheOpaquePart)
{
  EXPECT_EQ(Checked("/data/..?"), "refused");
}

// The export check does not run for a path that the path checks refuse
TEST(UtilsTest, CheckExportPathRefusesADotDotComponentInsideAnExport)
{
  bool called = false;
  std::string path = "/data/dir/../file";
  auto validate = [&called](const char *, int) { called = true; return 1; };
  EXPECT_EQ(XrdOucUtils::CheckExportPath(path, validate), 0);
  EXPECT_FALSE(called);
}

TEST(UtilsTest, CheckExportPathRefusesAPathThatIsNotAbsolute)
{
  EXPECT_EQ(Checked("data/file"), "refused");
  EXPECT_EQ(Checked(""), "refused");
}

// Files of containers and of remote file systems often have such an owner
TEST(UtilsTest, UidNameReturnsTheNumberOfAUserWithoutAName)
{
  uid_t uid = 2000000000;
  while (getpwuid(uid)) uid++;
  char name[32];
  const std::string number = std::to_string(uid);
  EXPECT_EQ(XrdOucUtils::UidName(uid, name, sizeof(name)), (int)number.size());
  EXPECT_EQ(name, number);
  EXPECT_EQ(XrdOucUtils::UidName(uid, name, number.size()), 0);
}

TEST(UtilsTest, GidNameReturnsTheNumberOfAGroupWithoutAName)
{
  gid_t gid = 2000000000;
  while (getgrgid(gid)) gid++;
  char name[32];
  const std::string number = std::to_string(gid);
  EXPECT_EQ(XrdOucUtils::GidName(gid, name, sizeof(name)), (int)number.size());
  EXPECT_EQ(name, number);
  EXPECT_EQ(XrdOucUtils::GidName(gid, name, number.size()), 0);
}
