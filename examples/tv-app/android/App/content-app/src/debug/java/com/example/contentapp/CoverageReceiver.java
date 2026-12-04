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

package com.example.contentapp;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.util.Log;
import java.io.File;
import java.io.FileOutputStream;

public class CoverageReceiver extends BroadcastReceiver {
  @Override
  public void onReceive(Context context, Intent intent) {
    File tmpFile = new File(context.getFilesDir(), "coverage.ec.tmp");
    File outFile = new File(context.getFilesDir(), "coverage.ec");
    if (tmpFile.exists()) tmpFile.delete();
    if (outFile.exists() && !outFile.delete()) {
      Log.w("CoverageReceiver", "Failed to remove stale JaCoCo file: " + outFile.getAbsolutePath());
    }
    try {
      Class<?> rt = Class.forName("org.jacoco.agent.rt.RT");
      Object agent = rt.getMethod("getAgent").invoke(null);
      byte[] data =
          (byte[])
              Class.forName("org.jacoco.agent.rt.IAgent")
                  .getMethod("getExecutionData", boolean.class)
                  .invoke(agent, false);
      try (FileOutputStream fos = new FileOutputStream(tmpFile)) {
        fos.write(data);
      }
      if (tmpFile.renameTo(outFile)) {
        Log.i("CoverageReceiver", "JaCoCo coverage dumped to " + outFile.getAbsolutePath());
      } else {
        Log.e(
            "CoverageReceiver",
            "Failed to rename JaCoCo coverage file to " + outFile.getAbsolutePath());
        tmpFile.delete();
      }
    } catch (Throwable t) {
      Log.e("CoverageReceiver", "Failed to dump JaCoCo coverage", t);
    }
    try {
      Class<?> clazz = Class.forName("chip.platform.AndroidChipPlatform");
      clazz.getMethod("flushCoverageProfile", Context.class).invoke(null, context);
      Log.i("CoverageReceiver", "Native coverage flushed.");
    } catch (Throwable t) {
      Log.e("CoverageReceiver", "Failed to flush native coverage", t);
    }
  }
}
