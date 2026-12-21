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

#include <app/clusters/service-area-server/ServiceAreaCluster.h>
#include <clusters/RvcOperationalState/Enums.h>
#include <device/capabilities/service-area/impl/LoggingServiceAreaStorageDelegate.h>
#include <device/types/robotic-vacuum-cleaner/RoboticVacuumCleaner.h>
#include <lib/support/TimerDelegate.h>
#include <oob-accessors/clusters/RvcOOBAccessor.h>
#include <platform/DiagnosticDataProvider.h>
#include <string>

namespace chip::app {

// PhysicalDockState tracks whether the simulated robot is on the charging dock, independently of
// RvcOperationalState. This is needed because HandleResumeStateCallback() can move the reported
// operational state straight to Running while the robot is still physically on the dock, so a
// later HandleCharging()/HandleCharged() call still needs to know the dock contact never changed.
//
/*
 *                                   +-------------------+
 * +-------------------------------->|     kOffDock      |<---------------------------------------+
 *                                   +-------------------+
 * |                 |                                     |                                       |
 * |                 | Placed on dock manually             | Homing found the charger              |
 * |                 | (HandleDocked())                    | (HandleChargerFound())                |
 * |                 v                                     v                                       |
 * |             +-----------+                           +-----------------+                       |
 * |             |  kOnDock  |                           | kOnDockCharging |                       |
 * |             +-----------+                           +-----------------+                       |
 * |                          -- dock contact made, starts charging -->                            |
 * |                          (HandleCharging())                                                   |
 * |                          <- charging finished, robot stays docked --                          |
 * |                          (HandleCharged(), RunMode == Idle)                                   |
 * |                 |                                     |                                       |
 * |                 | Robot leaves the dock to            | Robot leaves the dock to              |
 * |                 | resume cleaning/mapping             | resume cleaning/mapping               |
 * |                 | (Resume(), or                       | (Resume(), or                         |
 * |                 |  HandleCharged() mid-task)          |  HandleCharged() mid-task)            |
 * +                 +                                     +                                       +
 * +------------------------------------------------------------------------------------------------
 */
enum class PhysicalDockState : uint8_t
{
    kOffDock,
    kOnDock,
    kOnDockCharging,
};

class SimulatedRoboticVacuumCleaner;

// ModeBase::AppDelegate can only be implemented once per class, but RunMode and CleanMode each
// need their own instance. This adapter holds no state of its own; it just forwards into the
// mode-specific method below, which shares the rest of the simulation's state directly.
class RunModeDelegateAdapter : public Clusters::ModeBase::AppDelegate
{
public:
    explicit RunModeDelegateAdapter(SimulatedRoboticVacuumCleaner & owner) : mOwner(owner) {}
    CHIP_ERROR Init() override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetModeLabelByIndex(uint8_t modeIndex, MutableCharSpan & label) override;
    CHIP_ERROR GetModeValueByIndex(uint8_t modeIndex, uint8_t & value) override;
    CHIP_ERROR GetModeTagsByIndex(uint8_t modeIndex,
                                  DataModel::List<Clusters::detail::Structs::ModeTagStruct::Type> & modeTags) override;
    void HandleChangeToMode(uint8_t newMode, Clusters::ModeBase::Commands::ChangeToModeResponse::Type & response) override;

private:
    SimulatedRoboticVacuumCleaner & mOwner;
};

/// Holds the Run Mode AppDelegate adapter. A base class of SimulatedRoboticVacuumCleaner so the
/// member is constructed before RoboticVacuumCleaner stores the reference, and so
/// ModeBase::AppDelegate stays off the simulation's public base list (ModeBaseCluster never calls
/// Init(), so inheriting the adapter directly would silently override the ServiceArea Init()).
/// The member is named mRunModeAppDelegate because RoboticVacuumCleaner has its own private
/// mRunModeDelegate; an unqualified lookup of that name here would be ambiguous.
class SimulatedRoboticVacuumCleanerRunModeParts
{
protected:
    explicit SimulatedRoboticVacuumCleanerRunModeParts(SimulatedRoboticVacuumCleaner & owner) : mRunModeAppDelegate(owner) {}

    RunModeDelegateAdapter mRunModeAppDelegate;
};

// Single "fake robot vacuum" that implements every mandatory RVC delegate interface itself, so
// the simulation logic shares state directly as methods on one class instead of coordinating
// several delegate objects through setters and callbacks.
//
// It also simulates accelerated real-world behavior: once cleaning/mapping starts, it completes
// on its own after kActivitySimulationDurationSec; once charging starts, it completes on its own
// after kChargingSimulationDurationSec. The named-pipe entry points below remain available so
// tests can still drive (or pre-empt) these transitions manually.
class SimulatedRoboticVacuumCleaner : private SimulatedRoboticVacuumCleanerRunModeParts,
                                      public Clusters::OperationalState::OperationalStateCluster::Delegate,
                                      public RoboticVacuumCleaner,
                                      public Clusters::ServiceArea::Delegate,
                                      public RvcSimulationDelegate,
                                      public TimerContext
{
public:
    struct Context
    {
        TimerDelegate & timerDelegate;
        Clusters::IdentifyDelegate & identifyDelegate;
        DeviceLayer::DiagnosticDataProvider & diagnosticDataProvider;
    };

    explicit SimulatedRoboticVacuumCleaner(const Context & context);
    ~SimulatedRoboticVacuumCleaner() override;

    void Unregister(CodeDrivenDataModelProvider & provider) override;

    Clusters::ServiceArea::ServiceAreaCluster & GetServiceAreaCluster() { return mServiceAreaCluster.Cluster(); }
    Clusters::ModeBaseCluster & CleanMode() { return mCleanModeCluster.Cluster(); }

    // -- TimerContext --
    void TimerFired() override;

    // -- OperationalState::Delegate --
    DataModel::Nullable<uint32_t> GetCountdownTime() override { return DataModel::NullNullable; }
    CHIP_ERROR GetOperationalStateAtIndex(size_t index,
                                          Clusters::OperationalState::GenericOperationalState & operationalState) override;
    CHIP_ERROR GetOperationalPhaseAtIndex(size_t /* index */, MutableCharSpan & /* operationalPhase */) override
    {
        return CHIP_ERROR_NOT_FOUND;
    }
    void HandlePauseStateCallback(Clusters::OperationalState::GenericOperationalError & err) override;
    void HandleResumeStateCallback(Clusters::OperationalState::GenericOperationalError & err) override;
    void HandleStartStateCallback(Clusters::OperationalState::GenericOperationalError & err) override;
    void HandleStopStateCallback(Clusters::OperationalState::GenericOperationalError & err) override;
    void HandleGoHomeCommandCallback(Clusters::OperationalState::GenericOperationalError & err) override;

    // -- ServiceArea::Delegate --
    CHIP_ERROR Init() override;
    bool IsSetSelectedAreasAllowed(MutableCharSpan & statusText) override;
    bool IsValidSelectAreasSet(const Span<const uint32_t> & selectedAreas,
                               Clusters::ServiceArea::SelectAreasStatus & locationStatus, MutableCharSpan & statusText) override;
    bool HandleSkipArea(uint32_t skippedArea, MutableCharSpan & skipStatusText) override;
    bool IsSupportedAreasChangeAllowed() override;
    bool IsSupportedMapChangeAllowed() override;

    // Named-pipe simulation entry points. Tests use these to drive transitions manually; the timer above drives the
    // same transitions automatically after the simulated duration elapses.
    void HandleCharged() override;
    void HandleCharging() override;
    void HandleDocked() override;
    void HandleChargerFound() override;
    void HandleLowCharge() override;
    void HandleActivityComplete() override;
    void HandleAreaComplete() override;
    void HandleClearError() override;
    void HandleReset() override;
    bool HandleErrorEvent(const std::string & error) override;
    void HandleEmptyingDustBin() override;
    void HandleCleaningMop() override;
    void HandleFillingWaterTank() override;
    void HandleUpdatingMaps() override;
    bool HandleAddMap(uint32_t mapId, CharSpan mapName) override;
    bool HandleRemoveMap(uint32_t mapId) override;
    bool HandleAddArea(uint32_t areaId, std::optional<uint32_t> mapId, std::optional<CharSpan> locationName) override;
    bool HandleRemoveArea(uint32_t areaId) override;

protected:
    // -- RoboticVacuumCleaner optional clusters --
    // Adds RVC Clean Mode and Service Area, both optional per the device type definition, with
    // this simulation's specific feature/attribute configuration.
    CHIP_ERROR RegisterOptionalClusters(EndpointId endpoint, CodeDrivenDataModelProvider & provider) override;
    void UnregisterOptionalClusters(CodeDrivenDataModelProvider & provider) override;

private:
    friend class RunModeDelegateAdapter;

    // CleanMode adapter, forwarding into the mode-specific methods below.
    class CleanModeAppDelegate : public Clusters::ModeBase::AppDelegate
    {
    public:
        explicit CleanModeAppDelegate(SimulatedRoboticVacuumCleaner & owner) : mOwner(owner) {}
        CHIP_ERROR Init() override { return CHIP_NO_ERROR; }
        CHIP_ERROR GetModeLabelByIndex(uint8_t modeIndex, MutableCharSpan & label) override;
        CHIP_ERROR GetModeValueByIndex(uint8_t modeIndex, uint8_t & value) override;
        CHIP_ERROR GetModeTagsByIndex(uint8_t modeIndex,
                                      DataModel::List<Clusters::detail::Structs::ModeTagStruct::Type> & modeTags) override;
        void HandleChangeToMode(uint8_t newMode, Clusters::ModeBase::Commands::ChangeToModeResponse::Type & response) override
        {
            mOwner.HandleCleanModeChangeToMode(newMode, response);
        }

    private:
        SimulatedRoboticVacuumCleaner & mOwner;
    };

    void HandleRunModeChangeToMode(uint8_t newMode, Clusters::ModeBase::Commands::ChangeToModeResponse::Type & response);
    void HandleCleanModeChangeToMode(uint8_t newMode, Clusters::ModeBase::Commands::ChangeToModeResponse::Type & response);

    void SetDeviceToIdleState();
    void UpdateServiceAreaProgressOnExit();
    void ExitActiveCleaningServiceArea();
    void SetMapTopology();
    void SetAttributesAtCleanStart();
    void GoToNextArea(Clusters::ServiceArea::OperationalStatusEnum currentAreaOpState, bool & finished);

    // Clears physical dock state when RunMode leaves dock/charge for Running.
    void ClearDockChargingTracking();

    void CancelTimer();
    void StartActivityTimer();
    void StartChargingTimer();

    static constexpr uint32_t kActivitySimulationDurationSec = 30;
    static constexpr uint32_t kChargingSimulationDurationSec = 30;

    TimerDelegate & mTimerDelegate;
    Clusters::ServiceArea::LoggingServiceAreaStorageDelegate mServiceAreaStorageDelegate;
    LazyRegisteredServerCluster<Clusters::ServiceArea::ServiceAreaCluster> mServiceAreaCluster;
    CleanModeAppDelegate mCleanModeAppDelegate{ *this };
    LazyRegisteredServerCluster<Clusters::ModeBaseCluster> mCleanModeCluster;

    uint8_t mStateBeforePause            = 0;
    PhysicalDockState mPhysicalDockState = PhysicalDockState::kOffDock;
};

} // namespace chip::app
