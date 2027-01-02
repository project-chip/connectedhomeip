/*
 *
 *    Copyright (c) 2026 NXP
 *    SPDX-License-Identifier: BSD-3-Clause
 *
 *    Serializes OTA transaction processing (Idle task) against OTA teardown
 *    (Abort in a task context). This is a Matter/platform layer guard; it does
 *    not change the SDK OTA implementation.
 */

#pragma once

#include <stdbool.h>

#include "fsl_os_abstraction.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Create the guard before the Idle hook can use it. */
bool OtaTransactionGuardInit(void);

/* Blocking lock for task-context OTA teardown. */
void OtaTransactionGuardLock(void);

/* Non-blocking lock for the Idle hook. Returns false when teardown owns it. */
bool OtaTransactionGuardTryLock(void);

/* Release the guard. */
void OtaTransactionGuardUnlock(void);

#ifdef __cplusplus
}
#endif
