#include "XrdOss/XrdOssApi.hh"
#include "XrdOss/XrdOssAt.hh"
#include "XrdOss/XrdOssWrapper.hh"
#include "XrdOuc/XrdOucEnv.hh"

#include <gtest/gtest.h>

#include <cstdlib>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

// An open directory with one subdirectory, and a wrapper of it. Callers which
// hold an XrdOssDF, such as XrdOssAt, see the wrapper through the base class.
class WrapDFTest : public ::testing::Test {
protected:
   std::string m_dir;
   XrdOssDir *m_ossDir = nullptr;

   void SetUp() override {
      std::string tmpl = testing::TempDir() + "XrdOssWrapDF-XXXXXX";
      ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
      m_dir = tmpl;
      ASSERT_EQ(mkdir((m_dir + "/sub").c_str(), 0700), 0);
      DIR *dirP = opendir(m_dir.c_str());
      ASSERT_NE(dirP, nullptr);
      m_ossDir = new XrdOssDir("wrapdf-test", dirP);
   }

   void TearDown() override {
      delete m_ossDir;
      rmdir((m_dir + "/sub").c_str());
      rmdir(m_dir.c_str());
   }
};

TEST_F(WrapDFTest, ReportsTheTypeOfTheWrappedObjectThroughTheBaseClass)
{
   XrdOssWrapDF wrapper(*m_ossDir);
   XrdOssDF &base = wrapper;
   EXPECT_EQ(base.DFType(), uint16_t{XrdOssDF::DF_isDir});
}

TEST_F(WrapDFTest, IsAcceptedAsTheParentDirectoryOfXrdOssAtOpendir)
{
   XrdOssWrapDF wrapper(*m_ossDir);
   XrdOssSys oss;
   XrdOssAt ossAt(oss);
   XrdOucEnv env;
   XrdOssDF *sub = nullptr;
   EXPECT_EQ(ossAt.Opendir(wrapper, "sub", env, sub), XrdOssOK);
   delete sub;
}
