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

#include <clusters/ThreadBorderRouterManagement/AttributeIds.h>
#include <lib/core/CHIPCallback.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>
#include <lib/support/ThreadOperationalDataset.h>
#include <platform/PlatformManager.h>
#include <platform/ThreadBorderRouterDriver.h>

#include <utility>

namespace chip::app::Clusters {

/**
 * Legacy interface between the Thread Border Router Management cluster and the Border Router. The cluster
 * uses it through the adapter returned by AsDriver().
 *
 * Deprecated: implement DeviceLayer::ThreadBorderRouterDriver instead.
 */
class ThreadBorderRouterManagementDelegate
{
public:
    static constexpr size_t kBorderRouterNameMaxLength = DeviceLayer::ThreadBorderRouterDriver::kBorderRouterNameMaxLength;
    static constexpr size_t kBorderAgentIdLength       = DeviceLayer::ThreadBorderRouterDriver::kBorderAgentIdLength;

    ThreadBorderRouterManagementDelegate()          = default;
    virtual ~ThreadBorderRouterManagementDelegate() = default;

    // Each copy gets its own driver adapter, bound to the copy.
    ThreadBorderRouterManagementDelegate(const ThreadBorderRouterManagementDelegate &) {}
    ThreadBorderRouterManagementDelegate & operator=(const ThreadBorderRouterManagementDelegate &) { return *this; }

    class ActivateDatasetCallback
    {
    public:
        ActivateDatasetCallback()          = default;
        virtual ~ActivateDatasetCallback() = default;
        // If the dataset is set successfully, OnActivateDatasetComplete should be called with CHIP_NO_ERROR when the
        // Border Router is attached to the Thread network.
        // If an error occurs while setting the active dataset, this callback should be called with the error.
        // The error input of this function could be SDK-range error for CHIP error or OpenThread-range error for Thread error.
        virtual void OnActivateDatasetComplete(uint32_t sequenceNum, CHIP_ERROR error) = 0;
    };

    class AttributeChangeCallback
    {
    public:
        AttributeChangeCallback()          = default;
        virtual ~AttributeChangeCallback() = default;
        // If the attributes of the Thread Border Router Management is changed, ReportAttributeChanged should be called.
        virtual void ReportAttributeChanged(AttributeId attributeId) = 0;
    };

    using DatasetType = DeviceLayer::ThreadBorderRouterDriver::DatasetType;

    virtual CHIP_ERROR Init(AttributeChangeCallback * attributeChangeCallback) = 0;

    // Get whether PanChange feature is supported for the Thread BR.
    virtual bool GetPanChangeSupported() = 0;

    // Get the BorderRouterName of the Thread BR, which will also be the service name of Thread BR's MeshCOP service.
    virtual void GetBorderRouterName(MutableCharSpan & borderRouterName) = 0;

    // Get the BorderAgentId of the Thread BR.
    // @return
    //   -CHIP_ERROR_INCORRECT_STATE When Thread stack is not initialized.
    //   -CHIP_ERROR_INVALID_ARGUMENT When the size of borderAgentId is not 16 bytes.
    //   -ThreadErrors When failing to get BorderAgentId.
    virtual CHIP_ERROR GetBorderAgentId(MutableByteSpan & borderAgentId) = 0;

    // Get the Thread version which matches the value mapping defined in the "Version TLV" section of the Thread specification.
    virtual uint16_t GetThreadVersion() = 0;

    // Get whether the associated IEEE 802.15.4 Thread interface is enabled or disabled.
    virtual bool GetInterfaceEnabled() = 0;

    // Get the active dataset or the pending dataset.
    // @return
    //   -CHIP_ERROR_INCORRECT_STATE When Thread stack is not initialized.
    //   -CHIP_ERROR_NOT_FOUND when failing to get the dataset.
    virtual CHIP_ERROR GetDataset(Thread::OperationalDataset & dataset, DatasetType type) = 0;

    // There should be no active dataset configured when calling this API, otherwise we should use SetPendingDataset.
    // The Delegate implementation must store the sequence number and pass it to OnActivateDatasetComplete.
    virtual void SetActiveDataset(const Thread::OperationalDataset & activeDataset, uint32_t sequenceNum,
                                  ActivateDatasetCallback * callback) = 0;

    // This function will check save whether there is active dataset configured.
    virtual CHIP_ERROR CommitActiveDataset() = 0;

    // The function is called when Failsafe timer is triggered or when the Border Router reboots with a previous Failsafe timer
    // started but not disarmed before reboot. The delegate implementation should check whether there is a previous SetActiveDataset
    // request and revert the active dataset set by the previous SetActiveDataset. Since there should be no configured dataset when
    // calling SetActiveDataset, this function will clear the active dataset to allow trying again a new SetActiveDataset operation.
    // The delegate is allowed to call OnActivateDatasetComplete for the previous SetActiveDataset request even after this function
    // is called as the sequence number passed to OnActivateDatasetComplete will be different.
    virtual CHIP_ERROR RevertActiveDataset() = 0;

    virtual CHIP_ERROR SetPendingDataset(const Thread::OperationalDataset & pendingDataset) = 0;

    /**
     * Returns an adapter that makes this delegate usable as a DeviceLayer::ThreadBorderRouterDriver.
     * The adapter is part of this object and has the same lifetime.
     *
     * The first call binds the adapter to the given platform manager, which must be the one the
     * cluster uses. A later call with a different platform manager dies.
     */
    DeviceLayer::ThreadBorderRouterDriver & AsDriver(DeviceLayer::PlatformManager & platformManager = DeviceLayer::PlatformMgr())
    {
        VerifyOrDie(mDriverAdapter.mPlatformManager == nullptr || mDriverAdapter.mPlatformManager == &platformManager);
        mDriverAdapter.mPlatformManager = &platformManager;
        return mDriverAdapter;
    }

private:
    /**
     * Implements DeviceLayer::ThreadBorderRouterDriver on top of the legacy delegate API.
     *
     * Beyond the mapping of each driver method, the adapter keeps two behaviours of the cluster
     * as it was before the driver API, which legacy delegates rely on:
     * - It calls the legacy CommitActiveDataset() on every kCommissioningComplete event, whether
     *   or not the cluster has an uncommitted dataset. (The OpenThread delegate wipes the dataset
     *   at its next Init() unless a commit marked it as configured.)
     * - It re-reads all scalar attributes on every legacy ReportAttributeChanged(), whatever the
     *   attribute ID, and pushes those whose getter succeeds. It does the same, and also reports
     *   the affected dataset as changed, whenever an operation completes, because legacy
     *   delegates were not required to report changes the cluster read back afterwards anyway.
     *
     * The driver CommitActiveDataset() is the default no-op: the legacy commit runs only from the
     * adapter's own kCommissioningComplete handler. Only that keeps the order of the adapter's and
     * the cluster's kCommissioningComplete handlers irrelevant; a real driver commit here would
     * commit twice, in an unspecified order.
     *
     * ClearActiveDataset() maps to the legacy RevertActiveDataset() and returns its error, so it
     * only clears what the legacy delegate itself considers uncommitted.
     *
     * GetDataset() reports an empty dataset as CHIP_ERROR_NOT_FOUND: the legacy API did not require
     * NOT_FOUND for a missing dataset, and the cluster used to read an empty one as null.
     *
     * If the delegate's Init() or the adapter's event handler registration fails, the cluster still
     * starts, but SetActiveDataset() and SetPendingDataset() fail with CHIP_ERROR_INTERNAL, because
     * their completions or the commit may never arrive. ClearActiveDataset() still runs, so that an
     * uncommitted dataset can be reverted.
     *
     * Defined inline so that the platform code constructing legacy delegates does not depend on
     * the cluster library at link time.
     */
    class LegacyDelegateDriver final : public DeviceLayer::ThreadBorderRouterDriver,
                                       private ActivateDatasetCallback,
                                       private AttributeChangeCallback
    {
    public:
        explicit LegacyDelegateDriver(ThreadBorderRouterManagementDelegate & delegate) : mDelegate(delegate) {}

        LegacyDelegateDriver(const LegacyDelegateDriver &)             = delete;
        LegacyDelegateDriver & operator=(const LegacyDelegateDriver &) = delete;

        void OnStartup(Listener & listener) override
        {
            mListener              = &listener;
            CHIP_ERROR handlerErr  = mPlatformManager->AddEventHandler(OnPlatformEvent, reinterpret_cast<intptr_t>(this));
            CHIP_ERROR delegateErr = mDelegate.Init(this);
            LogErrorOnFailure(handlerErr);
            LogErrorOnFailure(delegateErr);
            mStartupFailed = (handlerErr != CHIP_NO_ERROR || delegateErr != CHIP_NO_ERROR);
            PushScalars();
        }

        void OnShutdown(Listener & listener) override
        {
            mPlatformManager->RemoveEventHandler(OnPlatformEvent, reinterpret_cast<intptr_t>(this));
            RETURN_SAFELY_IGNORED mDelegate.Init(nullptr);
            mListener = nullptr;
        }

        uint16_t GetThreadVersion() override { return mDelegate.GetThreadVersion(); }
        bool SupportsSetPendingDataset() override { return mDelegate.GetPanChangeSupported(); }

        CHIP_ERROR GetDataset(Thread::OperationalDataset & dataset, DatasetType type) override
        {
            dataset.Clear();
            ReturnErrorOnFailure(mDelegate.GetDataset(dataset, type));
            VerifyOrReturnError(!dataset.IsEmpty(), CHIP_ERROR_NOT_FOUND);
            return CHIP_NO_ERROR;
        }

        CHIP_ERROR SetActiveDataset(Thread::OperationalDatasetView dataset, CompletionCallback::Owned onComplete) override
        {
            VerifyOrReturnError(!mStartupFailed, CHIP_ERROR_INTERNAL);
            VerifyOrReturnError(mActivation == nullptr, CHIP_ERROR_INCORRECT_STATE);
            Thread::OperationalDataset activeDataset(dataset);
            mActivation            = onComplete.Take();
            mActivation->mContextA = this;
            mActivation->mCancel   = [](Callback::Cancelable * cancelable) {
                static_cast<LegacyDelegateDriver *>(cancelable->mContextA)->mActivation = nullptr;
            };
            mDelegate.SetActiveDataset(activeDataset, ++mSequenceNumber, this);
            return CHIP_NO_ERROR;
        }

        CHIP_ERROR ClearActiveDataset(CompletionCallback::Owned onComplete) override
        {
            CHIP_ERROR err = mDelegate.RevertActiveDataset();
            PushStateAfterOperation(DatasetType::kActive);
            ReturnErrorOnFailure(err);
            onComplete.Invoke(CHIP_NO_ERROR);
            return CHIP_NO_ERROR;
        }

        CHIP_ERROR SetPendingDataset(Thread::OperationalDatasetView dataset, CompletionCallback::Owned onComplete) override
        {
            VerifyOrReturnError(!mStartupFailed, CHIP_ERROR_INTERNAL);
            CHIP_ERROR err = mDelegate.SetPendingDataset(Thread::OperationalDataset(dataset));
            PushStateAfterOperation(DatasetType::kPending);
            ReturnErrorOnFailure(err);
            onComplete.Invoke(CHIP_NO_ERROR);
            return CHIP_NO_ERROR;
        }

    private:
        friend class ThreadBorderRouterManagementDelegate;

        void OnActivateDatasetComplete(uint32_t sequenceNum, CHIP_ERROR error) override
        {
            // Completions of earlier or cancelled activations are dropped.
            VerifyOrReturn(sequenceNum == mSequenceNumber && mActivation != nullptr);
            Callback::Cancelable * cancelable = std::exchange(mActivation, nullptr);
            cancelable->mCancel               = nullptr;
            cancelable->Invalidate();
            PushStateAfterOperation(DatasetType::kActive);
            CompletionCallback::FromCancelable(cancelable)->Invoke(error);
        }

        void ReportAttributeChanged(AttributeId attributeId) override
        {
            VerifyOrReturn(mListener != nullptr);
            PushScalars();
            if (attributeId == ThreadBorderRouterManagement::Attributes::ActiveDatasetTimestamp::Id)
            {
                mListener->OnDatasetChanged(DatasetType::kActive);
            }
            else if (attributeId == ThreadBorderRouterManagement::Attributes::PendingDatasetTimestamp::Id)
            {
                mListener->OnDatasetChanged(DatasetType::kPending);
            }
        }

        void PushStateAfterOperation(DatasetType type)
        {
            VerifyOrReturn(mListener != nullptr);
            PushScalars();
            mListener->OnDatasetChanged(type);
        }

        void PushScalars()
        {
            char nameBuffer[kBorderRouterNameMaxLength] = {};
            MutableCharSpan name(nameBuffer);
            mDelegate.GetBorderRouterName(name);
            if (!name.empty())
            {
                mListener->OnBorderRouterNameChanged(name);
            }

            uint8_t borderAgentIdBuffer[kBorderAgentIdLength] = {};
            MutableByteSpan borderAgentId(borderAgentIdBuffer);
            if (mDelegate.GetBorderAgentId(borderAgentId) == CHIP_NO_ERROR && borderAgentId.size() == kBorderAgentIdLength)
            {
                mListener->OnBorderAgentIdChanged(BorderAgentId(borderAgentIdBuffer));
            }

            mListener->OnInterfaceEnabledChanged(mDelegate.GetInterfaceEnabled());
        }

        static void OnPlatformEvent(const DeviceLayer::ChipDeviceEvent * event, intptr_t arg)
        {
            VerifyOrReturn(event->Type == DeviceLayer::DeviceEventType::kCommissioningComplete);
            LogErrorOnFailure(reinterpret_cast<LegacyDelegateDriver *>(arg)->mDelegate.CommitActiveDataset());
        }

        ThreadBorderRouterManagementDelegate & mDelegate;
        Listener * mListener                            = nullptr;
        Callback::Cancelable * mActivation              = nullptr;
        bool mStartupFailed                             = false;
        DeviceLayer::PlatformManager * mPlatformManager = nullptr; // set by AsDriver()
        uint32_t mSequenceNumber                        = 0;
    };

    LegacyDelegateDriver mDriverAdapter{ *this };
};

} // namespace chip::app::Clusters
