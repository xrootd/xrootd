# A user stops a program with Ctrl-C, which sends SIGINT to all processes of
# the process group of the terminal. Python runs its signal handler only in
# the main thread, and only between Python instructions. The default handler
# raises KeyboardInterrupt.
#
# Each test runs a program which prints "ready" and then starts an operation
# of the client which does not end soon, for example because the server does
# not answer. The test sends SIGINT to the process group of the program, and
# checks that the program gets KeyboardInterrupt and exits with status 0
# within LIMIT seconds. Each program prints one line for each exception which
# it catches, for example "main: KeyboardInterrupt", and "main: none" when
# the operation ends without an exception.
#
# After the interrupt, the request of the client continues, and the client
# ignores its answer.

import os
import select
import signal
import socket
import subprocess
import sys
import textwrap
import threading
import time

import pytest

from env import SERVER_URL
from XRootD import client
from XRootD.client.flags import OpenFlags

# Seconds from the start of a program to its line "ready", from the line to
# the signal, and from the signal to the exit of the program.

START = 30
DELAY = 0.5
LIMIT = 10

# A sparse file on the server, which a copy cannot read within LIMIT.

BIGFILE = '/tmp/sigint-big'
BIGSIZE = 1 << 40

# Before its first login, the client looks up the names of the addresses of
# this host. On a macOS runner of GitHub, each such lookup waits 35 s, see
# test_exit.py. The operations then do not start within DELAY.

pytestmark = pytest.mark.skipif(
    sys.platform == 'darwin' and os.environ.get('GITHUB_ACTIONS') == 'true',
    reason='the local network access of Python is not set on macOS runners')

HEADER = '''
import os
import sys
from XRootD import client
from XRootD.client.flags import OpenFlags

def report(who, function, *args):
    try:
        function(*args)
    except BaseException as e:
        print('%s: %s' % (who, type(e).__name__), flush=True)
    else:
        print('%s: none' % who, flush=True)

def pause():
    print('pause', flush=True)
    sys.stdin.readline()
'''


class Silent(object):
    """A server which accepts connections, but never answers."""

    def __init__(self):
        self.socket = socket.socket()
        self.socket.bind(('127.0.0.1', 0))
        self.socket.listen(64)
        self.url = 'root://127.0.0.1:%d/' % self.socket.getsockname()[1]

    def close(self):
        self.socket.close()


class Proxy(object):
    """A proxy to the test server, which stops data on request."""

    def __init__(self):
        self.held = threading.Event()
        self.sockets = []
        self.listener = socket.socket()
        self.listener.bind(('127.0.0.1', 0))
        self.listener.listen(64)
        self.url = 'root://127.0.0.1:%d/' % self.listener.getsockname()[1]
        self.target = SERVER_URL.split('//')[1].rstrip('/').split(':')
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                downstream, _ = self.listener.accept()
            except OSError:
                return
            upstream = socket.create_connection((self.target[0],
                                                 int(self.target[1])))
            self.sockets += [downstream, upstream]
            for source, sink in ((downstream, upstream),
                                 (upstream, downstream)):
                threading.Thread(target=self.forward, args=(source, sink),
                                 daemon=True).start()

    def forward(self, source, sink):
        try:
            while True:
                data = source.recv(65536)
                if not data:
                    break
                while self.held.is_set():
                    time.sleep(0.05)
                sink.sendall(data)
        except OSError:
            pass
        finally:
            sink.close()

    def close(self):
        self.listener.close()
        for s in self.sockets:
            s.close()


@pytest.fixture
def silent():
    server = Silent()
    yield server.url
    server.close()


@pytest.fixture
def proxy():
    server = Proxy()
    yield server
    server.close()


@pytest.fixture(scope='module')
def bigfile():
    f = client.File()
    status, _ = f.open(SERVER_URL + BIGFILE, OpenFlags.DELETE)
    assert status.ok, status.message
    status, _ = f.truncate(BIGSIZE)
    assert status.ok, status.message
    f.close()
    yield SERVER_URL + BIGFILE
    client.FileSystem(SERVER_URL).rm(BIGFILE)


def interrupt(code, *args, on_pause=None, again=False):
    """Run code, send SIGINT after its line "ready", and return its output.

    The result is the list of lines of the standard output, the standard
    error, the time from the last signal to the exit, and the exit status. A
    program which prints "pause" waits for a line on its standard input: the
    test first calls on_pause(). If again is true, the test sends SIGINT
    again after the line "main: ...". The test kills a program which does
    not exit within LIMIT seconds after the last signal, and then the time
    is None.
    """

    # The pipes have no buffer: select() then sees each line which readline()
    # did not read yet.

    program = subprocess.Popen(
        [sys.executable, '-c', HEADER + textwrap.dedent(code)] + list(args),
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        start_new_session=True, bufsize=0)

    lines = []
    deadline = time.monotonic() + START
    sent = None
    elapsed = None

    while True:
        timeout = deadline - time.monotonic()
        if timeout <= 0:
            break
        readable, _, _ = select.select([program.stdout], [], [], timeout)
        if not readable:
            continue
        line = program.stdout.readline().decode(errors='replace').strip()
        if not line:
            program.wait()
            if sent is not None:
                elapsed = time.monotonic() - sent
            break
        lines.append(line)
        if line == 'pause':
            on_pause()
            program.stdin.write(b'\n')
            program.stdin.flush()
        if (line == 'ready' and sent is None
                or line.startswith('main: ') and again):
            time.sleep(DELAY)
            os.killpg(program.pid, signal.SIGINT)
            sent = time.monotonic()
            deadline = sent + LIMIT

    if program.poll() is None:
        os.killpg(program.pid, signal.SIGKILL)
    _, stderr = program.communicate()

    return lines, stderr.decode(errors='replace'), elapsed, program.returncode


def check(result, *expected):
    """Check that the program printed each expected line, and exited."""

    lines, stderr, elapsed, returncode = result
    text = 'output: %s\nstderr:\n%s' % (lines, stderr)

    assert 'ready' in lines, 'the program did not start\n' + text

    for line in expected:
        assert line in lines, text

    assert elapsed is not None, 'no exit within %d s\n%s' % (LIMIT, text)
    assert returncode == 0, 'exit status %d\n%s' % (returncode, text)


def toggle(proxy):
    """Return a function which holds or releases the data of the proxy."""

    def function():
        if proxy.held.is_set():
            proxy.held.clear()
        else:
            proxy.held.set()
    return function


# The synchronous calls of FileSystem, which wait for a server which does
# not answer. A dirlist with flags sends more than one request.

FILESYSTEM_CALLS = {
    'cat': "fs.cat('/tmp/sigint')",
    'chmod': "fs.chmod('/tmp/sigint', AccessMode.UR)",
    'copy': "fs.copy(sys.argv[1] + '/tmp/sigint', '/dev/null', force=True)",
    'deeplocate': "fs.deeplocate('/tmp', OpenFlags.NONE)",
    'del_xattr': "fs.del_xattr('/tmp', ['user.a'])",
    'dirlist': "fs.dirlist('/tmp')",
    'dirlist_locate': "fs.dirlist('/tmp', DirListFlags.LOCATE)",
    'dirlist_stat': "fs.dirlist('/tmp', DirListFlags.STAT)",
    'get_xattr': "fs.get_xattr('/tmp', ['user.a'])",
    'list_xattr': "fs.list_xattr('/tmp')",
    'locate': "fs.locate('/tmp', OpenFlags.NONE)",
    'mkdir': "fs.mkdir('/tmp/sigint')",
    'mv': "fs.mv('/tmp/sigint', '/tmp/sigint-mv')",
    'ping': "fs.ping()",
    'prepare': "fs.prepare(['/tmp/sigint'], PrepareFlags.STAGE)",
    'protocol': "fs.protocol()",
    'query': "fs.query(QueryCode.CONFIG, 'version')",
    'rm': "fs.rm('/tmp/sigint')",
    'rmdir': "fs.rmdir('/tmp/sigint')",
    'sendinfo': "fs.sendinfo('sigint')",
    'set_xattr': "fs.set_xattr('/tmp', [('user.a', 'b')])",
    'stat': "fs.stat('/tmp')",
    'statvfs': "fs.statvfs('/tmp')",
    'truncate': "fs.truncate('/tmp/sigint', 0)",
}

# The synchronous calls of File, on an open file. The server does not answer
# after the open. A read without a size first does a stat.

FILE_CALLS = {
    'close': "f.close()",
    'del_xattr': "f.del_xattr(['user.a'])",
    'fcntl': "f.fcntl('sigint')",
    'get_xattr': "f.get_xattr(['user.a'])",
    'iteration': "list(f)",
    'list_xattr': "f.list_xattr()",
    'read': "f.read(0, 1024)",
    'read_all': "f.read()",
    'readchunks': "list(f.readchunks())",
    'readline': "f.readline()",
    'readlines': "f.readlines()",
    'set_xattr': "f.set_xattr([('user.a', 'b')])",
    'stat': "f.stat(force=True)",
    'sync': "f.sync()",
    'truncate': "f.truncate(0)",
    'vector_read': "f.vector_read([(0, 1)])",
    'visa': "f.visa()",
    'write': "f.write(b'data')",
}

# The calls with buffers, which the client uses after the interrupt. Each
# call is at offset 10 or later.

LATE_CALLS = {
    'read': "f.read(10, 1024)",
    'vector_read': "f.vector_read([(10, 1), (20, 2)])",
    'write': "f.write(b'late', 10)",
}


@pytest.mark.parametrize('call', sorted(FILESYSTEM_CALLS))
def test_sigint_during_a_filesystem_call_without_answer(silent, call):
    check(interrupt('''
        from XRootD.client.flags import (AccessMode, DirListFlags,
                                         PrepareFlags, QueryCode)
        fs = client.FileSystem(sys.argv[1])
        print('ready', flush=True)
        report('main', lambda: %s)
    ''' % FILESYSTEM_CALLS[call], silent), 'main: KeyboardInterrupt')


def test_sigint_during_an_open_without_answer(silent):
    check(interrupt('''
        f = client.File()
        print('ready', flush=True)
        report('main', f.open, sys.argv[1] + '/tmp/sigint', OpenFlags.READ)
    ''', silent), 'main: KeyboardInterrupt')


@pytest.mark.parametrize('call', sorted(FILE_CALLS))
def test_sigint_during_a_file_call_without_answer(proxy, call):
    # The proxy stops all data after the open. The program exits with
    # os._exit(), because the close of the file at exit waits for the server.

    check(interrupt('''
        f = client.File()
        status, _ = f.open(sys.argv[1] + '/tmp/sigint-file', OpenFlags.DELETE)
        assert status.ok, status.message
        pause()
        print('ready', flush=True)
        report('main', lambda: %s)
        os._exit(0)
    ''' % FILE_CALLS[call], proxy.url, on_pause=proxy.held.set),
          'main: KeyboardInterrupt')


@pytest.mark.parametrize('call', sorted(LATE_CALLS))
def test_late_answer_after_sigint(proxy, call):
    # The proxy stops all data during the call, and passes it again after
    # the interrupt. The client then gets the answer of the call, and the
    # file stays usable.

    check(interrupt('''
        import time
        f = client.File()
        status, _ = f.open(sys.argv[1] + '/tmp/sigint-late', OpenFlags.DELETE)
        assert status.ok, status.message
        status, _ = f.write(b'0123456789')
        assert status.ok, status.message
        pause()
        print('ready', flush=True)
        report('main', lambda: %s)
        pause()
        time.sleep(1)
        status, data = f.read(0, 10)
        print('after: %%s %%s' %% (status.ok, data), flush=True)
        status, _ = f.close()
        print('close: %%s' %% status.ok, flush=True)
    ''' % LATE_CALLS[call], proxy.url, on_pause=toggle(proxy)),
          'main: KeyboardInterrupt', "after: True b'0123456789'",
          'close: True')


def test_second_sigint_during_the_close_at_exit(proxy):
    # The program waits in Python, and no request is pending. At exit, the
    # bindings close the open file, and the close waits for the server, as
    # for an exit without a signal. The second signal stops the close.

    check(interrupt('''
        import time
        f = client.File()
        status, _ = f.open(sys.argv[1] + '/tmp/sigint-exit', OpenFlags.DELETE)
        assert status.ok, status.message
        pause()
        print('ready', flush=True)
        report('main', time.sleep, 60)
    ''', proxy.url, on_pause=proxy.held.set, again=True),
          'main: KeyboardInterrupt')


def test_sigint_during_a_wait_for_a_callback(silent):
    # The main thread waits in Python, thus Python runs its signal handler.

    check(interrupt('''
        import threading
        done = threading.Event()
        fs = client.FileSystem(sys.argv[1])
        fs.stat('/tmp', callback=lambda *args: done.set())
        print('ready', flush=True)
        report('main', done.wait)
    ''', silent), 'main: KeyboardInterrupt')


def test_sigint_during_a_copy_without_answer(silent):
    check(interrupt('''
        process = client.CopyProcess()
        process.add_job(sys.argv[1] + '/tmp/sigint', '/dev/null', force=True)
        process.prepare()
        print('ready', flush=True)
        report('main', process.run)
    ''', silent), 'main: KeyboardInterrupt')


def test_sigint_during_a_copy(bigfile):
    check(interrupt('''
        process = client.CopyProcess()
        process.add_job(sys.argv[1], '/dev/null', force=True)
        process.prepare()
        print('ready', flush=True)
        report('main', process.run)
    ''', bigfile), 'main: KeyboardInterrupt')


def test_sigint_during_a_copy_with_should_cancel(bigfile):
    check(interrupt('''
        from XRootD.client.utils import CopyProgressHandler

        class Handler(CopyProgressHandler):
            def should_cancel(self, job):
                return False

        process = client.CopyProcess()
        process.add_job(sys.argv[1], '/dev/null', force=True)
        process.prepare()
        print('ready', flush=True)
        report('main', process.run, Handler())
    ''', bigfile), 'main: KeyboardInterrupt')


def test_sigint_during_parallel_copies(bigfile):
    # Two jobs run in parallel in threads of the client, and the main thread
    # waits for them.

    check(interrupt('''
        process = client.CopyProcess()
        process.parallel(2)
        for _ in range(2):
            process.add_job(sys.argv[1], '/dev/null', force=True)
        process.prepare()
        print('ready', flush=True)
        report('main', process.run)
    ''', bigfile), 'main: KeyboardInterrupt')


def test_sigint_of_a_forked_child_during_a_stat(silent):
    # The child of os.fork() uses the client for the first time. The parent
    # waits in Python for the child.

    check(interrupt('''
        pid = os.fork()
        if pid == 0:
            fs = client.FileSystem(sys.argv[1])
            print('ready', flush=True)
            report('child', fs.stat, '/tmp')
            os._exit(0)
        report('parent', os.waitpid, pid, 0)
        os.waitpid(pid, 0)
    ''', silent), 'child: KeyboardInterrupt', 'parent: KeyboardInterrupt')


def test_sigint_of_a_forked_child_after_use_in_the_parent(silent):
    # The parent uses the client before the fork. The fork handler of the
    # client then starts the threads of the client again in the child.

    check(interrupt('''
        status, _ = client.FileSystem(sys.argv[2]).stat('/tmp')
        assert status.ok, status.message
        pid = os.fork()
        if pid == 0:
            fs = client.FileSystem(sys.argv[1])
            print('ready', flush=True)
            report('child', fs.stat, '/tmp')
            os._exit(0)
        report('parent', os.waitpid, pid, 0)
        os.waitpid(pid, 0)
    ''', silent, SERVER_URL), 'child: KeyboardInterrupt',
          'parent: KeyboardInterrupt')


def test_sigint_of_multiprocessing_children_during_copies(bigfile):
    # Each child of the pool copies the big file. Each process reports its
    # own exception.

    check(interrupt('''
        import multiprocessing

        def copy(source):
            process = client.CopyProcess()
            process.add_job(source, '/dev/null', force=True)
            process.prepare()
            report('child', process.run)

        context = multiprocessing.get_context('fork')
        children = [context.Process(target=copy, args=(sys.argv[1],))
                    for _ in range(2)]
        for child in children:
            child.start()
        print('ready', flush=True)
        report('parent', children[0].join)
        for child in children:
            child.join()
    ''', bigfile), 'child: KeyboardInterrupt', 'parent: KeyboardInterrupt')
