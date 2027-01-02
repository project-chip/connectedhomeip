/*
 *   Copyright (c) 2023 Project CHIP Authors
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
 *
 */
package com.matter.controller

import chip.devicecontroller.ChipDeviceController
import chip.devicecontroller.ControllerParams

private const val GROUP_ID = 0x0101
// More than CHIP_CONFIG_MAX_FABRICS in CHIPProjectAppConfig.h.
private const val FABRIC_COUNT = 20L

/** Restarts controllers in one process, with and without deleting the fabric on shutdown. */
fun runRestartTest() {
  // Keeps stopped controllers from being finalized while a later one is running.
  val controllers = mutableListOf<ChipDeviceController>()
  // Leaves the option unset when deleteFabricOnShutdown is null, to cover the builder's default.
  fun start(fabricId: Long, deleteFabricOnShutdown: Boolean? = null): ChipDeviceController {
    val builder =
      ControllerParams.newBuilder()
        .setFabricId(fabricId)
        .setUdpListenPort(0)
        .setControllerVendorId(0xFFF1)
    deleteFabricOnShutdown?.let { builder.setDeleteFabricOnShutdown(it) }
    return ChipDeviceController(builder.build()).also { controllers.add(it) }
  }

  // Unset or false: the fabric index and group data survive restarts.
  val first = start(1)
  val fabricIndex = first.getFabricIndex()
  check(first.addGroup(GROUP_ID, "restart")) { "Failed to add group" }
  first.shutdownCommissioning()
  for (option in listOf(null, false, null)) {
    val controller = start(1, option)
    check(controller.getFabricIndex() == fabricIndex) { "Fabric index changed after restart" }
    check(GROUP_ID in controller.getAvailableGroupIds()) { "Group lost after restart" }
    controller.shutdownCommissioning()
  }

  // Opt-in: the fabric and its group data are gone after shutdown.
  start(1, true).shutdownCommissioning()
  val recreated = start(1, true)
  check(GROUP_ID !in recreated.getAvailableGroupIds()) { "Group survived fabric deletion" }
  recreated.shutdownCommissioning()

  // Opt-in: using more fabrics than the table holds, one at a time, does not fill it.
  for (fabricId in 1..FABRIC_COUNT) {
    start(fabricId, true).shutdownCommissioning()
  }
  println("Restart test passed with ${controllers.size} controllers")
}
