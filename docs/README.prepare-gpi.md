# Prepare GPI time limits

The generic prepare plugin accepts `-qrywait <seconds>` on its `ofs.preplib`
directive. This sets the maximum time a query waits for a free execution slot
when the `-maxquery` limit has been reached. The default is 33 seconds; valid
values are 1 through 600, inclusive. Invalid or missing values prevent plugin
initialization.

```conf
ofs.preplib libXrdOfsPrepGPI.so -admit stage,query -maxquery 8 -qrywait 33 -runwait 60 -run /opt/site/bin/prepare
```

The wait uses one monotonic deadline and rechecks it after wakeups. Expiration
returns `ETIMEDOUT` without running the query. Spurious wakeups do not restart
the waiting period. A slot becoming available only after the deadline does not
admit an expired query.

The separate `-runwait <seconds>` option limits execution of each started
helper, including reading its output and waiting for its exit. It defaults to
60 seconds and accepts 1 through 3600. On expiry, GPI terminates the process
group and releases its execution slot. Queries return `ETIMEDOUT` and queued
operations log the failure. Changing the configuration requires a restart.

`-qrywait` replaces the unreleased `-wait` spelling proposed during review;
`-wait` is not accepted. No released configuration option is renamed.
