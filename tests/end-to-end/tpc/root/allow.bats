#!/usr/bin/env bash

# The option allow of ofs.tpc on the source server of a third-party copy over
# root:// selects the destinations which can read a file. The destination
# server runs xrdcp with unix authentication, thus its name and its group are
# the name and the effective group of the user of the test.

load ../../setup/server.bash

# A copy which hangs would wait for the time limit of CTest. A copy takes
# less than one second.
# shellcheck disable=SC2034 # BATS reads it
BATS_TEST_TIMEOUT=60

setup_file() {
	start_server dst tpc.cfg
	TPC_DN=$(id -un) start_server srcuser tpc.cfg allow-dn.cfg
	TPC_DN=nobody-of-tpc start_server srcother tpc.cfg allow-dn.cfg
	# A group without a name, as in a container with any GID, cannot be
	# allowed, thus the tests of groups skip.
	if GROUP=$(id -gn 2> /dev/null); then
		TPC_GROUP=$GROUP start_server srcgroup tpc.cfg allow-group.cfg
		# A part of the name of the group is another group. A name of
		# one character has no part which is a name.
		if [ ${#GROUP} -gt 1 ]; then
			TPC_GROUP=${GROUP%?} start_server srcpart tpc.cfg allow-group.cfg
		fi
	fi
}

teardown_file() {
	stop_servers
}

setup() {
	N=$BATS_TEST_NUMBER
	local data
	for data in "$SRCUSER_DATA" "$SRCOTHER_DATA" "${SRCGROUP_DATA-}" \
		"${SRCPART_DATA-}"; do
		[ -z "$data" ] || echo 'source content' > "$data/file_src$N"
	done
}

@test "a copy from a source which allows the name of the destination succeeds" {
	run -0 xrdcp -T only "$SRCUSER_URL//file_src$N" "$DST_URL//file_dst$N"
	run -0 cmp "$SRCUSER_DATA/file_src$N" "$DST_DATA/file_dst$N"
}

@test "an option after the parameters of allow applies" {
	run -0 xrdcp -T only "$SRCUSER_URL//file_src$N" "$DST_URL//file_dst$N"
	run -0 grep -F "granted tpc access" <(server_log srcuser)
}

@test "a copy from a source which allows another name fails" {
	run ! xrdcp -T only "$SRCOTHER_URL//file_src$N" "$DST_URL//file_dst$N"
	assert_output --partial 'dest not authorized for tpc'
}

@test "a copy from a source which allows the group of the destination succeeds" {
	[ -n "${SRCGROUP_URL-}" ] || skip "the group has no name"
	run -0 xrdcp -T only "$SRCGROUP_URL//file_src$N" "$DST_URL//file_dst$N"
	run -0 cmp "$SRCGROUP_DATA/file_src$N" "$DST_DATA/file_dst$N"
}

@test "a directive after a line which ends with the parameters of allow applies" {
	[ -n "${SRCGROUP_URL-}" ] || skip "the group has no name"
	run -0 xrdcp -T only "$SRCGROUP_URL//file_src$N" "$DST_URL//file_dst$N"
	run -0 grep -F "granted tpc access" <(server_log srcgroup)
}

@test "a copy from a source which allows a part of the group name fails" {
	[ -n "${SRCPART_URL-}" ] || skip "the group has no name of two characters or more"
	run ! xrdcp -T only "$SRCPART_URL//file_src$N" "$DST_URL//file_dst$N"
	assert_output --partial 'dest not authorized for tpc'
}

@test "a server with allow without parameters does not start" {
	run ! start_server srcempty tpc.cfg allow-empty.cfg
	assert_output --partial 'tpc allow parms not specified'
}

@test "a server with an unknown word after the parameters of allow does not start" {
	run ! start_server srctypo tpc.cfg allow-typo.cfg
	assert_output --partial 'invalid tpc allow parameter - groupp'
}
