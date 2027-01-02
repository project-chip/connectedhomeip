# Copyright (c) 2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from helper.cirque_unit_stubs import install_cirque_runtime_stubs  # noqa: E402

install_cirque_runtime_stubs()

import AndroidBleThreadSilabsLockBusyTest as busy_test  # noqa: E402
from helper.paths import CHIP_SILABS_LOCK_APP_ESC  # noqa: E402


class SilabsLockBusyHarnessContractTest(unittest.TestCase):
    def test_harness_binds_silabs_lock_app(self):
        harness = busy_test.TestAndroidBleThreadSilabsLockBusy()
        self.assertEqual(harness._get_end_device_binary_esc(), CHIP_SILABS_LOCK_APP_ESC)


if __name__ == '__main__':
    unittest.main()
