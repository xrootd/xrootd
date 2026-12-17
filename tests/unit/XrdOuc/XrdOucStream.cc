#include "XrdOuc/XrdOucStream.hh"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <string>

#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <gtest/gtest.h>

namespace
{
//------------------------------------------------------------------------------
// The argument vector of /bin/sh -c <command> for Exec()
//------------------------------------------------------------------------------
class ShellCommand
{
public:
  explicit ShellCommand(const std::string &command) : command(command) {}

  char **Argv() { return argv.data(); }

private:
  std::string shell = "/bin/sh", option = "-c", command;
  std::array<char *, 4> argv = {shell.data(), option.data(), command.data(),
                                nullptr};
};
} // namespace

//------------------------------------------------------------------------------
// With inrd -1, Exec() gives the attached descriptors to the command. The
// stream keeps them, as Close() closes them. The parameter is efd. With efd
// -2, the command writes to the attached descriptor only on standard error.
//------------------------------------------------------------------------------
class StreamExecAttachedTest : public testing::TestWithParam<int> {};

TEST_P(StreamExecAttachedTest, KeepsTheAttachedDescriptors)
{
  int sv[2];
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);

  XrdOucStream stream;
  ASSERT_EQ(stream.AttachIO(sv[0], sv[0]), 0);

  ShellCommand cmd(GetParam() == -2 ? "echo ran >&2" : "echo ran");
  ASSERT_EQ(stream.Exec(cmd.Argv(), -1, GetParam()), 0);
  EXPECT_NE(fcntl(sv[0], F_GETFD), -1) << "Exec() closed the descriptor";

  // The output of the command comes from the other end of the socket
  pollfd pfd = {sv[1], POLLIN, 0};
  ASSERT_EQ(poll(&pfd, 1, 10000), 1) << "The command did not run";
  char buff[16] = {};
  EXPECT_EQ(read(sv[1], buff, sizeof(buff) - 1), 4);
  EXPECT_STREQ(buff, "ran\n");

  stream.Drain();
  close(sv[1]);
}

INSTANTIATE_TEST_SUITE_P(, StreamExecAttachedTest,
                         testing::Values(0, -1, -2, -3),
                         [](const testing::TestParamInfo<int> &info) {
                           switch (info.param) {
                             case 0:  return std::string("StderrToLog");
                             case -1: return std::string("StdoutOnly");
                             case -2: return std::string("StderrOnly");
                             default: return std::string("StdoutAndStderr");
                           }
                         });

// Drain() kills with SIGKILL, thus Kill() uses another signal. The end of the
// output tells that the command ended, before Drain() kills.
TEST(StreamTest, KillSignalsTheCommandAndDrainGetsItsStatus)
{
  XrdOucStream stream;
  ShellCommand cmd("exec sleep 60");
  ASSERT_EQ(stream.Exec(cmd.Argv(), 0, -1), 0);

  ASSERT_EQ(stream.Kill(SIGTERM), 0);
  while (stream.GetLine()) {}

  const int status = stream.Drain();
  ASSERT_TRUE(WIFSIGNALED(status));
  EXPECT_EQ(WTERMSIG(status), SIGTERM);
}

TEST(StreamTest, KillWithoutACommandFails)
{
  XrdOucStream stream;
  errno = 0;
  EXPECT_EQ(stream.Kill(SIGKILL), -1);
  EXPECT_EQ(errno, ESRCH);
}

// The limit of processes makes fork() fail. Some systems do not apply the
// limit, for example to root or to a process with CAP_SYS_RESOURCE on Linux.
// A first fork() tells if the limit applies.
TEST(StreamTest, KillAfterAFailedForkFails)
{
  rlimit old;
  ASSERT_EQ(getrlimit(RLIMIT_NPROC, &old), 0);
  rlimit none = old;
  none.rlim_cur = 0;
  ASSERT_EQ(setrlimit(RLIMIT_NPROC, &none), 0);

  // macOS lowers the hard limit to kern.maxprocperuid, and only root can
  // raise it again. Thus restore only the soft limit, below the new hard limit.
  rlimit restore;
  ASSERT_EQ(getrlimit(RLIMIT_NPROC, &restore), 0);
  restore.rlim_cur = std::min(old.rlim_cur, restore.rlim_max);

  const pid_t probe = fork();
  if (probe == 0)
    _exit(0);
  if (probe > 0) {
    ASSERT_EQ(setrlimit(RLIMIT_NPROC, &restore), 0) << "errno " << errno;
    ASSERT_EQ(waitpid(probe, nullptr, 0), probe);
    GTEST_SKIP() << "The system does not apply the limit of processes";
  }

  XrdOucStream stream;
  ShellCommand cmd("exit 0");
  const int rc = stream.Exec(cmd.Argv(), 0, -1);
  ASSERT_EQ(setrlimit(RLIMIT_NPROC, &restore), 0) << "errno " << errno;
  ASSERT_NE(rc, 0) << "fork() did not fail";

  // Signal 0 only checks the process, thus a failure does no harm
  errno = 0;
  EXPECT_EQ(stream.Kill(0), -1);
  EXPECT_EQ(errno, ESRCH);
  EXPECT_EQ(stream.Drain(), 0);
}
