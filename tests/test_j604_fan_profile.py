"""The j604 fan profile keeps running while the kernel's fan guard holds the fan."""
import errno
import hashlib
import importlib.util
from pathlib import Path
import re
import unittest
from unittest import mock

PACKAGE = Path(__file__).resolve().parents[1] / 'packages/aurora-j604-fan-profile'
spec = importlib.util.spec_from_file_location('j604_fan_profile', PACKAGE / 'j604-fan-profile.py')
profile = importlib.util.module_from_spec(spec)
spec.loader.exec_module(profile)


class GuardRefusalTests(unittest.TestCase):
    def refuse(self, code):
        return mock.patch.object(profile.os, 'write', side_effect=OSError(code, 'refused'))

    def setUp(self):
        for name, value in (('open', 3), ('close', None)):
            patcher = mock.patch.object(profile.os, name, return_value=value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def test_guard_refusal_is_not_an_error(self):
        for code in (errno.EAGAIN, errno.EBUSY):
            with self.subTest(errno.errorcode[code]), self.refuse(code):
                self.assertFalse(profile.write_target('fan1_target', 4500))
                profile.release('fan1_target')

    def test_other_errors_still_stop_the_service(self):
        for code in (errno.EIO, errno.EINVAL, errno.ENODEV):
            with self.subTest(errno.errorcode[code]), self.refuse(code):
                with self.assertRaises(OSError):
                    profile.write_target('fan1_target', 4500)
                with self.assertRaises(OSError):
                    profile.release('fan1_target')

    def test_accepted_target(self):
        with mock.patch.object(profile.os, 'write', side_effect=lambda _fd, data: len(data)) as write:
            self.assertTrue(profile.write_target('fan1_target', 4500))
        write.assert_called_once_with(3, b'4500\n')


class PackageTests(unittest.TestCase):
    def test_checksums_match_the_sources(self):
        recipe = (PACKAGE / 'PKGBUILD').read_text()
        names, sums = (re.findall(r"'([^']+)'", re.search(rf'^{key}=\((.*?)\)', recipe, re.M | re.S)[1])
                       for key in ('source', 'sha256sums'))
        self.assertEqual(sums, [hashlib.sha256((PACKAGE / name).read_bytes()).hexdigest() for name in names])


if __name__ == '__main__':
    unittest.main()
