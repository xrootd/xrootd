#!/usr/bin/env python3
# Copyright (c) 2026 by the XRootD Collaboration. LGPL-3.0-or-later.
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import uuid

from mock_tape import ARCHIVE_QUERY, Tape, atomic_json, parse_files


class MockTapeTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.tape = Tape(self.root)
        (self.tape.archive / 'file').write_text('archived data')
        self.id = str(uuid.uuid4())
        self.files = [{'path': '/file', 'diskLifetime': 'PT1H',
                       'targetedMetadata': {'test': {'activity': 'analysis'}}}]

    def stage(self, request=None):
        request = request or self.id
        self.tape.mutate(request, 'stage', self.files, request + ':1')
        return request

    def test_stage_and_restart(self):
        self.stage()
        result = Tape(self.root).query(self.id, self.files)
        self.assertTrue(result['known'])
        self.assertEqual(result['files'][0]['state'], 'COMPLETED')
        self.assertEqual(result['acknowledged'], [self.id + ':1'])
        file = self.tape.read(self.id)['files'][0]
        self.assertEqual(file['diskLifetime'], 'PT1H')
        self.assertEqual((self.tape.disk / 'file').read_text(),
                         'archived data')

    def test_replay_after_lost_acknowledgement(self):
        atomic_json(self.root / 'control.json', {'failAfterAccept': True})
        with self.assertRaises(RuntimeError):
            self.stage()
        self.stage()  # same operation is accepted exactly once by this mock
        self.assertEqual(len(self.tape.read(self.id)['operations']), 1)
        with self.assertRaises(ValueError):
            self.tape.mutate(self.id, 'cancel', self.files, self.id + ':1')

    def test_subset_cancel_is_atomic_and_pending_only(self):
        atomic_json(self.root / 'control.json', {'hold': True})
        self.stage()
        with self.assertRaises(ValueError):
            self.tape.mutate(self.id, 'cancel',
                             self.files + [{'path': '/other'}], self.id + ':2')
        result = self.tape.query(self.id, self.files)
        self.assertEqual(result['files'][0]['state'], 'STARTED')
        self.tape.mutate(self.id, 'cancel', self.files, self.id + ':2')
        result = self.tape.query(self.id, self.files)
        self.assertEqual(result['files'][0]['state'], 'CANCELLED')
        self.assertFalse((self.tape.disk / 'file').exists())

    def test_release_preserves_other_request_pins(self):
        self.stage()
        other = self.stage(str(uuid.uuid4()))
        self.tape.mutate(self.id, 'evict', self.files, self.id + ':2')
        self.assertTrue((self.tape.disk / 'file').exists())
        self.tape.mutate(other, 'evict', self.files, other + ':2')
        self.assertFalse((self.tape.disk / 'file').exists())
        self.assertTrue((self.tape.archive / 'file').exists())
        result = self.tape.query(self.id, self.files)
        self.assertEqual(result['files'][0]['state'], 'COMPLETED')

    def test_staging_does_not_replace_another_logical_file(self):
        (self.tape.archive / 'file.staging').write_text('separate data')
        files = [{'path': '/file.staging'}, {'path': '/file'}]
        self.tape.mutate(self.id, 'stage', files, self.id + ':1')
        self.assertEqual((self.tape.disk / 'file.staging').read_text(),
                         'separate data')
        self.assertEqual((self.tape.disk / 'file').read_text(),
                         'archived data')

    def test_released_pending_recall_does_not_repin(self):
        control = self.root / 'control.json'
        atomic_json(control, {'hold': True})
        self.stage()
        self.tape.mutate(self.id, 'evict', self.files, self.id + ':2')
        atomic_json(control, {})
        other = self.stage(str(uuid.uuid4()))

        result = Tape(self.root).query(self.id, self.files)
        self.assertEqual(result['files'][0]['state'], 'COMPLETED')
        self.assertTrue((self.tape.disk / 'file').is_file())
        self.tape.mutate(other, 'evict', self.files, other + ':2')
        self.assertFalse((self.tape.disk / 'file').exists())

    def test_interrupted_eviction_resumes_on_replay_or_query(self):
        for recover_by_query in (False, True):
            with self.subTest(recover_by_query=recover_by_query):
                request = self.stage(str(uuid.uuid4()))
                operation = request + ':2'
                with patch.object(self.tape, 'evict_unpinned',
                                  side_effect=OSError('interrupted cleanup')):
                    with self.assertRaises(OSError):
                        self.tape.mutate(request, 'evict', self.files,
                                         operation)
                self.assertTrue((self.tape.disk / 'file').is_file())

                restarted = Tape(self.root)
                if recover_by_query:
                    result = restarted.query(request, self.files)
                    self.assertIn(operation, result['acknowledged'])
                else:
                    restarted.mutate(request, 'evict', self.files, operation)
                self.assertFalse((self.tape.disk / 'file').exists())
                self.assertNotIn('evictPending', restarted.read(request))
                with patch.object(restarted, 'evict_unpinned') as cleanup:
                    restarted.mutate(request, 'evict', self.files, operation)
                    cleanup.assert_not_called()

    def test_missing_and_empty_archive_files_fail_individually(self):
        (self.tape.archive / 'empty').touch()
        files = [{'path': '/file'}, {'path': '/missing'}, {'path': '/empty'}]
        self.tape.mutate(self.id, 'stage', files, self.id + ':1')
        result = self.tape.query(self.id, files)
        self.assertEqual([f['state'] for f in result['files']],
                         ['COMPLETED', 'FAILED', 'FAILED'])

    def test_locality_and_unknown(self):
        self.assertFalse(self.tape.query(self.id, self.files)['known'])
        result = self.tape.query(ARCHIVE_QUERY, self.files)
        self.assertEqual(result['files'][0]['locality'], 'TAPE')
        self.stage()
        result = self.tape.query(ARCHIVE_QUERY, self.files)
        self.assertEqual(result['files'][0]['locality'], 'DISK_AND_TAPE')

    def test_distinct_metadata_and_credential_boundary(self):
        meta = json.dumps({'diskLifetime': 'PT1H'}).encode().hex()
        operation = f'&xrd.prepare.operation={self.id}:1'
        files, op = parse_files([f'/a?xrd.prepare.file={meta}{operation}',
                                 f'/b?xrd.prepare.file=7b7d{operation}'])
        self.assertEqual(files, [{'path': '/a', 'diskLifetime': 'PT1H'},
                                 {'path': '/b'}])
        self.assertEqual(op, self.id + ':1')
        for bad in ['/a?authz=secret', '/../a', '/a\n/b']:
            with self.assertRaises(ValueError):
                parse_files([bad])


if __name__ == '__main__':
    unittest.main()
