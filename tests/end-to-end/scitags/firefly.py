#!/usr/bin/env python3
import argparse
import json
import re
import sys
from datetime import datetime

HEADER = re.compile(r"^<134>1 - \S+ xrootd - firefly-json - (\{.*)$")


class FireflyError(Exception):
    pass


def read_events(path, offset):
    with open(path, "rb") as handle:
        handle.seek(offset)
        data = handle.read()
    if not data.endswith(b"\n"):
        cut = data.rfind(b"\n")
        data = data[: cut + 1] if cut >= 0 else b""
    events = []
    for line in data.decode("utf-8", "replace").splitlines():
        if not line:
            continue
        match = HEADER.match(line)
        if not match:
            raise FireflyError("not a firefly datagram: " + line)
        try:
            events.append(json.loads(match.group(1)))
        except json.JSONDecodeError as exc:
            raise FireflyError(f"firefly JSON ({exc}): {line}") from exc
    return events


def parse_time(text):
    """Python 3.6 has no fromisoformat, and its %z takes no colon."""
    return datetime.strptime(text, "%Y-%m-%dT%H:%M:%S.%f+00:00")


def parse(event):
    try:
        life = event["flow-lifecycle"]
        flow = event["flow-id"]
        ctx = event["context"]
        usage = event["usage"]
        state = life["state"]
        if state not in ("start", "ongoing", "end"):
            raise FireflyError(f"flow-lifecycle state {state!r}")
        return {
            "state": state,
            "exp": int(ctx["experiment-id"]),
            "act": int(ctx["activity-id"]),
            "app": ctx.get("application"),
            "afi": flow["afi"],
            "src": flow["src-ip"],
            "dst": flow["dst-ip"],
            "proto": flow["protocol"],
            "sport": int(flow["src-port"]),
            "dport": int(flow["dst-port"]),
            "start": life["start-time"],
            "end": life.get("end-time"),
            "received": int(usage["received"]),
            "sent": int(usage["sent"]),
        }
    except FireflyError:
        raise
    except (KeyError, TypeError, ValueError) as exc:
        raise FireflyError(f"firefly field ({exc}): {event}") from exc


def load(path, offset, exp, act, select=False):
    groups = {}
    order = []
    for event in read_events(path, offset):
        item = parse(event)
        if item["exp"] != exp or item["act"] != act:
            if select:
                continue
            raise FireflyError(
                f"unexpected tag experiment {item['exp']} activity {item['act']}"
            )
        key = (item["src"], item["dst"], item["sport"], item["dport"],
               item["start"], item["app"])
        slot = groups.get(key)
        if slot is None:
            slot = {}
            groups[key] = slot
            order.append(key)
        if item["state"] == "ongoing":
            slot.setdefault("ongoing", []).append(item)
            continue
        if item["state"] in slot:
            raise FireflyError(
                f"two {item['state']} datagrams for "
                f"{item['src']}:{item['sport']} -> {item['dst']}:{item['dport']}"
            )
        slot[item["state"]] = item
    complete = []
    incomplete = 0
    for key in order:
        slot = groups[key]
        if "start" in slot and "end" in slot:
            slot["start"]["ongoing"] = slot.get("ongoing", [])
            complete.append((slot["start"], slot["end"]))
        else:
            incomplete += 1
    return complete, incomplete


def where(item):
    return f"{item['src']}:{item['sport']} -> {item['dst']}:{item['dport']}"


def check(args):
    complete, incomplete = load(
        args.records, args.offset, args.exp, args.act, args.select
    )
    if len(complete) != args.pairs or incomplete:
        raise FireflyError(
            f"{len(complete)} complete pair(s), {incomplete} open, "
            f"expected {args.pairs}"
        )
    problems = []
    measured = []
    skipped = 0
    for start, end in complete:
        place = where(start)
        afi, address = args.afi, args.address
        if afi == "loopback":
            is_v6 = ":" in start["src"]
            afi, address = ("ipv6", "::1") if is_v6 else ("ipv4", "127.0.0.1")
        # The pairing key does not include protocol or address family, and
        # the two datagrams are separate messages. Both must describe the
        # same TCP flow.
        for item in (start, end):
            if item["proto"] != "tcp":
                problems.append(
                    f"{place} {item['state']}: protocol {item['proto']}"
                )
            if item["afi"] != afi:
                problems.append(
                    f"{place} {item['state']}: afi {item['afi']}, "
                    f"expected {afi}"
                )
        src_ip = args.src_ip if args.src_ip is not None else address
        dst_ip = args.dst_ip if args.dst_ip is not None else address
        if start["src"] != src_ip or start["dst"] != dst_ip:
            problems.append(
                f"{place}: address {start['src']} -> {start['dst']}, "
                f"expected {src_ip} -> {dst_ip}"
            )
        if start["sport"] <= 0 or start["dport"] <= 0 or start["sport"] == start["dport"]:
            problems.append(f"{place}: ports are not a connection")
        if args.src_port is not None and start["sport"] != args.src_port:
            problems.append(f"{place}: src-port {start['sport']}, expected {args.src_port}")
        if args.dst_port is not None and start["dport"] != args.dst_port:
            problems.append(f"{place}: dst-port {start['dport']}, expected {args.dst_port}")
        if args.application is not None and start["app"] != args.application:
            got = start["app"] if start["app"] is not None else "absent"
            problems.append(f"{place}: application {got}, expected {args.application}")
        if not end["end"]:
            problems.append(f"{place}: end datagram has no end-time")
        elif args.max_seconds is not None:
            took = (parse_time(end["end"])
                    - parse_time(end["start"])).total_seconds()
            if not 0 <= took <= args.max_seconds:
                problems.append(
                    f"{place}: the flow took {took} s, "
                    f"expected at most {args.max_seconds}"
                )
        before = start[args.direction]
        after = end[args.direction]
        ongoing = start["ongoing"]
        # A slow transfer can send more of them than expected
        if len(ongoing) < args.ongoing or (ongoing and not args.ongoing):
            problems.append(
                f"{place}: {len(ongoing)} ongoing datagram(s), "
                f"expected {f'at least {args.ongoing}' if args.ongoing else 'none'}"
            )
        if any(item["end"] for item in ongoing):
            problems.append(f"{place}: ongoing datagram has an end-time")
        counts = [item[args.direction] for item in [start, *ongoing, end]]
        if ongoing and args.usage and (counts != sorted(counts) or not counts[1]):
            problems.append(f"{place}: usage.{args.direction} is {counts}")
        # The bytes of a socket need SockStats. That is Linux TCP_INFO only;
        # elsewhere these counters are always zero. Metadata above still runs.
        if not args.usage:
            continue
        if before == 0 and after == 0:
            skipped += 1
            continue
        # The counters are cumulative. A socket that has not yet carried
        # the file must reach the file size by the end datagram: bytes
        # already counted at the start, which a PUT can have, belong to
        # this transfer. A socket that has already reached the file size
        # must grow by the whole file during this mark, so an earlier
        # transfer cannot satisfy the check. A parallel stream may only
        # complete its bind, so --sum accepts a difference of zero and
        # checks the total of the end counters, which include those
        # pre-start bytes the same way the per-socket check does.
        delta = after - before
        if delta < 0 or (not args.sum and delta == 0):
            problems.append(
                f"{place}: usage.{args.direction} grew by {delta} "
                f"from {before} to {after}"
            )
        measured.append(after if args.sum else delta)
        # The server counts the file data of the flow, not the socket.
        if args.exact and (before != 0 or after != args.minimum):
            problems.append(
                f"{place}: usage.{args.direction} went from {before} to "
                f"{after}, expected 0 to exactly {args.minimum}"
            )
        if not args.sum and before < args.minimum and after < args.minimum:
            problems.append(
                f"{place}: usage.{args.direction} end {after} "
                f"is below the file size {args.minimum}"
            )
        if not args.sum and before >= args.minimum and delta < args.minimum:
            problems.append(
                f"{place}: usage.{args.direction} grew by {delta}, "
                f"below the file size {args.minimum}"
            )
    # A 0/0 pair is allowed for one stream, but when usage is checked the
    # transfer still has to show the file size somewhere. If every pair
    # was 0/0, measured is empty and the minimum is not met.
    if args.usage and args.sum:
        total = sum(measured)
        if total < args.minimum:
            problems.append(
                f"sum of usage.{args.direction} {total} "
                f"is below the file size {args.minimum}"
            )
    elif args.usage and skipped == len(complete) and args.minimum > 0:
        problems.append(
            f"all usage.{args.direction} counters were 0; "
            f"file size {args.minimum} was not accounted"
        )
    if problems:
        raise FireflyError("\n".join(problems))


def main():
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="mode")

    gate = sub.add_parser("gate")
    gate.add_argument("fatal")
    gate.add_argument("records")
    gate.add_argument("offset", type=int)
    gate.add_argument("exp", type=int)
    gate.add_argument("act", type=int)
    gate.add_argument("pairs", type=int)
    gate.add_argument("--select", action="store_true")

    check_p = sub.add_parser("check")
    check_p.add_argument("records")
    check_p.add_argument("offset", type=int)
    check_p.add_argument("exp", type=int)
    check_p.add_argument("act", type=int)
    check_p.add_argument("pairs", type=int)
    check_p.add_argument("direction", choices=("sent", "received"))
    check_p.add_argument("minimum", type=int)
    check_p.add_argument("--src-port", type=int)
    check_p.add_argument("--dst-port", type=int)
    check_p.add_argument("--application")
    check_p.add_argument("--afi", default="ipv4")
    check_p.add_argument("--address", default="127.0.0.1")
    check_p.add_argument("--src-ip")
    check_p.add_argument("--dst-ip")
    check_p.add_argument("--select", action="store_true")
    check_p.add_argument("--sum", action="store_true")
    check_p.add_argument("--exact", action="store_true")
    check_p.add_argument("--max-seconds", type=float)
    check_p.add_argument("--ongoing", type=int, default=0)
    check_p.add_argument("--usage", action="store_true",
                         help="check the byte counters")
    check_p.add_argument("--socket", action="store_true",
                         help="the counters are those of the socket, see firefly_check")

    end_p = sub.add_parser("endpoint")
    end_p.add_argument("records")
    end_p.add_argument("offset", type=int)
    end_p.add_argument("exp", type=int)
    end_p.add_argument("act", type=int)

    args = parser.parse_args()
    if not args.mode:
        parser.error("a mode is required")
    if args.mode == "endpoint":
        try:
            complete, incomplete = load(
                args.records, args.offset, args.exp, args.act, True
            )
        except FireflyError as exc:
            print(exc, flush=True)
            return 1
        if len(complete) != 1 or incomplete:
            print(
                f"{len(complete)} complete pair(s), {incomplete} open, expected 1",
                flush=True,
            )
            return 1
        start, end = complete[0]
        if (start["src"], start["sport"], start["dst"], start["dport"]) != (
            end["src"], end["sport"], end["dst"], end["dport"]
        ):
            print("start and end are not one flow", flush=True)
            return 1
        print(f"{start['src']} {start['sport']} {start['dst']} {start['dport']}")
        return 0

    if args.mode == "gate":
        try:
            complete, incomplete = load(
                args.records, args.offset, args.exp, args.act, args.select
            )
        except FireflyError as exc:
            with open(args.fatal, "w") as handle:
                print(exc, file=handle)
            return 0
        if len(complete) > args.pairs:
            with open(args.fatal, "w") as handle:
                print(
                    f"{len(complete)} firefly pairs, expected {args.pairs}",
                    file=handle,
                )
            return 0
        if len(complete) == args.pairs and incomplete == 0:
            return 0
        return 1

    try:
        check(args)
    except FireflyError as exc:
        print(exc, flush=True)
        return 1
    return 0


sys.exit(main())
