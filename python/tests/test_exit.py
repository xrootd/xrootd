# The client stops its threads in an exit handler of the C library. For a
# Python program, this handler runs after the finalization of the interpreter.
# A thread of the client which calls a Python callback after the finalization
# then waits forever for the global interpreter lock, and the exit handler
# waits forever for the thread. Thus, the Python bindings stop the threads of
# the client in an atexit handler of Python, before the finalization. This
# handler also closes the files which are still open.
#
# Each test runs a program which exits while the client still has work, and
# checks that the program exits with status 0. One exit hits a race only
# sometimes, thus the tests of races run many programs in parallel.

import os
import subprocess
import sys
import textwrap
import time

import pytest

from env import SERVER_URL
from XRootD import client
from XRootD.client.flags import StatInfoFlags

PROGRAMS = 16
TIMEOUT = 30

# Before its first login, a program looks up the name of this host. On macOS,
# a framework build of Python runs as the app org.python.python, and an app
# needs the permission of the user for the local network. Without it, macOS
# holds each lookup which uses multicast DNS for 35 s. conftest.py sets
# XRDNET_IDENTITY, which prevents the reverse lookups of the addresses of this
# host. The login still looks up the addresses of the host name to find the
# IP stacks (XrdNetUtils::NetConfig()). A host name which ends in .local, as
# on a GitHub runner, needs multicast DNS for this, also when /etc/hosts has
# the name. Then the logins of the programs take longer than TIMEOUT. A probe
# of one login before the tests does not predict this: on a runner, one login
# was fast, and the logins of the programs in parallel were not. Thus, the
# tests do not run on macOS.

pytestmark = pytest.mark.skipif(
    sys.platform == 'darwin',
    reason='macOS can hold the lookups of the login of Python for 35 s')


def run_programs(code):
    """Run PROGRAMS copies of code, and return the exit status of each.

    Each program gets the URL of the server and its own index as arguments.
    A program which does not exit within TIMEOUT seconds after the start is
    killed, and then has the exit status -9. The second value of the result
    tells the defect of each program which failed.
    """

    code = textwrap.dedent(code)
    processes = [subprocess.Popen([sys.executable, '-c', code, SERVER_URL,
                                   str(n)], stdout=subprocess.DEVNULL,
                                  stderr=subprocess.PIPE)
                 for n in range(PROGRAMS)]

    deadline = time.monotonic() + TIMEOUT
    status = []
    errors = []

    for n, process in enumerate(processes):
        try:
            timeout = max(0, deadline - time.monotonic())
            _, stderr = process.communicate(timeout=timeout)
            error = 'program %d: exit status %d' % (n, process.returncode)
        except subprocess.TimeoutExpired:
            process.kill()
            _, stderr = process.communicate()
            error = 'program %d: no exit within %d s' % (n, TIMEOUT)

        status.append(process.returncode)

        if process.returncode != 0:
            errors.append(error + '\n' + stderr.decode(errors='replace'))

    return status, '\n'.join(errors)


def run_program(code, *args):
    """Run code with the arguments args, and return the completed process."""

    return subprocess.run([sys.executable, '-c', textwrap.dedent(code)]
                          + list(args),
                          stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                          timeout=TIMEOUT)


def test_exit_with_pending_callbacks():
    status, errors = run_programs('''
        import sys
        from XRootD import client

        def callback(status, response, hostlist):
            pass

        fs = client.FileSystem(sys.argv[1])

        for _ in range(100):
            fs.stat('/tmp', callback=callback)
    ''')

    assert status == [0] * PROGRAMS, errors


def test_exit_during_a_callback():
    # The callback releases the global interpreter lock in the sleep, and the
    # program exits while the worker thread of the client is in it.

    status, errors = run_programs('''
        import sys
        import threading
        import time
        from XRootD import client

        started = threading.Event()

        def callback(status, response, hostlist):
            started.set()
            time.sleep(0.5)

        fs = client.FileSystem(sys.argv[1])
        fs.stat('/tmp', callback=callback)
        assert started.wait(10), 'the callback did not start'
    ''')

    assert status == [0] * PROGRAMS, errors


def test_exit_with_open_files():
    status, errors = run_programs('''
        import sys
        from XRootD import client
        from XRootD.client.flags import OpenFlags

        files = []

        for i in range(10):
            f = client.File()
            f.open(sys.argv[1] + '/tmp/exit-%s-%d' % (sys.argv[2], i),
                   OpenFlags.DELETE)
            f.write(b'data')
            files.append(f)
    ''')

    assert status == [0] * PROGRAMS, errors


def test_exit_during_a_request_of_a_daemon_thread():
    # The daemon thread waits for a response without the global interpreter
    # lock when the program exits.

    status, errors = run_programs('''
        import sys
        import threading
        import time
        from XRootD import client

        fs = client.FileSystem(sys.argv[1])

        def stats():
            while True:
                fs.stat('/tmp')

        threading.Thread(target=stats, daemon=True).start()
        time.sleep(0.2)
    ''')

    assert status == [0] * PROGRAMS, errors


def test_exit_handler_after_the_stop_makes_a_request():
    # The handler is registered before the import, thus it runs after the
    # atexit hook of the bindings, which stopped the client threads. Its
    # request must fail at once, not wait forever for a response.

    program = run_program('''
        import atexit
        import sys

        def cleanup():
            status, _ = client.FileSystem(sys.argv[1]).stat('/tmp')
            sys.stderr.write('stat: ok=%s code=%d' % (status.ok, status.code))

        atexit.register(cleanup)

        from XRootD import client

        status, _ = client.FileSystem(sys.argv[1]).stat('/tmp')
        assert status.ok, status.message
    ''', SERVER_URL)

    assert program.returncode == 0, program.stderr.decode(errors='replace')
    # errInvalidOp
    assert b'stat: ok=False code=3' in program.stderr, program.stderr


def test_exit_without_requests_starts_no_threads():
    # The atexit hook of the bindings must not start the client threads only
    # to stop them

    program = subprocess.run([sys.executable, '-c', 'from XRootD import client'],
                             stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                             timeout=TIMEOUT,
                             env=dict(os.environ, XRD_LOGLEVEL='Debug'))

    assert program.returncode == 0, program.stderr.decode(errors='replace')
    assert b'Starting the job manager' not in program.stderr


def test_exit_closes_an_open_posc_file():
    # The server removes a file which was opened with OpenFlags.POSC (persist
    # on successful close) when the client disconnects without a close.

    program = run_program('''
        import sys
        from XRootD import client
        from XRootD.client.flags import OpenFlags

        f = client.File()
        status, _ = f.open(sys.argv[1], OpenFlags.DELETE | OpenFlags.POSC)
        assert status.ok, status.message
        status, _ = f.write(b'data')
        assert status.ok, status.message
    ''', SERVER_URL + '/tmp/exit-posc')

    assert program.returncode == 0, program.stderr.decode(errors='replace')

    status, info = client.FileSystem(SERVER_URL).stat('/tmp/exit-posc')

    assert status.ok, status.message
    assert info.size == 4
    assert not info.flags & StatInfoFlags.POSC_PENDING


def test_exit_closes_an_open_posc_file_of_a_copy():
    # copy.copy() makes a File without a call of __init__. The copy shares
    # the open file, and only the copy is left at exit.

    program = run_program('''
        import copy
        import gc
        import sys
        from XRootD import client
        from XRootD.client.flags import OpenFlags

        f = client.File()
        status, _ = f.open(sys.argv[1], OpenFlags.DELETE | OpenFlags.POSC)
        assert status.ok, status.message
        g = copy.copy(f)
        del f
        gc.collect()
        status, _ = g.write(b'data')
        assert status.ok, status.message
    ''', SERVER_URL + '/tmp/exit-posc-copy')

    assert program.returncode == 0, program.stderr.decode(errors='replace')

    status, info = client.FileSystem(SERVER_URL).stat('/tmp/exit-posc-copy')

    assert status.ok, status.message
    assert info.size == 4
    assert not info.flags & StatInfoFlags.POSC_PENDING


def test_exit_closes_an_open_posc_file_of_a_copy_of_a_subclass():
    # copy.copy() gives the arguments of __getnewargs__ to __new__, and copies
    # the slots. The copy of the subclass must keep them, and only the copy is
    # left at exit. The __new__ of the subclass does not call the one of File.

    program = run_program('''
        import copy
        import gc
        import sys
        from XRootD import client
        from XRootD.client.flags import OpenFlags

        class TaggedFile(client.File):
            __slots__ = ('tag',)

            def __new__(cls, token):
                self = object.__new__(cls)
                self.token = token
                return self

            def __init__(self, token):
                super(TaggedFile, self).__init__()

            def __getnewargs__(self):
                return (self.token,)

        f = TaggedFile('token')
        f.tag = 'tag'
        status, _ = f.open(sys.argv[1], OpenFlags.DELETE | OpenFlags.POSC)
        assert status.ok, status.message
        g = copy.copy(f)
        assert (g.token, g.tag) == ('token', 'tag'), (g.token, g.tag)
        del f
        gc.collect()
        status, _ = g.write(b'data')
        assert status.ok, status.message
    ''', SERVER_URL + '/tmp/exit-posc-copy-subclass')

    assert program.returncode == 0, program.stderr.decode(errors='replace')

    status, info = client.FileSystem(SERVER_URL).stat(
        '/tmp/exit-posc-copy-subclass')

    assert status.ok, status.message
    assert info.size == 4
    assert not info.flags & StatInfoFlags.POSC_PENDING


def test_exit_closes_a_file_whose_methods_raise_errors():
    # The exit handler uses the native file: the methods of a subclass can
    # run other code, and an error must not prevent the stop of the threads.

    program = run_program('''
        import sys
        from XRootD import client
        from XRootD.client.flags import OpenFlags

        class BadFile(client.File):
            def is_open(self):
                raise RuntimeError('is_open of the subclass')

            def close(self, *args, **kwargs):
                raise RuntimeError('close of the subclass')

        f = BadFile()
        status, _ = super(BadFile, f).open(sys.argv[1],
                                           OpenFlags.DELETE | OpenFlags.POSC)
        assert status.ok, status.message
        status, _ = f.write(b'data')
        assert status.ok, status.message
    ''', SERVER_URL + '/tmp/exit-posc-errors')

    assert program.returncode == 0, program.stderr.decode(errors='replace')
    assert b'of the subclass' not in program.stderr

    status, info = client.FileSystem(SERVER_URL).stat('/tmp/exit-posc-errors')

    assert status.ok, status.message
    assert info.size == 4
    assert not info.flags & StatInfoFlags.POSC_PENDING


def test_exit_does_not_read_attributes_of_other_objects():
    # isinstance() reads the attribute __class__ of an object of another
    # class. A package can run its own code for this attribute, for example
    # to show a warning (#2910).

    program = run_program('''
        import os
        import sys
        from XRootD import client

        class Trap(object):
            def __getattribute__(self, name):
                if name == '__class__':
                    sys.stderr.write('the exit handler read Trap.__class__')
                    sys.stderr.flush()
                    os._exit(3)
                return object.__getattribute__(self, name)

        trap = Trap()
        f = client.File()
    ''')

    assert program.returncode == 0, program.stderr.decode(errors='replace')
