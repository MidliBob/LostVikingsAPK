"""Opt-in standalone regression: set VIKINGS_TEST_EXE to a built port executable."""
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent


class ChunkFatalTest(unittest.TestCase):
    def run_bad_chunk(self, offsets, any_status=False):
        exe = Path(os.environ['VIKINGS_TEST_EXE']).resolve()
        with tempfile.TemporaryDirectory(prefix='vikings-chunk-fatal-') as tmp:
            directory = Path(tmp)
            # The executable also searches its own directory for DATA.DAT.
            shutil.copy2(exe, directory / exe.name)
            for name in ('DATA.DAT', 'ds_static.bin', 'exe_static.bin'):
                shutil.copy2(ROOT / name, directory / name)
            with (directory / 'DATA.DAT').open('r+b') as archive:
                archive.seek(4 * 4)
                offset = struct.unpack('<I', archive.read(4))[0]
                archive.seek(4 * 4)
                archive.write(struct.pack('<II', *offsets(offset)))
            env = os.environ.copy()
            env.update(V2_CONTENT='0', SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
            env.pop('V2_ASSETS_DIR', None)
            env.pop('V2_EXE_STATIC', None)
            result = subprocess.run([str(directory / exe.name), '--max-frames=30'],
                                    cwd=directory, env=env, capture_output=True, timeout=30)
            output = result.stdout + result.stderr
            if not any_status:
                self.assertEqual(result.returncode, 0, output[-4000:])
            return output

    @unittest.skipUnless(os.environ.get('VIKINGS_TEST_EXE'), 'set VIKINGS_TEST_EXE to run')
    def test_oversized_chunk_aborts_startup(self):
        output = self.run_bad_chunk(lambda offset: (offset, offset + 0xB080))
        self.assertIn(b'V2-CHUNK-FATAL: id=0x4', output)
        self.assertIn(b'*** An Error has occured', output)
        self.assertNotIn(b'V2-STARTUP: complete', output)
        self.assertNotIn(b'max-frames reached', output)

    @unittest.skipUnless(os.environ.get('VIKINGS_TEST_EXE'), 'set VIKINGS_TEST_EXE to run')
    def test_offset_behind_the_file_is_no_read_error(self):
        # An entry whose offset lies behind the file's end is no error to DOS: INT 21h/42h sets the position
        # to any 32-bit offset, 3Fh reads nothing there and clears CF, and the original (sub_10982) tests CF
        # alone — the load goes on with the size word and the stream the load before left. So the reader's
        # 2CE7h exit ("Unable to read data file") is not taken; what the game makes of the bytes it then
        # decompresses is the original's own. (On Windows, whose long has 32 bits, this offset made the C
        # library's seek fail, and the reader took that for DOS's error 19h.)
        output = self.run_bad_chunk(lambda offset: (0xFFFFFFFF, 0), any_status=True)
        self.assertNotIn(b'Unable to read data file', output)
        self.assertNotIn(b'Error code is: 0019', output)



if __name__ == '__main__':
    unittest.main()
