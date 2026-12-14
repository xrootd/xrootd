=================================
Installing XRootD Python Bindings
=================================

For general instructions on how to use ``pip`` to install Python packages, please
take a look at https://packaging.python.org/en/latest/tutorials/installing-packages/.
The installation of XRootD and its Python bindings follows for the most part the
same procedure. However, there are some important things that are specific to
XRootD, which we discuss here. Since XRootD 5.6, it is possible to use ``pip`` to
install only the Python bindings, building it against a pre-installed version of
XRootD. In this case, we recommend using the same version of XRootD for both
parts, even if the newer Python bindings should be usable with older versions of
XRootD 5.x. Suppose that XRootD is installed already into ``/usr``. Then, one can
build and install the Python bindings as shown below::

  xrootd $ cd python
  python $ python3 -m pip install --target install/ .
  Processing xrootd/python
    Installing build dependencies ... done
    Getting requirements to build wheel ... done
    Installing backend dependencies ... done
    Preparing metadata (pyproject.toml) ... done
  Building wheels for collected packages: xrootd
    Building wheel for xrootd (pyproject.toml) ... done
    Created wheel for xrootd: filename=xrootd-5.6-cp311-cp311-linux_x86_64.whl size=203460 sha256=8bbd9168...
    Stored in directory: /tmp/pip-ephem-wheel-cache-rc_kb_nx/wheels/af/1b/42/bb953908...
  Successfully built xrootd
  Installing collected packages: xrootd

The command above installs the Python bindings into the ``install/`` directory in
the current working directory. The structure is as shown below::

  install/
  |-- XRootD
  |   |-- __init__.py
  |   |-- __pycache__
  |   |   |-- __init__.cpython-311.pyc
  |   |-- client
  |       |-- __init__.py
  |       |-- __pycache__
  |       |   |-- __init__.cpython-311.pyc
  |       |   |-- _version.cpython-311.pyc
  |       |   |-- copyprocess.cpython-311.pyc
  |       |   |-- env.cpython-311.pyc
  |       |   |-- file.cpython-311.pyc
  |       |   |-- filesystem.cpython-311.pyc
  |       |   |-- finalize.cpython-311.pyc
  |       |   |-- flags.cpython-311.pyc
  |       |   |-- glob_funcs.cpython-311.pyc
  |       |   |-- responses.cpython-311.pyc
  |       |   |-- url.cpython-311.pyc
  |       |   |-- utils.cpython-311.pyc
  |       |-- _version.py
  |       |-- copyprocess.py
  |       |-- env.py
  |       |-- file.py
  |       |-- filesystem.py
  |       |-- finalize.py
  |       |-- flags.py
  |       |-- glob_funcs.py
  |       |-- responses.py
  |       |-- url.py
  |       |-- utils.py
  |-- pyxrootd
  |   |-- __init__.py
  |   |-- __pycache__
  |   |   |-- __init__.cpython-311.pyc
  |   |-- client.cpython-311-x86_64-linux-gnu.so
  |-- xrootd-5.6.dist-info
      |-- INSTALLER
      |-- METADATA
      |-- RECORD
      |-- REQUESTED
      |-- WHEEL
      |-- direct_url.json
      |-- top_level.txt

  8 directories, 36 files

If you would like to install it for your own user, then use
``pip install --user`` instead of ``--target``.

If XRootD is not already installed into the system, then you will want to
install both the client libraries and the Python bindings together using ``pip``.
This is possible by using the ``setup.py`` at the top level of the project, rather
than the one in the ``python`` subdirectory::

  xrootd $ python3 -m pip install --target install/ .
  Processing xrootd
    Installing build dependencies ... done
    Getting requirements to build wheel ... done
    Installing backend dependencies ... done
    Preparing metadata (pyproject.toml) ... done
  Building wheels for collected packages: xrootd
    Building wheel for xrootd (pyproject.toml) ... done
    Created wheel for xrootd: filename=xrootd-5.6-cp311-cp311-linux_x86_64.whl size=65315683 sha256=a2e7ff52...
    Stored in directory: /tmp/pip-ephem-wheel-cache-9g6ovy4q/wheels/47/93/fc/a23666d3...
  Successfully built xrootd
  Installing collected packages: xrootd
  Successfully installed xrootd-5.6

The full wheel installs the Python bindings and the native client libraries
together in ``pyxrootd``. Shared libraries are stored once under their runtime
names. The directory also contains the native executables and the plugins
for authentication, checksums, HTTP, S3, proxying and recording.

Installing via ``pip install xrootd`` also provides the client
commands. The commands ``xrdfs``, ``xrdcp`` and its alias ``xrdcopy`` are installed
in the same scripts directory as other Python console commands, for example
``.venv/bin`` in a virtual environment. They execute the bundled native programs
and use the matching client libraries and authentication plugins. No system
XRootD installation is needed::

  $ python3 -m venv .venv
  $ .venv/bin/python -m pip install xrootd
  $ .venv/bin/xrdfs --help
  $ .venv/bin/xrdcp --help

A downstream package such as GFAL can declare ``xrootd`` in its
``pyproject.toml`` runtime dependencies. Installing that package then installs
both the bindings and these commands; no separate client package or optional
extra is needed. Select a release or wheel containing this packaging change,
since older published wheels contain only the bindings and libraries::

  [project]
  name = "example-client"
  version = "0.1.0"
  dependencies = ["xrootd"]

The full source-distribution build and the main CMake wheel build package the
same native command set. The bindings-only build from the ``python/`` directory,
or a CMake build with ``XRDCL_LIB_ONLY=ON``, continues to use an external XRootD
installation and does not install commands.

The default CMake build produces a bindings-only wheel in ``python/dist``.
CMake, Debian and RPM install this wheel so pip never takes ownership of
native executables. To build the full wheel with the same compiled extension,
run ``cmake --build build --target PyXRootDClientWheel``. The result is in
``build/python/client-wheel/dist``.

Full PyPI builds require libcurl and its development headers for the HTTP
plugin, together with the dependencies described in INSTALL.md_. PyPI builds
omit optional readline support. Published Linux and macOS wheels are repaired
with ``auditwheel`` and ``delocate`` respectively to include required external
libraries; locally built, unrepaired wheels may still need the non-XRootD
libraries from the build environment. The supported platforms and Python
versions are those in the Python wheel CI matrix. Windows wheels are not
provided.

The commands select the bundled HTTP plugin configuration unless
``XRD_PLUGINCONFDIR`` is set. Native user and system plugin directories are
still read, with the selected directory taking priority. An explicit
``XRD_PLUGIN`` selects the default plugin instead. Native authentication
settings, including bearer tokens and X.509 credentials, continue to work as
usual. Importing the Python bindings does not change these settings. To use
the bundled HTTP configuration from Python, set ``XRD_PLUGINCONFDIR`` to the
installed ``pyxrootd`` directory before importing the bindings.

Binary wheels are supported as well. They can be built using the ``wheel``
subcommand instead of ``install``::

  xrootd $ python3.12 -m pip wheel .
  Processing xrootd
    Installing build dependencies ... done
    Getting requirements to build wheel ... done
    Installing backend dependencies ... done
    Preparing metadata (pyproject.toml) ... done
  Building wheels for collected packages: xrootd
    Building wheel for xrootd (pyproject.toml) ... done
    Created wheel for xrootd: filename=xrootd-5.6-cp312-cp312-linux_x86_64.whl size=65318541 sha256=6c4ed389...
    Stored in directory: /tmp/pip-ephem-wheel-cache-etujwyx1/wheels/cf/67/3c/514b21dd...
  Successfully built xrootd

If you want to have everything installed, that is, server, client, command line
tools, etc, then it is recommended to use CMake to build the project, and use
the options ``-DENABLE_PYTHON=ON -DINSTALL_PYTHON_BINDINGS=ON`` so that CMake
takes care of calling ``pip`` to install the Python bindings compiled together
with the other components in the end. The option ``-DPIP_OPTIONS`` can be used to
pass on options to pip, but it should never be used to change the installation
prefix, as that is handled by CMake. Please see INSTALL.md_ for instructions on
how to build XRootD from source using CMake.

.. _INSTALL.md: https://github.com/xrootd/xrootd/blob/master/docs/INSTALL.md
