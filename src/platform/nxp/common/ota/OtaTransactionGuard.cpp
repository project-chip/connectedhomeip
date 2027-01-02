/*
 *
 *    Copyright (c) 2026 NXP
 *    SPDX-License-Identifier: BSD-3-Clause
 *
 *    Serializes OTA transaction processing (Idle task) against OTA teardown
 *    (Abort in a task context). This is a Matter/platform layer guard; it does
 *    not change the SDK OTA implementation.
 */

#include "OtaTransactionGuard.h"

#include <assert.h>

static OSA_MUTEX_HANDLE_DEFINE(sOtaTransactionMutex);
static bool sOtaTransactionMutexCreated = false;

extern "C" {

bool OtaTransactionGuardInit(void)
{
    if (!sOtaTransactionMutexCreated)
    {
        if (OSA_MutexCreate((osa_mutex_handle_t) sOtaTransactionMutex) != KOSA_StatusSuccess)
        {
            return false;
        }
        sOtaTransactionMutexCreated = true;
    }

    return true;
}

void OtaTransactionGuardLock(void)
{
    assert(sOtaTransactionMutexCreated);

    osa_status_t status = OSA_MutexLock((osa_mutex_handle_t) sOtaTransactionMutex, osaWaitForever_c);
    assert(status == KOSA_StatusSuccess);
    (void) status;
}

bool OtaTransactionGuardTryLock(void)
{
    if (!sOtaTransactionMutexCreated)
    {
        return false;
    }

    /* Do not block the Idle hook when task-context teardown owns the guard. */
    return OSA_MutexLock((osa_mutex_handle_t) sOtaTransactionMutex, osaWaitNone_c) == KOSA_StatusSuccess;
}

void OtaTransactionGuardUnlock(void)
{
    if (!sOtaTransactionMutexCreated)
    {
        return;
    }

    osa_status_t status = OSA_MutexUnlock((osa_mutex_handle_t) sOtaTransactionMutex);
    assert(status == KOSA_StatusSuccess);
    (void) status;
}

} /* extern "C" */
