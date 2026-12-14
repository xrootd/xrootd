"""Check that the native installation owns the commands and libraries."""

import configparser
from pathlib import Path
import sys

import pyxrootd
from XRootD import client


xrdcp, xrdfs, version = sys.argv[1:]
assert client.__version__ == version, (client.__version__, version)
for command in (xrdcp, xrdfs):
    with open(command, 'rb') as stream:
        assert stream.read(2) != b'#!', command + ' is a script'

copy_alias = Path(xrdcp).with_name('xrdcopy')
assert copy_alias.is_symlink(), str(copy_alias) + ' is not a symlink'
assert copy_alias.resolve() == Path(xrdcp).resolve()

payload = Path(pyxrootd.__file__).parent
unexpected = [path.name for path in payload.iterdir()
              if path.name not in ('__init__.py', '__pycache__')
              and not (path.name.startswith('client.')
                       and path.suffix in ('.so', '.pyd'))]
assert not unexpected, 'Bundled native payload: ' + repr(unexpected)

for metadata in payload.parent.glob('xrootd-*.dist-info'):
    entries = metadata / 'entry_points.txt'
    parser = configparser.ConfigParser()
    parser.read(str(entries))
    assert not parser.has_section('console_scripts') or not parser.options(
        'console_scripts'), 'Native wheel defines console entry points'
