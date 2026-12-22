#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2018-2022 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
import pathlib
import sys
import unittest

import bpy


class FPSDetectionTest(unittest.TestCase):
    def movie_strip(self, filename: str):
        scene = bpy.context.scene
        editor = scene.sequence_editor_create()
        self.addCleanup(scene.sequence_editor_clear)
        return editor.strips.new_movie('test_movie', str(args.testdir / filename), channel=1, frame_start=1)

    def test_T51153(self):
        strip = self.movie_strip('T51153_bad_clip_2.mts')
        self.assertAlmostEqual(strip.fps, 29.97, places=2)

    def test_T53857(self):
        strip = self.movie_strip('T53857_2018-01-22_15-30-49.mkv')
        self.assertAlmostEqual(strip.fps, 30.0, places=2)

    def test_T54148(self):
        strip = self.movie_strip('T54148_magn_0.mkv')
        self.assertAlmostEqual(strip.fps, 1.0, places=2)

    def test_T68091(self):
        strip = self.movie_strip('T68091-invalid-nb_frames-at-10fps.mp4')
        self.assertAlmostEqual(strip.fps, 10.0, places=2)
        self.assertEqual(strip.duration, 10)

    def test_T54834(self):
        strip = self.movie_strip('T54834.ogg')
        self.assertEqual(strip.duration, 50)

    def test_T126866(self):
        strip = self.movie_strip('T126866.mp4')
        self.assertEqual(strip.duration, 361)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--testdir', required=True, type=pathlib.Path)
    args, remaining = parser.parse_known_args(sys.argv[sys.argv.index('--') + 1:])

    unittest.main(argv=sys.argv[0:1] + remaining)
