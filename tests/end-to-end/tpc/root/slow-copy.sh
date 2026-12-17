#!/bin/sh
# Copy program of a destination server, which copies nothing and runs until
# the server kills it. The server kills only the process group of the
# program, thus a process in another group keeps the output open for 3 s
# more. The server reads the end of the output after the end of the program.
# setsid is in util-linux and in BusyBox, perl is on macOS. "set -m" does not
# work in dash and BusyBox sh without a terminal.

if command -v setsid > /dev/null; then
	setsid sleep 3 &
else
	perl -e 'setpgrp; exec @ARGV' sleep 3 &
fi
sleep 60
