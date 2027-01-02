/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
 *
 *    Licensed under the Apache License, Version 2.0 (the "License");
 *    you may not use this file except in compliance with the License.
 *    You may obtain a copy of the License at
 *
 *        http://www.apache.org/licenses/LICENSE-2.0
 *
 *    Unless required by applicable law or agreed to in writing, software
 *    distributed under the License is distributed on an "AS IS" BASIS,
 *    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *    See the License for the specific language governing permissions and
 *    limitations under the License.
 */

#pragma once

#include <lib/core/CHIPCallback.h>
#include <lib/core/CHIPError.h>
#include <lib/support/Span.h>
#include <lib/support/ThreadOperationalDataset.h>

#include <cstddef>
#include <cstdint>

namespace chip {
namespace DeviceLayer {

/**
 * Interface between the Thread Border Router Management cluster and the Thread Border Router it
 * manages.
 *
 * The driver models the state of the Border Router (its datasets, the interface state, its name and
 * Border Agent ID) and offers a few operations on the active and pending datasets. It has no
 * Matter semantics: the cluster owns the fail-safe handling, command preconditions, status codes
 * and the persisted record of an uncommitted dataset, and reverts that dataset itself.
 *
 * Lifecycle: the cluster calls OnStartup() at the start of its Startup(), before it is started,
 * and OnShutdown() at the end of its Shutdown(), after it has stopped. Every OnStartup() is
 * followed by exactly one OnShutdown() before the next OnStartup(), also when Startup() fails. One
 * cluster may go through several startup/shutdown cycles. The Listener passed to OnStartup() stays
 * valid until OnShutdown() returns. Between the two calls the driver may call the Listener and
 * must expect calls from the cluster; it must not call the Listener after OnShutdown(). Values the
 * driver pushes during OnStartup() are initial state and generate no reports. The hooks only
 * store or clear the Listener and push state; they should not acquire or release resources: the
 * driver's own lifecycle is managed by the application, independent of the cluster.
 * (NetworkCommissioning's driver Init() / Shutdown() is an older form of the same pattern.)
 *
 * Locking: the cluster calls the driver only with the Matter stack lock held, and the driver calls
 * the Listener and invokes completions only with the stack lock held.
 *
 * Asynchronous operations (SetActiveDataset, ClearActiveDataset, SetPendingDataset) follow the
 * "exactly once" contract for callbacks (see CHIPCallback.h). The cluster may call back into the
 * driver (e.g. GetDataset()) from a completion, including one invoked from within the operation's
 * own call, so the driver invokes completions with no locks held that its own methods take, and
 * with its own state consistent.
 *
 * At most one operation is in flight: the cluster does not start an operation while another one's
 * callback is still registered, except that it may cancel an in-flight SetActiveDataset or
 * SetPendingDataset and then call ClearActiveDataset, possibly with an OnShutdown() and OnStartup()
 * in between. The clear must then override the effects of the cancelled operation if that
 * operation is still running in the stack.
 */
class ThreadBorderRouterDriver
{
public:
    using OnComplete         = void (*)(void * context, CHIP_ERROR error);
    using CompletionCallback = Callback::Callback<OnComplete>;

    enum class DatasetType : uint8_t
    {
        kActive,
        kPending,
    };

    static constexpr size_t kBorderRouterNameMaxLength = 63;
    static constexpr size_t kBorderAgentIdLength       = 16;

    using BorderAgentId = FixedByteSpan<kBorderAgentIdLength>;

    /**
     * Receives state changes from the driver. Implemented by the cluster.
     *
     * Each On...Changed method MUST be called whenever the value changes in the stack (not when
     * the change was requested). Calls without a change are allowed; the listener ignores values
     * it already has. Before the first call, InterfaceEnabled reads false, and BorderRouterName and
     * BorderAgentID cannot be read, so the driver pushes them from OnStartup() if it can, otherwise
     * as soon as the stack provides them.
     */
    class Listener
    {
    public:
        /// Reports whether the Thread interface is enabled. Must be true after a successful
        /// SetActiveDataset(). The recommended meaning is that Thread is enabled on the interface,
        /// i.e. the Border Router is operating on, or trying to attach to, a Thread network.
        virtual void OnInterfaceEnabledChanged(bool enabled) = 0;

        /// Reports the Border Router name (1 to kBorderRouterNameMaxLength characters). The span is only valid for the call.
        virtual void OnBorderRouterNameChanged(CharSpan name) = 0;

        /// Reports the Border Agent ID.
        virtual void OnBorderAgentIdChanged(BorderAgentId borderAgentId) = 0;

        /// Reports that the dataset of the given type may have changed; the listener reads it back
        /// via GetDataset(). Also required after GetDataset() returned an error other than
        /// CHIP_ERROR_NOT_FOUND, once the dataset can be read again, even if it did not change.
        virtual void OnDatasetChanged(DatasetType type) = 0;

    protected:
        ~Listener() = default;
    };

    virtual ~ThreadBorderRouterDriver() = default;

    /**
     * Called by the cluster at the start of its Startup(); see the lifecycle notes above.
     */
    virtual void OnStartup(Listener & listener) = 0;

    /**
     * Called by the cluster at the end of its Shutdown(); see the lifecycle notes above. The
     * listener handle disambiguates the calls if one object implements several driver or delegate
     * interfaces.
     */
    virtual void OnShutdown(Listener & listener) {}

    /**
     * Returns the Thread version, as defined for the Version TLV in the Thread specification.
     *
     * Constant for the lifetime of the driver, and callable at any time, also before OnStartup().
     */
    virtual uint16_t GetThreadVersion() = 0;

    /**
     * Reads the active or pending dataset.
     *
     * The pending dataset is reported as the stack has it, independent of whether the Border Router
     * supports SetPendingDataset() (it can arrive from the Thread network).
     *
     * @retval CHIP_ERROR_NOT_FOUND  No dataset of this type is configured. A driver that cannot
     *                               read the pending dataset on its platform returns this too.
     * @retval other errors          The dataset could not be read (stack not ready, IPC failure,
     *                               ...). The driver MUST then call Listener::OnDatasetChanged()
     *                               for this type once the dataset can be read again.
     */
    virtual CHIP_ERROR GetDataset(Thread::OperationalDataset & dataset, DatasetType type) = 0;

    /**
     * Configures the given dataset as the active dataset and attaches to the Thread network.
     *
     * Only called when the cluster's ActiveDatasetTimestamp is null, i.e. the last GetDataset() for the
     * active dataset returned CHIP_ERROR_NOT_FOUND. Completes when the Thread stack
     * is attached in some role with this dataset, i.e. it joined an existing partition or formed a
     * new one. The dataset view is only valid for the duration of the call.
     *
     * Errors are returned or passed to the completion. The first three mean that the driver has not
     * changed any state:
     * @retval CHIP_ERROR_INVALID_ARGUMENT  The stack does not accept the dataset.
     * @retval CHIP_ERROR_INCORRECT_STATE   An active dataset is configured already.
     * @retval CHIP_ERROR_BUSY              The stack cannot take the operation now, but may later.
     * @retval other errors                 The dataset may have been partly applied. The cluster
     *                                      clears it when the fail-safe expires.
     */
    virtual CHIP_ERROR SetActiveDataset(Thread::OperationalDatasetView dataset, CompletionCallback::Owned onComplete) = 0;

    /**
     * Removes the active dataset: detaches from the Thread network, brings the interface down and
     * forgets the dataset. Completes when the active dataset is gone from the stack.
     *
     * Unconditional and idempotent. Also called during the cluster's Startup(), possibly before the
     * Thread stack is ready; a driver whose platform needs that defers the work internally. A stack
     * that is not ready yet MUST NOT be reported as an error: an error is final, it means the
     * driver gave up, and the cluster does not retry. Must work while the interface is disabled.
     */
    virtual CHIP_ERROR ClearActiveDataset(CompletionCallback::Owned onComplete) = 0;

    /**
     * Returns whether the driver implements SetPendingDataset(). Drivers override the two together.
     * Reading the pending dataset via GetDataset() does not depend on this.
     *
     * Constant for the lifetime of the driver, and callable at any time, also before OnStartup().
     * A driver that implements SetPendingDataset() should let the product maker turn it off, e.g.
     * via a constructor parameter.
     */
    virtual bool SupportsSetPendingDataset() { return false; }

    /**
     * Sends the given pending dataset to the Leader of the Thread network. Only called if
     * SupportsSetPendingDataset() returns true.
     *
     * Completes when the Leader accepted or rejected the dataset; it never waits for the delay
     * timer. A driver that only sets the pending dataset locally may complete immediately. The
     * dataset view is only valid for the duration of the call.
     *
     * Errors are returned or passed to the completion:
     * @retval CHIP_ERROR_INVALID_ARGUMENT  The stack or the Leader does not accept the dataset.
     * @retval CHIP_ERROR_INCORRECT_STATE   The Border Router is in the wrong state, e.g. not attached.
     * @retval CHIP_ERROR_BUSY              The stack cannot take the operation now, but may later.
     */
    virtual CHIP_ERROR SetPendingDataset(Thread::OperationalDatasetView dataset, CompletionCallback::Owned onComplete)
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }

    /**
     * Makes the active dataset set by SetActiveDataset() persistent. Called when commissioning
     * completes; may be called while that SetActiveDataset() is still in flight, and then applies
     * to its dataset. Errors are logged only.
     *
     * Optional. The most robust driver keeps a dataset set by SetActiveDataset() transient at the
     * system level and does the work here: a reboot or crash during the fail-safe then never
     * brings the uncommitted network back, not even briefly before Matter starts, and the
     * cluster's own revert is only a second line. Drivers on stacks that persist the dataset
     * immediately rely on the cluster's revert instead and keep the default.
     */
    virtual CHIP_ERROR CommitActiveDataset() { return CHIP_NO_ERROR; }
};

} // namespace DeviceLayer
} // namespace chip
