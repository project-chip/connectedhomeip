/*
 *   Copyright (c) 2026 Project CHIP Authors
 *   All rights reserved.
 *
 *   Licensed under the Apache License, Version 2.0 (the "License");
 *   you may not use this file except in compliance with the License.
 *   You may obtain a copy of the License at
 *
 *       http://www.apache.org/licenses/LICENSE-2.0
 *
 *   Unless required by applicable law or agreed to in writing, software
 *   distributed under the License is distributed on an "AS IS" BASIS,
 *   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *   See the License for the specific language governing permissions and
 *   limitations under the License.
 */

package com.matter.casting;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import chip.testing.CoverageDumpHelper;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.Set;

public class CoverageReceiver extends BroadcastReceiver {
  private static final Set<String> ALLOWED_ACTIONS =
      Collections.unmodifiableSet(
          new HashSet<>(
              Arrays.asList("com.chip.casting.DUMP_COVERAGE", "com.matter.casting.DUMP_COVERAGE")));

  @Override
  public void onReceive(Context context, Intent intent) {
    CoverageDumpHelper.handleDumpBroadcastAsync(this, context, intent, ALLOWED_ACTIONS);
  }
}
