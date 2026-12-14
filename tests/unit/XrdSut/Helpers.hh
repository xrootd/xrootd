#ifndef XRDSUT_TEST_HELPERS_HH
#define XRDSUT_TEST_HELPERS_HH

#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <filesystem>
#include <optional>
#include <string>

#include <gtest/gtest.h>

// Set an environment variable for the life of the object. A change of TZ
// takes effect at once.
class ScopedEnv {
public:
  ScopedEnv(const char *name, const char *value) : name(name)
  {
    if (const char *old = getenv(name))
      saved = old;
    if (value)
      setenv(name, value, 1);
    else
      unsetenv(name);
    tzset();
  }

  ~ScopedEnv()
  {
    if (saved)
      setenv(name.c_str(), saved->c_str(), 1);
    else
      unsetenv(name.c_str());
    tzset();
  }

  ScopedEnv(const ScopedEnv &) = delete;
  ScopedEnv &operator=(const ScopedEnv &) = delete;

private:
  std::string name;
  std::optional<std::string> saved;
};

// A fixture with a new directory for each test, which it removes at the end
class TempDirTest : public testing::Test {
protected:
  void SetUp() override
  {
    std::string pattern =
      (std::filesystem::temp_directory_path() / "xrdsut-XXXXXX").string();
    ASSERT_NE(mkdtemp(pattern.data()), nullptr);
    dir = pattern;
  }

  void TearDown() override { std::filesystem::remove_all(dir); }

  std::filesystem::path dir;
};

#endif
