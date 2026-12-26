/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
 *    All rights reserved.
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

// SIMULATION-DISCLOSURE: POSIX and ARM32 QEMU runtime adapter for the Silicon Labs
// Lighting-App (examples/lighting-app/silabs/src/AppTask.cpp, CustomerAppTask.cpp,
// LEDWidget.cpp, RGBLEDWidget.cpp, and lighting-wifi-app.zap). Maps CMSIS-RTOS2
// queues/timers/threads, SilabsPlatform WSTK LED/button peripherals, and Silicon Labs
// EFR32 BLEManagerImpl (sl_bt_* BGAPI over /dev/ttySilabsBT0 HCI H4 UART PTY) plus
// GLib-free Wi-Fi station commissioning onto Linux pthreads and sockets.
//
// What is translated vs. emulated:
//   - BLE: every sl_bt_* event delivered to BLEManagerImpl is derived from a real
//     HCI event or ATT PDU read from the PTY (system_boot <- HCI_Reset Command
//     Complete, connection_opened <- LE Connection Complete, gatt_mtu_exchanged <-
//     ATT_EXCHANGE_MTU_REQ). The GATT database is a fixed CHIPoBLE table served
//     by this file in place of the Silabs link-layer/GATT stack (libbluetooth.a is
//     a Cortex-M binary blob and cannot run here).
//   - Wi-Fi: scan and connect call fi.w1.wpa_supplicant1 over D-Bus and report
//     only what is read back (BSS list, State). Failures are reported as failures;
//     no SSID, BSSID, IP address, or connection state is synthesized.

#include "SilabsPosixShim.h"

#include "AppConfig.h"
#include "AppEvent.h"
#include "AppTask.h"
#include "BaseApplication.h"
#include "CustomerAppTask.h"
#include "LEDWidget.h"
#include "silabs_utils.h"

#include <app/clusters/boolean-state-configuration-server/BooleanStateConfigurationTestEventTriggerHandler.h>
#include <app/clusters/smoke-co-alarm-server/SmokeCOTestEventTriggerHandler.h>
#include <app/server/Dnssd.h>
#include <app/server/Server.h>
#include <cmsis_os2.h>
#include <inet/InetInterface.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/silabs/platformAbstraction/SilabsPlatform.h>
#include <setup_payload/OnboardingCodesUtil.h>

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csetjmp>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <ifaddrs.h>
#include <memory>
#include <mutex>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <vector>

#if CHIP_CONFIG_ENABLE_ICD_SERVER
#include <app/icd/server/ICDNotifier.h>
#endif

#if defined(CHIP_LINUX_USE_SILABS_BLE_WIFI) && CHIP_LINUX_USE_SILABS_BLE_WIFI
#include <platform/Linux/ConnectivityUtils.h>
#include <platform/Linux/NetworkCommissioningDriver.h>
#if CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE
#include "gatt_db.h"
#include "rail.h"
#include "sl_bt_api.h"
#include <platform/internal/BLEManager.h>
#endif
#endif

using namespace chip;
using namespace chip::app;
using namespace chip::DeviceLayer;
using namespace chip::DeviceLayer::Silabs;

namespace {

struct PosixMessageQueue
{
    uint32_t msgCount = 0;
    uint32_t msgSize  = 0;
    std::mutex mtx;
    std::condition_variable cv;
    std::deque<std::vector<uint8_t>> queue;
    bool shutdown        = false;
    bool firstWaitSignal = false;
    std::condition_variable readyCv;
};

struct PosixTimer
{
    osTimerFunc_t func = nullptr;
    osTimerType_t type = osTimerOnce;
    void * arg         = nullptr;
    std::atomic<bool> running{ false };
    std::atomic<bool> deleted{ false };
    uint32_t periodMs = 0;
    std::chrono::steady_clock::time_point nextExpiry{};
};

std::mutex gTimerMutex;
std::condition_variable gTimerCv;
auto & gTimers           = *new std::vector<std::shared_ptr<PosixTimer>>();
bool gTimerWorkerRunning = false;
bool gTimerWorkerStop    = false;
std::thread gTimerWorkerThread;

void TimerWorkerLoop()
{
    std::unique_lock<std::mutex> lock(gTimerMutex);
    while (!gTimerWorkerStop)
    {
        auto now      = std::chrono::steady_clock::now();
        auto nextWake = now + std::chrono::milliseconds(500);
        std::vector<std::pair<osTimerFunc_t, void *>> readyCallbacks;

        for (auto & timer : gTimers)
        {
            if (!timer || timer->deleted.load() || !timer->running.load())
            {
                continue;
            }
            if (now >= timer->nextExpiry)
            {
                readyCallbacks.emplace_back(timer->func, timer->arg);
                if (timer->type == osTimerPeriodic && timer->periodMs > 0)
                {
                    timer->nextExpiry = now + std::chrono::milliseconds(timer->periodMs);
                    if (timer->nextExpiry < nextWake)
                    {
                        nextWake = timer->nextExpiry;
                    }
                }
                else
                {
                    timer->running.store(false);
                }
            }
            else if (timer->nextExpiry < nextWake)
            {
                nextWake = timer->nextExpiry;
            }
        }

        if (!readyCallbacks.empty())
        {
            lock.unlock();
            for (auto & cb : readyCallbacks)
            {
                if (cb.first != nullptr)
                {
                    cb.first(cb.second);
                }
            }
            lock.lock();
            continue;
        }

        gTimerCv.wait_until(lock, nextWake);
    }
}

void EnsureTimerWorkerStartedLocked()
{
    if (!gTimerWorkerRunning)
    {
        gTimerWorkerStop    = false;
        gTimerWorkerRunning = true;
        gTimerWorkerThread  = std::thread(TimerWorkerLoop);
    }
}

struct PosixThreadStartCtx
{
    osThreadFunc_t func = nullptr;
    void * arg          = nullptr;
};

std::mutex gQueueRegistryMutex;
auto & gMessageQueues = *new std::vector<std::unique_ptr<PosixMessageQueue>>();

// AppTaskCleanExit: connectedhomeip builds with -fno-exceptions, so we use a
// thread-local setjmp/longjmp escape hatch to cleanly unwind AppTaskMain's
// infinite osMessageQueueGet loop on terminal queue shutdown (all stack frames
// between PosixThreadEntry and osMessageQueueGet hold only trivially destructible
// locals, and PosixThreadStartCtx / unique_lock are destroyed before jumping).
thread_local jmp_buf gAppTaskCleanExitBuf;
thread_local bool gAppTaskCleanExitArmed = false;

void * PosixThreadEntry(void * rawCtx)
{
    osThreadFunc_t func = nullptr;
    void * arg          = nullptr;
    {
        std::unique_ptr<PosixThreadStartCtx> ctx(static_cast<PosixThreadStartCtx *>(rawCtx));
        if (ctx)
        {
            func = ctx->func;
            arg  = ctx->arg;
        }
    }
    if (func != nullptr)
    {
        gAppTaskCleanExitArmed = true;
        if (setjmp(gAppTaskCleanExitBuf) == 0)
        {
            func(arg);
        }
        gAppTaskCleanExitArmed = false;
    }
    return nullptr;
}

#ifndef APP_EVENT_QUEUE_SIZE
#define APP_EVENT_QUEUE_SIZE 16
#endif

#ifndef FACTORY_RESET_TRIGGER_TIMEOUT
#define FACTORY_RESET_TRIGGER_TIMEOUT 3000
#endif

#ifndef FACTORY_RESET_CANCEL_WINDOW_TIMEOUT
#define FACTORY_RESET_CANCEL_WINDOW_TIMEOUT 3000
#endif

#define SYSTEM_STATE_LED 0
#define LIGHT_ACTUATOR_LED 1

osTimerId_t sFunctionTimer        = nullptr;
osTimerId_t sStatusLightTimer     = nullptr;
osMessageQueueId_t sAppEventQueue = nullptr;
pthread_t sAppTaskPthread         = 0;
bool sAppTaskPthreadCreated       = false;
LEDWidget sStatusLED;

// Packed 32-bit atomic token: (generation << 2) | (phase & 0x3)
// phase 0 = idle/cancelled, 1 = factory-reset trigger countdown, 2 = cancel window.
constexpr uint32_t kFunctionTimerPhaseMask = 0x3U;
std::atomic<uint32_t> sFunctionTimerToken{ 0 };

uint32_t NextFunctionTimerToken(uint8_t phase)
{
    uint32_t prev    = sFunctionTimerToken.load();
    uint32_t nextGen = ((prev >> 2) + 1U) & 0x3FFFFFFFU;
    if (nextGen == 0)
    {
        nextGen = 1U;
    }
    const uint32_t token = (nextGen << 2) | (static_cast<uint32_t>(phase) & kFunctionTimerPhaseMask);
    sFunctionTimerToken.store(token);
    return token;
}

void ArmFunctionTimer(uint32_t aTimeoutInMs, uint8_t phase)
{
    const uint32_t token = NextFunctionTimerToken(phase);
    if (sFunctionTimer != nullptr)
    {
        {
            std::lock_guard<std::mutex> lock(gTimerMutex);
            auto * timer = static_cast<PosixTimer *>(sFunctionTimer);
            timer->arg   = reinterpret_cast<void *>(static_cast<uintptr_t>(token));
        }
        (void) osTimerStart(sFunctionTimer, pdMS_TO_TICKS(aTimeoutInMs));
    }
}

std::atomic<bool> sIdentifyActive{ false };

constexpr uint32_t kStatusLightTimerPeriodMs = 200;

std::mutex sStatusLightTimerMutex;
bool sStatusLightTimerRunning = false;
bool sIdentifyLedTimerStarted = false;

// Leaf mutex serializing all sStatusLED / sAppActionLed accesses across the
// CMSIS timer worker thread and the CHIP/App threads. Never acquire
// sStatusLightTimerMutex, gTimerMutex, or mChipStackLock while holding this.
std::mutex sLedWidgetMutex;
std::atomic<uint64_t> sLedAnimGen{ 0 };

bool IsStatusLightTimerActive()
{
    std::lock_guard<std::mutex> lock(sStatusLightTimerMutex);
    return sStatusLightTimerRunning || sIdentifyLedTimerStarted;
}

void StartIdentifyLedAnimation()
{
    std::lock_guard<std::mutex> lock(sStatusLightTimerMutex);
    if (!sStatusLightTimerRunning && !sIdentifyLedTimerStarted && sStatusLightTimer != nullptr)
    {
        if (osTimerStart(sStatusLightTimer, kStatusLightTimerPeriodMs) == osOK)
        {
            sIdentifyLedTimerStarted = true;
        }
    }
}

void StopIdentifyLedAnimation()
{
    std::lock_guard<std::mutex> lock(sStatusLightTimerMutex);
    if (sIdentifyLedTimerStarted)
    {
        sIdentifyLedTimerStarted = false;
        if (!sStatusLightTimerRunning && sStatusLightTimer != nullptr)
        {
            (void) osTimerStop(sStatusLightTimer);
        }
    }
}

void ApplyIdentifyLedBlink(uint32_t blinkPeriodMs, LEDWidget * actionLed)
{
    sLedAnimGen.fetch_add(1);
    {
        std::lock_guard<std::mutex> ledLock(sLedWidgetMutex);
        sIdentifyActive = true;
        sStatusLED.Blink(blinkPeriodMs);
        if (actionLed != nullptr)
        {
            actionLed->Blink(blinkPeriodMs);
        }
    }
    StartIdentifyLedAnimation();
}

void ClearIdentifyLedBlink(LEDWidget * actionLed, bool isProvisioned)
{
    StopIdentifyLedAnimation();
    sLedAnimGen.fetch_add(1);
    std::lock_guard<std::mutex> ledLock(sLedWidgetMutex);
    sIdentifyActive = false;
    if (actionLed != nullptr)
    {
        actionLed->Blink(0);
    }
    sStatusLED.Set(isProvisioned);
}

std::mutex gLedMutex;
bool gLedStates[4]       = { false, false, false, false };
uint8_t gButtonStates[4] = { 0, 0, 0, 0 };
uint8_t gRgbRed          = 0;
uint8_t gRgbGreen        = 0;
uint8_t gRgbBlue         = 0;

#ifdef MATTER_DM_PLUGIN_IDENTIFY_SERVER
Clusters::Identify::EffectIdentifierEnum sIdentifyEffect = Clusters::Identify::EffectIdentifierEnum::kStopEffect;
ObjectPool<Identify, MATTER_DM_IDENTIFY_CLUSTER_SERVER_ENDPOINT_COUNT + CHIP_DEVICE_CONFIG_DYNAMIC_ENDPOINT_COUNT> IdentifyPool;
#endif // MATTER_DM_PLUGIN_IDENTIFY_SERVER

} // namespace

// ============================================================================
// CMSIS-RTOS2 POSIX Implementation
// ============================================================================

extern "C" {

int __real_setsockopt(int fd, int level, int optname, const void * optval, socklen_t optlen);

int __wrap_setsockopt(int fd, int level, int optname, const void * optval, socklen_t optlen)
{
    int rc = __real_setsockopt(fd, level, optname, optval, optlen);
    if (rc == -1 && errno == ENOPROTOOPT &&
        ((level == IPPROTO_IP && optname == IP_MULTICAST_IF) || (level == IPPROTO_IPV6 && optname == IPV6_MULTICAST_IF)))
    {
        // QEMU linux-user prior to 10.0 (such as QEMU 8.2.2 on Ubuntu 24.04 CI)
        // does not translate IP_MULTICAST_IF / IPV6_MULTICAST_IF in do_setsockopt()
        // and returns ENOPROTOOPT. Ignoring ENOPROTOOPT here preserves socket
        // initialization under older qemu-arm user-mode emulation.
        errno = 0;
        return 0;
    }
    return rc;
}

osTimerId_t osTimerNew(osTimerFunc_t func, osTimerType_t type, void * argument, const osTimerAttr_t * /* attr */)
{
    if (func == nullptr)
    {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(gTimerMutex);
    EnsureTimerWorkerStartedLocked();
    auto timer  = std::make_shared<PosixTimer>();
    timer->func = func;
    timer->type = type;
    timer->arg  = argument;
    gTimers.push_back(timer);
    return static_cast<osTimerId_t>(timer.get());
}

osStatus_t osTimerStart(osTimerId_t timer_id, uint32_t ticks)
{
    if (timer_id == nullptr)
    {
        return osErrorParameter;
    }
    auto * timer = static_cast<PosixTimer *>(timer_id);
    std::lock_guard<std::mutex> lock(gTimerMutex);
    if (timer->deleted.load())
    {
        return osErrorResource;
    }
    timer->periodMs   = (ticks == 0) ? 1 : ticks;
    timer->nextExpiry = std::chrono::steady_clock::now() + std::chrono::milliseconds(timer->periodMs);
    timer->running.store(true);
    gTimerCv.notify_all();
    return osOK;
}

osStatus_t osTimerStop(osTimerId_t timer_id)
{
    if (timer_id == nullptr)
    {
        return osErrorParameter;
    }
    auto * timer = static_cast<PosixTimer *>(timer_id);
    std::lock_guard<std::mutex> lock(gTimerMutex);
    timer->running.store(false);
    gTimerCv.notify_all();
    return osOK;
}

uint32_t osTimerIsRunning(osTimerId_t timer_id)
{
    if (timer_id == nullptr)
    {
        return 0;
    }
    auto * timer = static_cast<PosixTimer *>(timer_id);
    return timer->running.load() ? 1U : 0U;
}

osStatus_t osTimerDelete(osTimerId_t timer_id)
{
    if (timer_id == nullptr)
    {
        return osErrorParameter;
    }
    auto * timer = static_cast<PosixTimer *>(timer_id);
    std::lock_guard<std::mutex> lock(gTimerMutex);
    timer->running.store(false);
    timer->deleted.store(true);
    gTimerCv.notify_all();
    return osOK;
}

osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size, const osMessageQueueAttr_t * /* attr */)
{
    if (msg_count == 0 || msg_size == 0)
    {
        return nullptr;
    }
    auto mq      = std::make_unique<PosixMessageQueue>();
    mq->msgCount = msg_count;
    mq->msgSize  = msg_size;
    auto * raw   = mq.get();
    {
        std::lock_guard<std::mutex> lock(gQueueRegistryMutex);
        gMessageQueues.push_back(std::move(mq));
    }
    return static_cast<osMessageQueueId_t>(raw);
}

osStatus_t osMessageQueuePut(osMessageQueueId_t mq_id, const void * msg_ptr, uint8_t /* msg_prio */, uint32_t /* timeout */)
{
    if (mq_id == nullptr || msg_ptr == nullptr)
    {
        return osErrorParameter;
    }
    auto * mq = static_cast<PosixMessageQueue *>(mq_id);
    std::lock_guard<std::mutex> lock(mq->mtx);
    if (mq->shutdown)
    {
        return osErrorResource;
    }
    if (mq->queue.size() >= mq->msgCount)
    {
        return osErrorResource;
    }
    const auto * bytes = static_cast<const uint8_t *>(msg_ptr);
    mq->queue.emplace_back(bytes, bytes + mq->msgSize);
    mq->cv.notify_one();
    return osOK;
}

osStatus_t osMessageQueueGet(osMessageQueueId_t mq_id, void * msg_ptr, uint8_t * /* msg_prio */, uint32_t timeout)
{
    if (mq_id == nullptr || msg_ptr == nullptr)
    {
        return osErrorParameter;
    }
    auto * mq      = static_cast<PosixMessageQueue *>(mq_id);
    bool cleanExit = false;
    {
        std::unique_lock<std::mutex> lock(mq->mtx);
        if (!mq->firstWaitSignal)
        {
            mq->firstWaitSignal = true;
            mq->readyCv.notify_all();
        }
        if (mq->shutdown)
        {
            cleanExit = true;
        }
        else
        {
            if (mq->queue.empty())
            {
                if (timeout == 0)
                {
                    return osErrorResource;
                }
                if (timeout == osWaitForever)
                {
                    mq->cv.wait(lock, [mq]() { return mq->shutdown || !mq->queue.empty(); });
                }
                else
                {
                    mq->cv.wait_for(lock, std::chrono::milliseconds(timeout),
                                    [mq]() { return mq->shutdown || !mq->queue.empty(); });
                }
            }

            if (mq->shutdown)
            {
                cleanExit = true;
            }
            else if (mq->queue.empty())
            {
                return osErrorTimeout;
            }
            else
            {
                auto front = std::move(mq->queue.front());
                mq->queue.pop_front();
                std::memcpy(msg_ptr, front.data(), mq->msgSize);
                return osOK;
            }
        }
    }
    if (cleanExit && gAppTaskCleanExitArmed)
    {
        longjmp(gAppTaskCleanExitBuf, 1);
    }
    return osErrorResource;
}

osStatus_t osMessageQueueDelete(osMessageQueueId_t mq_id)
{
    if (mq_id == nullptr)
    {
        return osErrorParameter;
    }
    auto * mq = static_cast<PosixMessageQueue *>(mq_id);
    std::lock_guard<std::mutex> lock(gQueueRegistryMutex);
    gMessageQueues.erase(std::remove_if(gMessageQueues.begin(), gMessageQueues.end(),
                                        [mq](const std::unique_ptr<PosixMessageQueue> & item) { return item.get() == mq; }),
                         gMessageQueues.end());
    return osOK;
}

osThreadId_t osThreadNew(osThreadFunc_t func, void * argument, const osThreadAttr_t * /* attr */)
{
    if (func == nullptr)
    {
        return nullptr;
    }
    auto ctx      = std::make_unique<PosixThreadStartCtx>();
    ctx->func     = func;
    ctx->arg      = argument;
    pthread_t tid = 0;
    if (pthread_create(&tid, nullptr, PosixThreadEntry, ctx.get()) != 0)
    {
        return nullptr;
    }
    (void) ctx.release();
    sAppTaskPthread        = tid;
    sAppTaskPthreadCreated = true;
    return reinterpret_cast<osThreadId_t>(tid);
}

void silabsInitLog(void) {}

void silabsLog(const char * aFormat, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, aFormat);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-format-attribute"
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
    vsnprintf(buffer, sizeof(buffer), aFormat, args);
#pragma GCC diagnostic pop
    va_end(args);
    ChipLogProgress(AppServer, "[SILABS] %s", buffer);
    fflush(stdout);
}

void appError(int err)
{
    ChipLogError(AppServer, "[SILABS] App Critical Error: %d", err);
    fflush(stdout);
    chipAbort();
}

} // extern "C"

void appError(CHIP_ERROR error)
{
    appError(static_cast<int>(error.AsInteger()));
}

// ============================================================================
// SilabsPlatform POSIX Implementation
// ============================================================================

namespace chip {
namespace DeviceLayer {
namespace Silabs {

SilabsPlatform SilabsPlatform::sSilabsPlatformAbstractionManager;
SilabsPlatform::SilabsButtonCb SilabsPlatform::mButtonCallback = nullptr;

CHIP_ERROR SilabsPlatform::Init(void)
{
    std::lock_guard<std::mutex> lock(gLedMutex);
    std::memset(gLedStates, 0, sizeof(gLedStates));
    std::memset(gButtonStates, 0, sizeof(gButtonStates));
    gRgbRed   = 0;
    gRgbGreen = 0;
    gRgbBlue  = 0;
    return CHIP_NO_ERROR;
}

void SilabsPlatform::InitLed(void)
{
    ChipLogProgress(AppServer, "[SILABS-LIGHT] WSTK LEDs initialized");
}

CHIP_ERROR SilabsPlatform::SetLed(bool state, uint8_t led)
{
    {
        std::lock_guard<std::mutex> lock(gLedMutex);
        if (led < sizeof(gLedStates))
        {
            gLedStates[led] = state;
        }
    }
    if (led == LIGHT_ACTUATOR_LED)
    {
        ChipLogProgress(AppServer, "[SILABS-LIGHT] LED %u state=%s", static_cast<unsigned>(led), state ? "ON" : "OFF");
        fflush(stdout);
    }
    return CHIP_NO_ERROR;
}

bool SilabsPlatform::GetLedState(uint8_t led)
{
    std::lock_guard<std::mutex> lock(gLedMutex);
    return (led < sizeof(gLedStates)) ? gLedStates[led] : false;
}

CHIP_ERROR SilabsPlatform::ToggleLed(uint8_t led)
{
    bool nextState = false;
    {
        std::lock_guard<std::mutex> lock(gLedMutex);
        if (led < sizeof(gLedStates))
        {
            gLedStates[led] = !gLedStates[led];
            nextState       = gLedStates[led];
        }
    }
    if (led == LIGHT_ACTUATOR_LED)
    {
        ChipLogProgress(AppServer, "[SILABS-LIGHT] LED %u state=%s", static_cast<unsigned>(led), nextState ? "ON" : "OFF");
        fflush(stdout);
    }
    return CHIP_NO_ERROR;
}

uint8_t SilabsPlatform::GetButtonState(uint8_t button)
{
    std::lock_guard<std::mutex> lock(gLedMutex);
    return (button < sizeof(gButtonStates)) ? gButtonStates[button] : 0;
}

#if (defined(SL_MATTER_RGB_LED_ENABLED) && SL_MATTER_RGB_LED_ENABLED == 1)
bool SilabsPlatform::GetRGBLedState(uint8_t /* led */)
{
    return true;
}

CHIP_ERROR SilabsPlatform::SetLedColor(uint8_t led, uint8_t r, uint8_t g, uint8_t b)
{
    {
        std::lock_guard<std::mutex> lock(gLedMutex);
        gRgbRed   = r;
        gRgbGreen = g;
        gRgbBlue  = b;
    }
    ChipLogProgress(AppServer, "[SILABS-LIGHT] RGB LED %u color=(%u,%u,%u)", static_cast<unsigned>(led), static_cast<unsigned>(r),
                    static_cast<unsigned>(g), static_cast<unsigned>(b));
    fflush(stdout);
    return CHIP_NO_ERROR;
}

CHIP_ERROR SilabsPlatform::GetLedColor(uint8_t /* led */, uint16_t & r, uint16_t & g, uint16_t & b)
{
    std::lock_guard<std::mutex> lock(gLedMutex);
    r = static_cast<uint16_t>(gRgbRed * 2);
    g = static_cast<uint16_t>(gRgbGreen * 2);
    b = static_cast<uint16_t>(gRgbBlue * 2);
    return CHIP_NO_ERROR;
}
#endif // SL_MATTER_RGB_LED_ENABLED

CHIP_ERROR SilabsPlatform::FlashInit()
{
    return CHIP_NO_ERROR;
}

CHIP_ERROR SilabsPlatform::FlashErasePage(uint32_t /* addr */)
{
    return CHIP_NO_ERROR;
}

CHIP_ERROR SilabsPlatform::FlashWritePage(uint32_t /* addr */, const uint8_t * /* data */, size_t /* size */)
{
    return CHIP_NO_ERROR;
}

void SilabsPlatform::SoftwareReset(void)
{
    ChipLogProgress(AppServer, "[SILABS] SoftwareReset requested");
}

CHIP_ERROR SilabsPlatform::VerifyIfUpdated()
{
    return CHIP_NO_ERROR;
}

CHIP_ERROR SilabsPlatform::NvmInit()
{
    return CHIP_NO_ERROR;
}

void TriggerSilabsButtonAction(uint8_t button, uint8_t action)
{
    {
        std::lock_guard<std::mutex> lock(gLedMutex);
        if (button < sizeof(gButtonStates))
        {
            gButtonStates[button] = action;
        }
    }
    ChipLogProgress(AppServer, "[SILABS-LIGHT] Button %u action=%u", static_cast<unsigned>(button), static_cast<unsigned>(action));
    if (SilabsPlatform::mButtonCallback != nullptr)
    {
        SilabsPlatform::mButtonCallback(button, action);
    }
}

#if defined(CHIP_LINUX_USE_SILABS_BLE_WIFI) && CHIP_LINUX_USE_SILABS_BLE_WIFI
} // namespace Silabs
#if CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE
namespace Internal {
void ShutdownSilabsBlePosix();
} // namespace Internal
#endif
namespace NetworkCommissioning {
void ShutdownSilabsWiFiPosix();
} // namespace NetworkCommissioning
namespace Silabs {
#endif

void ShutdownSilabsPosixRuntime()
{
    // 1. Signal AppTask queue shutdown and join AppTask before tearing down
    //    timers, Identify, Fabric delegate, Wi-Fi, or BLE resources.
    if (sAppEventQueue != nullptr)
    {
        auto * mq = static_cast<PosixMessageQueue *>(sAppEventQueue);
        {
            std::lock_guard<std::mutex> lock(mq->mtx);
            mq->shutdown = true;
            mq->cv.notify_all();
        }
        if (sAppTaskPthreadCreated)
        {
            sAppTaskPthreadCreated = false;
            if (!pthread_equal(pthread_self(), sAppTaskPthread))
            {
                pthread_join(sAppTaskPthread, nullptr);
            }
        }
    }

    // 2. Stop and join the POSIX timer worker thread.
    {
        std::lock_guard<std::mutex> lock(gTimerMutex);
        for (auto & timer : gTimers)
        {
            if (timer)
            {
                timer->running.store(false);
                timer->deleted.store(true);
            }
        }
        gTimerWorkerStop = true;
        gTimerCv.notify_all();
    }

    if (gTimerWorkerThread.joinable())
    {
        gTimerWorkerThread.join();
    }
    gTimerWorkerRunning = false;

    // 3. Now that AppTask and timers are joined, safely tear down Matter/platform state.
#ifdef MATTER_DM_PLUGIN_IDENTIFY_SERVER
    IdentifyPool.ReleaseAll();
#endif
    chip::Server::GetInstance().GetFabricTable().RemoveFabricDelegate(&BaseApplication::sAppDelegate);

#if defined(CHIP_LINUX_USE_SILABS_BLE_WIFI) && CHIP_LINUX_USE_SILABS_BLE_WIFI
    chip::DeviceLayer::NetworkCommissioning::ShutdownSilabsWiFiPosix();
#if CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE
    chip::DeviceLayer::Internal::ShutdownSilabsBlePosix();
#endif
#endif
}

} // namespace Silabs
} // namespace DeviceLayer
} // namespace chip

// ============================================================================
// BaseApplication & Delegate POSIX Implementation
// ============================================================================

bool BaseApplication::sIsProvisioned                  = false;
bool BaseApplication::sIsFactoryResetTriggered        = false;
LEDWidget * BaseApplication::sAppActionLed            = nullptr;
BaseApplicationDelegate BaseApplication::sAppDelegate = BaseApplicationDelegate();

void BaseApplicationDelegate::OnCommissioningSessionStarted()
{
    isComissioningStarted = true;
}

void BaseApplicationDelegate::OnCommissioningSessionStopped()
{
    isComissioningStarted = false;
}

void BaseApplicationDelegate::OnCommissioningSessionEstablishmentError(CHIP_ERROR /* err */)
{
    isComissioningStarted = false;
}

void BaseApplicationDelegate::OnCommissioningWindowClosed()
{
    if (BaseApplication::GetProvisionStatus())
    {
        isComissioningStarted = false;
    }
}

void BaseApplicationDelegate::OnFabricCommitted(const FabricTable & fabricTable, FabricIndex /* fabricIndex */)
{
    if (fabricTable.FabricCount() == 1)
    {
        BaseApplication::UpdateCommissioningStatus(true);
    }
}

void BaseApplicationDelegate::OnFabricRemoved(const FabricTable & fabricTable, FabricIndex /* fabricIndex */)
{
    if (fabricTable.FabricCount() == 0)
    {
        BaseApplication::UpdateCommissioningStatus(false);
        BaseApplication::DoProvisioningReset();
    }
}

CHIP_ERROR BaseApplication::StartAppTask(osThreadFunc_t taskFunction)
{
    ReturnErrorOnFailure(PlatformMgr().AddEventHandler(OnPlatformEvent, 0));

    sAppEventQueue = osMessageQueueNew(APP_EVENT_QUEUE_SIZE, sizeof(AppEvent), nullptr);
    if (sAppEventQueue == nullptr)
    {
        ChipLogError(AppServer, "Failed to allocate app event queue");
        appError(APP_ERROR_EVENT_QUEUE_FAILED);
    }

    osThreadId_t tid = osThreadNew(taskFunction, &sAppEventQueue, nullptr);
    if (tid == nullptr)
    {
        ChipLogError(AppServer, "Failed to create app task");
        appError(APP_ERROR_CREATE_TASK_FAILED);
    }

    // Wait for AppTaskMain to complete BaseApplication::Init() + AppTask::AppInit()
    // before the main thread enters PlatformMgr().RunEventLoop(), eliminating any
    // startup lock race on mChipStackLock.
    auto * mq  = static_cast<PosixMessageQueue *>(sAppEventQueue);
    bool ready = false;
    {
        std::unique_lock<std::mutex> lock(mq->mtx);
        ready = mq->readyCv.wait_for(lock, std::chrono::seconds(5), [mq]() { return mq->firstWaitSignal; });
    }
    if (!ready)
    {
        ChipLogError(AppServer, "Timed out waiting for Silabs AppTask initialization");
        appError(CHIP_ERROR_TIMEOUT);
        return CHIP_ERROR_TIMEOUT;
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR BaseApplication::Init()
{
    CHIP_ERROR err = BaseInit();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(DeviceLayer, "BaseInit() failed");
        appError(err);
        return err;
    }

    err = AppInit();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(DeviceLayer, "AppInit() failed");
        appError(err);
        return err;
    }

    mIsApplicationInitialized = true;
    return CHIP_NO_ERROR;
}

CHIP_ERROR BaseApplication::BaseInit()
{
    sFunctionTimer = osTimerNew(FunctionTimerEventHandler, osTimerOnce, this, nullptr);
    if (sFunctionTimer == nullptr)
    {
        ChipLogError(AppServer, "funct timer create failed");
        appError(APP_ERROR_CREATE_TIMER_FAILED);
    }

    sStatusLightTimer = osTimerNew(LightTimerEventHandler, osTimerPeriodic, this, nullptr);
    if (sStatusLightTimer == nullptr)
    {
        ChipLogError(AppServer, "Light Timer create failed");
        appError(APP_ERROR_CREATE_TIMER_FAILED);
    }

    ChipLogProgress(AppServer, "Current Software Version String: %s", CHIP_DEVICE_CONFIG_DEVICE_SOFTWARE_VERSION_STRING);
    ChipLogProgress(AppServer, "Current Software Version: %d", CHIP_DEVICE_CONFIG_DEVICE_SOFTWARE_VERSION);

    LEDWidget::InitGpio();
    {
        std::lock_guard<std::mutex> ledLock(sLedWidgetMutex);
        sStatusLED.Init(SYSTEM_STATE_LED);
    }

    BaseApplication::sIsProvisioned = ConnectivityMgr().IsWiFiStationProvisioned();

    return chip::Server::GetInstance().GetFabricTable().AddFabricDelegate(&sAppDelegate);
}

void BaseApplication::InitCompleteCallback(CHIP_ERROR /* err */) {}

void BaseApplication::FunctionTimerEventHandler(void * timerCbArg)
{
    AppEvent event{};
    event.Type               = AppEvent::kEventType_Timer;
    event.TimerEvent.Context = timerCbArg;
    event.Handler            = FunctionEventHandler;
    PostEvent(&event);
}

void BaseApplication::FunctionEventHandler(AppEvent * aEvent)
{
    VerifyOrReturn(aEvent != nullptr && aEvent->Type == AppEvent::kEventType_Timer);
    const uint32_t eventToken  = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(aEvent->TimerEvent.Context));
    const uint32_t activeToken = sFunctionTimerToken.load();
    if (eventToken == 0 || eventToken != activeToken)
    {
        return;
    }
    const uint8_t phase = static_cast<uint8_t>(eventToken & kFunctionTimerPhaseMask);
    if (phase == 1 && !sIsFactoryResetTriggered)
    {
        StartFactoryResetSequence();
    }
    else if (phase == 2 && sIsFactoryResetTriggered)
    {
        ScheduleFactoryReset();
    }
}

bool BaseApplication::ActivateStatusLedPatterns()
{
    std::lock_guard<std::mutex> ledLock(sLedWidgetMutex);
    sStatusLED.Set(BaseApplication::sIsProvisioned);
    return true;
}

void BaseApplication::UpdateCommissioningStatus(bool newState)
{
    std::lock_guard<std::mutex> ledLock(sLedWidgetMutex);
    BaseApplication::sIsProvisioned = newState;
    if (!sIdentifyActive)
    {
        sStatusLED.Set(BaseApplication::sIsProvisioned);
    }
}

void BaseApplication::LightEventHandler()
{
    const uint64_t gen = sLedAnimGen.load();
    if (!IsStatusLightTimerActive())
    {
        return;
    }
    std::lock_guard<std::mutex> ledLock(sLedWidgetMutex);
    if (gen != sLedAnimGen.load())
    {
        return;
    }
    if (!sIsFactoryResetTriggered && !sIdentifyActive)
    {
        sStatusLED.Set(BaseApplication::sIsProvisioned);
    }
    sStatusLED.Animate();
    if (sAppActionLed != nullptr)
    {
        sAppActionLed->Animate();
    }
}

void BaseApplication::LightTimerEventHandler(void * /* timerCbArg */)
{
    LightEventHandler();
}

void BaseApplication::ButtonHandler(AppEvent * aEvent)
{
    VerifyOrReturn(aEvent != nullptr);
    if (aEvent->ButtonEvent.Action == static_cast<uint8_t>(SilabsPlatform::ButtonAction::ButtonPressed))
    {
        ArmFunctionTimer(FACTORY_RESET_TRIGGER_TIMEOUT, 1);
    }
    else
    {
        if (sIsFactoryResetTriggered)
        {
            CancelFactoryResetSequence();
        }
        else
        {
            CancelFunctionTimer();
            if (!BaseApplication::sIsProvisioned)
            {
                TEMPORARY_RETURN_IGNORED PlatformMgr().ScheduleWork([](intptr_t) {
                    CHIP_ERROR err = chip::Server::GetInstance().GetCommissioningWindowManager().OpenBasicCommissioningWindow();
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(AppServer, "Failed to open the Basic Commissioning Window: %" CHIP_ERROR_FORMAT, err.Format());
                    }
                });
            }
            else
            {
                ChipLogProgress(AppServer, "Network is already provisioned, Ble advertisement not enabled");
#if CHIP_CONFIG_ENABLE_ICD_SERVER
                TEMPORARY_RETURN_IGNORED PlatformMgr().ScheduleWork(
                    [](intptr_t) { ICDNotifier::GetInstance().NotifyNetworkActivityNotification(); });
#endif // CHIP_CONFIG_ENABLE_ICD_SERVER
            }
            OutputQrCode(false);
        }
    }
}

void BaseApplication::CancelFunctionTimer()
{
    (void) NextFunctionTimerToken(0);
    if (sFunctionTimer != nullptr)
    {
        (void) osTimerStop(sFunctionTimer);
    }
}

void BaseApplication::StartFunctionTimer(uint32_t aTimeoutInMs)
{
    ArmFunctionTimer(aTimeoutInMs, sIsFactoryResetTriggered ? 2 : 1);
}

void BaseApplication::StartFactoryResetSequence()
{
    ChipLogProgress(AppServer, "Factory Reset Triggered. Release button within %ums to cancel.",
                    FACTORY_RESET_CANCEL_WINDOW_TIMEOUT);
    sIsFactoryResetTriggered = true;
    ArmFunctionTimer(FACTORY_RESET_CANCEL_WINDOW_TIMEOUT, 2);
}

void BaseApplication::CancelFactoryResetSequence()
{
    CancelFunctionTimer();
    if (sIsFactoryResetTriggered)
    {
        sIsFactoryResetTriggered = false;
        ChipLogProgress(AppServer, "Factory Reset has been cancelled");
    }
}

void BaseApplication::StartStatusLEDTimer()
{
    sLedAnimGen.fetch_add(1);
    std::lock_guard<std::mutex> lock(sStatusLightTimerMutex);
    if (sStatusLightTimer != nullptr)
    {
        sStatusLightTimerRunning = true;
        sIdentifyLedTimerStarted = false;
        (void) osTimerStart(sStatusLightTimer, kStatusLightTimerPeriodMs);
    }
}

void BaseApplication::StopStatusLEDTimer()
{
    {
        std::lock_guard<std::mutex> lock(sStatusLightTimerMutex);
        sStatusLightTimerRunning = false;
        sIdentifyLedTimerStarted = false;
        if (sStatusLightTimer != nullptr)
        {
            (void) osTimerStop(sStatusLightTimer);
        }
    }
    sLedAnimGen.fetch_add(1);
    std::lock_guard<std::mutex> ledLock(sLedWidgetMutex);
    sStatusLED.Set(false);
}

#ifdef MATTER_DM_PLUGIN_IDENTIFY_SERVER
void BaseApplication::OnIdentifyStart(Identify * /* identify */)
{
    ChipLogDetail(Zcl, "onIdentifyStart");
    (void) DeviceLayer::SystemLayer().CancelTimer(OnTriggerIdentifyEffectCompleted, nullptr);
    ApplyIdentifyLedBlink(500, sAppActionLed);
}

void BaseApplication::OnIdentifyStop(Identify * /* identify */)
{
    ChipLogDetail(Zcl, "onIdentifyStop");
    (void) DeviceLayer::SystemLayer().CancelTimer(OnTriggerIdentifyEffectCompleted, nullptr);
    sIdentifyEffect = Clusters::Identify::EffectIdentifierEnum::kStopEffect;
    ClearIdentifyLedBlink(sAppActionLed, BaseApplication::sIsProvisioned);
}

void BaseApplication::OnTriggerIdentifyEffectCompleted(chip::System::Layer * /* systemLayer */, void * /* appState */)
{
    sIdentifyEffect = Clusters::Identify::EffectIdentifierEnum::kStopEffect;
    ClearIdentifyLedBlink(sAppActionLed, BaseApplication::sIsProvisioned);
}

void BaseApplication::OnTriggerIdentifyEffect(Identify * identify)
{
    if (identify == nullptr)
    {
        return;
    }
    (void) DeviceLayer::SystemLayer().CancelTimer(OnTriggerIdentifyEffectCompleted, nullptr);
    sIdentifyEffect = identify->mCurrentEffectIdentifier;
    if (sIdentifyEffect == Clusters::Identify::EffectIdentifierEnum::kStopEffect ||
        sIdentifyEffect == Clusters::Identify::EffectIdentifierEnum::kFinishEffect)
    {
        OnIdentifyStop(identify);
        return;
    }
    ApplyIdentifyLedBlink(250, sAppActionLed);
    (void) DeviceLayer::SystemLayer().StartTimer(System::Clock::Seconds16(2), OnTriggerIdentifyEffectCompleted, nullptr);
}

void emberAfIdentifyClusterInitCallback(chip::EndpointId endpoint)
{
    IdentifyPool.CreateObject(endpoint, BaseApplication::OnIdentifyStart, BaseApplication::OnIdentifyStop,
                              Clusters::Identify::IdentifyTypeEnum::kVisibleIndicator, BaseApplication::OnTriggerIdentifyEffect);
}
#endif // MATTER_DM_PLUGIN_IDENTIFY_SERVER

void BaseApplication::NotifyCodeDrivenIdentifyStart()
{
#ifdef MATTER_DM_PLUGIN_IDENTIFY_SERVER
    (void) DeviceLayer::SystemLayer().CancelTimer(OnTriggerIdentifyEffectCompleted, nullptr);
#endif
    ApplyIdentifyLedBlink(500, sAppActionLed);
}

void BaseApplication::NotifyCodeDrivenIdentifyStop()
{
#ifdef MATTER_DM_PLUGIN_IDENTIFY_SERVER
    (void) DeviceLayer::SystemLayer().CancelTimer(OnTriggerIdentifyEffectCompleted, nullptr);
    sIdentifyEffect = Clusters::Identify::EffectIdentifierEnum::kStopEffect;
#endif
    ClearIdentifyLedBlink(sAppActionLed, BaseApplication::sIsProvisioned);
}

void BaseApplication::NotifyCodeDrivenTriggerEffect(Clusters::Identify::EffectIdentifierEnum effect,
                                                    Clusters::Identify::EffectVariantEnum /* variant */)
{
    if (effect == Clusters::Identify::EffectIdentifierEnum::kStopEffect ||
        effect == Clusters::Identify::EffectIdentifierEnum::kFinishEffect)
    {
        NotifyCodeDrivenIdentifyStop();
        return;
    }
#ifdef MATTER_DM_PLUGIN_IDENTIFY_SERVER
    (void) DeviceLayer::SystemLayer().CancelTimer(OnTriggerIdentifyEffectCompleted, nullptr);
#endif
    ApplyIdentifyLedBlink(250, sAppActionLed);
#ifdef MATTER_DM_PLUGIN_IDENTIFY_SERVER
    sIdentifyEffect = effect;
    (void) DeviceLayer::SystemLayer().StartTimer(System::Clock::Seconds16(2), OnTriggerIdentifyEffectCompleted, nullptr);
#endif
}

void BaseApplication::PostEvent(const AppEvent * aEvent)
{
    if (sAppEventQueue != nullptr && aEvent != nullptr)
    {
        if (osMessageQueuePut(sAppEventQueue, aEvent, 0, 0) != osOK)
        {
            ChipLogError(AppServer, "Failed to post event to app task event queue");
        }
    }
}

void BaseApplication::DispatchEvent(AppEvent * aEvent)
{
    if (aEvent != nullptr && aEvent->Handler != nullptr)
    {
        aEvent->Handler(aEvent);
    }
}

void BaseApplication::ScheduleFactoryReset()
{
    TEMPORARY_RETURN_IGNORED PlatformMgr().ScheduleWork([](intptr_t) {
        PlatformMgr().HandleServerShuttingDown();
        ConfigurationMgr().InitiateFactoryReset();
    });
}

void BaseApplication::DoProvisioningReset()
{
    TEMPORARY_RETURN_IGNORED PlatformMgr().ScheduleWork([](intptr_t) {
#if CHIP_DEVICE_CONFIG_ENABLE_WIFI_STATION
        chip::DeviceLayer::ConnectivityMgr().ClearWiFiStationProvision();
#endif
        (void) Server::GetInstance().GetCommissioningWindowManager().OpenBasicCommissioningWindow();
    });
}

void BaseApplication::OnPlatformEvent(const ChipDeviceEvent * event, intptr_t)
{
    if (event == nullptr)
    {
        return;
    }
    if (event->Type == DeviceEventType::kServiceProvisioningChange)
    {
        BaseApplication::sIsProvisioned = event->ServiceProvisioningChange.IsServiceProvisioned;
    }
    else if (event->Type == DeviceEventType::kCommissioningComplete)
    {
        BaseApplication::sIsProvisioned = true;
        ChipLogProgress(AppServer, "[SILABS] Commissioning complete event received");
    }
}

void BaseApplication::OutputQrCode(bool /* refreshLCD */) {}

bool BaseApplication::GetProvisionStatus()
{
    return BaseApplication::sIsProvisioned;
}

// ============================================================================
// Matter Data Model Callbacks & Linux AppMain TestEventTrigger Hooks
// ============================================================================

void MatterPostAttributeChangeCallback(const chip::app::ConcreteAttributePath & attributePath, uint8_t type, uint16_t size,
                                       uint8_t * value)
{
    VerifyOrReturn(CustomerAppTask::GetAppTask().IsApplicationInitialized());
    CustomerAppTask::GetAppTask().DMPostAttributeChangeCallback(attributePath, type, size, value);
}

void emberAfOnOffClusterInitCallback(chip::EndpointId /* endpoint */) {}

bool HandleSmokeCOTestEventTrigger(uint64_t /* eventTrigger */)
{
    return false;
}

bool HandleBooleanStateConfigurationTestEventTrigger(uint64_t /* eventTrigger */)
{
    return false;
}

namespace chip {

CHIP_ERROR BooleanStateConfigurationTestEventTriggerHandler::HandleEventTrigger(uint64_t eventTrigger)
{
    eventTrigger = clearEndpointInEventTrigger(eventTrigger);
    return HandleBooleanStateConfigurationTestEventTrigger(eventTrigger) ? CHIP_NO_ERROR : CHIP_ERROR_INVALID_ARGUMENT;
}

} // namespace chip

#if defined(CHIP_LINUX_USE_SILABS_BLE_WIFI) && CHIP_LINUX_USE_SILABS_BLE_WIFI

#if CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE

// ============================================================================
// Silicon Labs BGAPI (sl_bt_*) over HCI H4 PTY (/dev/ttySilabsBT0) + ATT GATT
// ============================================================================

#ifndef SL_STATUS_IO
#define SL_STATUS_IO ((sl_status_t) 0x0013)
#endif

namespace {

enum class BtBootState : uint8_t
{
    kPending = 0,
    kReady   = 1,
    kFailed  = 2,
};

std::mutex gBtPtyMutex;
int gBtPtyFd = -1;
std::atomic<bool> gBtPtyMode{ false };
std::atomic<bool> gBtReaderRunning{ false };
std::atomic<bool> gBtReaderStop{ false };
std::thread gBtReaderThread;

std::mutex gBtBootMutex;
std::condition_variable gBtBootCv;
BtBootState gBtBootState = BtBootState::kPending;

std::atomic<uint16_t> gActiveHciConnHandle{ 0x0040 };
std::atomic<uint16_t> gCccdValue{ 0 };
std::mutex gAdvStateMutex;
bd_addr gAdvRandomAddr = { { 0 } };
bool gHasAdvRandomAddr = false;
std::atomic<uint16_t> gAdvIntervalMin{ 0x0020 };
std::atomic<uint16_t> gAdvIntervalMax{ 0x0040 };

constexpr size_t kMaxBtSoftTimers = 16;
struct BtSoftTimerEntry
{
    osTimerId_t timer = nullptr;
    uint32_t gen      = 0;
    uint8_t handle    = 0;
    bool active       = false;
    bool singleShot   = true;
};
std::mutex gBtSoftTimerMutex;
BtSoftTimerEntry gBtSoftTimers[kMaxBtSoftTimers];

void CancelAllBtSoftTimers()
{
    std::vector<osTimerId_t> toStop;
    {
        std::lock_guard<std::mutex> lock(gBtSoftTimerMutex);
        for (auto & entry : gBtSoftTimers)
        {
            entry.gen++;
            entry.active = false;
            if (entry.timer != nullptr)
            {
                toStop.push_back(entry.timer);
            }
        }
    }
    for (osTimerId_t t : toStop)
    {
        (void) osTimerStop(t);
    }
}

void BtSoftTimerCallback(void * arg)
{
    const uint32_t packed = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
    const uint8_t handle  = static_cast<uint8_t>(packed & 0xFFU);
    const uint32_t gen    = packed >> 8;
    if (handle >= kMaxBtSoftTimers || gBtReaderStop.load())
    {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(gBtSoftTimerMutex);
        const auto & entry = gBtSoftTimers[handle];
        if (!entry.active || (entry.gen & 0x00FFFFFFU) != gen)
        {
            return;
        }
    }
    const CHIP_ERROR err = DeviceLayer::SystemLayer().ScheduleLambda([handle, gen]() {
        if (gBtReaderStop.load())
        {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(gBtSoftTimerMutex);
            auto & entry = gBtSoftTimers[handle];
            if (!entry.active || (entry.gen & 0x00FFFFFFU) != gen)
            {
                return;
            }
            if (entry.singleShot)
            {
                entry.active = false;
            }
        }
        sl_bt_msg_t evt{};
        evt.header                            = sl_bt_evt_system_soft_timer_id;
        evt.data.evt_system_soft_timer.handle = handle;
        chip::DeviceLayer::Internal::BLEMgrImpl().HandleSoftTimerEvent(&evt);
    });
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(DeviceLayer, "Failed to schedule BT soft timer %u: %" CHIP_ERROR_FORMAT, static_cast<unsigned>(handle),
                     err.Format());
    }
}

bool WriteAllToFd(int fd, const uint8_t * buf, size_t len)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    size_t off          = 0;
    while (off < len)
    {
        if (gBtReaderStop.load())
        {
            return false;
        }
        ssize_t n = write(fd, buf + off, len - off);
        if (n > 0)
        {
            off += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR)
        {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline)
            {
                return false;
            }
            const auto remMs  = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            struct pollfd pfd = { fd, POLLOUT, 0 };
            const int waitMs  = static_cast<int>(std::min<int64_t>(std::max<int64_t>(remMs, 1), 50));
            const int pr      = poll(&pfd, 1, waitMs);
            if (pr < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }
                return false;
            }
            if (pr > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
            {
                return false;
            }
            continue;
        }
        return false;
    }
    return true;
}

bool ReadExactFromFd(int fd, uint8_t * buf, size_t len)
{
    size_t off = 0;
    while (off < len && !gBtReaderStop.load())
    {
        struct pollfd pfd = { fd, POLLIN, 0 };
        int pr            = poll(&pfd, 1, 200);
        if (pr == 0)
        {
            continue;
        }
        if (pr < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return false;
        }
        if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0 && (pfd.revents & POLLIN) == 0)
        {
            return false;
        }
        ssize_t n = read(fd, buf + off, len - off);
        if (n <= 0)
        {
            if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
            {
                continue;
            }
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return off == len;
}

sl_status_t SendHciCommand(uint16_t opcode, const uint8_t * params, uint8_t paramLen)
{
    std::lock_guard<std::mutex> lock(gBtPtyMutex);
    if (gBtPtyFd < 0)
    {
        return gBtPtyMode.load() ? SL_STATUS_INVALID_STATE : SL_STATUS_OK;
    }
    uint8_t frame[260];
    frame[0] = 0x01; // H4 Command
    frame[1] = static_cast<uint8_t>(opcode & 0xFF);
    frame[2] = static_cast<uint8_t>((opcode >> 8) & 0xFF);
    frame[3] = paramLen;
    if (paramLen > 0 && params != nullptr)
    {
        std::memcpy(&frame[4], params, paramLen);
    }
    return WriteAllToFd(gBtPtyFd, frame, static_cast<size_t>(4 + paramLen)) ? SL_STATUS_OK : SL_STATUS_IO;
}

sl_status_t SendHciAclData(uint16_t connHandle, uint16_t cid, const uint8_t * payload, uint16_t len)
{
    std::lock_guard<std::mutex> lock(gBtPtyMutex);
    if (gBtPtyFd < 0)
    {
        return gBtPtyMode.load() ? SL_STATUS_INVALID_STATE : SL_STATUS_OK;
    }
    const uint16_t aclLen      = static_cast<uint16_t>(len + 4);
    const uint16_t handleFlags = static_cast<uint16_t>((connHandle & 0x0FFF) | 0x2000);
    std::vector<uint8_t> frame(9 + len);
    frame[0] = 0x02; // H4 ACL Data
    frame[1] = static_cast<uint8_t>(handleFlags & 0xFF);
    frame[2] = static_cast<uint8_t>((handleFlags >> 8) & 0xFF);
    frame[3] = static_cast<uint8_t>(aclLen & 0xFF);
    frame[4] = static_cast<uint8_t>((aclLen >> 8) & 0xFF);
    frame[5] = static_cast<uint8_t>(len & 0xFF);
    frame[6] = static_cast<uint8_t>((len >> 8) & 0xFF);
    frame[7] = static_cast<uint8_t>(cid & 0xFF);
    frame[8] = static_cast<uint8_t>((cid >> 8) & 0xFF);
    if (len > 0 && payload != nullptr)
    {
        std::memcpy(&frame[9], payload, len);
    }
    return WriteAllToFd(gBtPtyFd, frame.data(), frame.size()) ? SL_STATUS_OK : SL_STATUS_IO;
}

sl_status_t SendAttErrorRsp(uint16_t connHandle, uint8_t reqOpcode, uint16_t attrHandle, uint8_t errorCode)
{
    const uint8_t rsp[5] = {
        0x01, reqOpcode, static_cast<uint8_t>(attrHandle & 0xFF), static_cast<uint8_t>((attrHandle >> 8) & 0xFF), errorCode,
    };
    return SendHciAclData(connHandle, 0x0004, rsp, sizeof(rsp));
}

void HandleAttPdu(uint16_t connHandle, const uint8_t * attPdu, uint16_t attLen)
{
    if (attLen < 1)
    {
        return;
    }
    const uint8_t opcode = attPdu[0];
    switch (opcode)
    {
    case 0x02: { // ATT_EXCHANGE_MTU_REQ
        if (attLen < 3)
        {
            SendAttErrorRsp(connHandle, opcode, 0x0000, 0x04);
            return;
        }
        const uint16_t clientMtu     = static_cast<uint16_t>(attPdu[1] | (attPdu[2] << 8));
        const uint16_t serverMtu     = 247;
        const uint16_t negotiatedMtu = std::min<uint16_t>(std::max<uint16_t>(clientMtu, 23), serverMtu);
        const uint8_t rsp[3]         = {
            0x03,
            static_cast<uint8_t>(serverMtu & 0xFF),
            static_cast<uint8_t>((serverMtu >> 8) & 0xFF),
        };
        SendHciAclData(connHandle, 0x0004, rsp, sizeof(rsp));

        sl_bt_msg_t evt{};
        evt.header                                 = sl_bt_evt_gatt_mtu_exchanged_id;
        evt.data.evt_gatt_mtu_exchanged.connection = 1;
        evt.data.evt_gatt_mtu_exchanged.mtu        = negotiatedMtu;
        sl_bt_on_event(&evt);
        break;
    }

    case 0x10: { // ATT_READ_BY_GROUP_TYPE_REQ
        if (attLen < 7)
        {
            SendAttErrorRsp(connHandle, opcode, 0x0000, 0x04);
            return;
        }
        const uint16_t startHandle = static_cast<uint16_t>(attPdu[1] | (attPdu[2] << 8));
        const uint16_t endHandle   = static_cast<uint16_t>(attPdu[3] | (attPdu[4] << 8));
        const uint16_t groupUuid   = (attLen == 7) ? static_cast<uint16_t>(attPdu[5] | (attPdu[6] << 8)) : 0;
        // Primary Service 0x2800 -> Matter Service 0xFFF6 spanning handles 0x0010 (16) .. 0x0015 (21)
        if (groupUuid == 0x2800 && startHandle <= 0x0010 && endHandle >= 0x0010)
        {
            const uint8_t rsp[8] = { 0x11, 0x06, 0x10, 0x00, 0x15, 0x00, 0xF6, 0xFF };
            SendHciAclData(connHandle, 0x0004, rsp, sizeof(rsp));
        }
        else
        {
            SendAttErrorRsp(connHandle, opcode, startHandle, 0x0A);
        }
        break;
    }

    case 0x06: { // ATT_FIND_BY_TYPE_VALUE_REQ
        if (attLen < 7)
        {
            SendAttErrorRsp(connHandle, opcode, 0x0000, 0x04);
            return;
        }
        const uint16_t startHandle = static_cast<uint16_t>(attPdu[1] | (attPdu[2] << 8));
        const uint16_t endHandle   = static_cast<uint16_t>(attPdu[3] | (attPdu[4] << 8));
        const uint16_t attrType    = static_cast<uint16_t>(attPdu[5] | (attPdu[6] << 8));
        if (attrType == 0x2800 && attLen >= 9 && attPdu[7] == 0xF6 && attPdu[8] == 0xFF && startHandle <= 0x0010 &&
            endHandle >= 0x0010)
        {
            const uint8_t rsp[5] = { 0x07, 0x10, 0x00, 0x15, 0x00 };
            SendHciAclData(connHandle, 0x0004, rsp, sizeof(rsp));
        }
        else
        {
            SendAttErrorRsp(connHandle, opcode, startHandle, 0x0A);
        }
        break;
    }

    case 0x08: { // ATT_READ_BY_TYPE_REQ
        if (attLen < 7)
        {
            SendAttErrorRsp(connHandle, opcode, 0x0000, 0x04);
            return;
        }
        const uint16_t startHandle = static_cast<uint16_t>(attPdu[1] | (attPdu[2] << 8));
        const uint16_t endHandle   = static_cast<uint16_t>(attPdu[3] | (attPdu[4] << 8));
        const uint16_t attrType    = (attLen == 7) ? static_cast<uint16_t>(attPdu[5] | (attPdu[6] << 8)) : 0;
        if (attrType == 0x2803)
        {
            // C1 (RX): decl handle 0x0011 (17), value handle 0x0012 (18 = gattdb_CHIPoBLEChar_Rx), props 0x08 (Write)
            if (startHandle <= 0x0011 && endHandle >= 0x0011)
            {
                const uint8_t rsp[23] = {
                    0x09, 0x15, 0x11, 0x00, 0x08, 0x12, 0x00, 0x11, 0x9d, 0x9f, 0x42, 0x9c,
                    0x4f, 0x9f, 0x95, 0x59, 0x45, 0x3d, 0x26, 0xf5, 0x2e, 0xee, 0x18,
                };
                SendHciAclData(connHandle, 0x0004, rsp, sizeof(rsp));
                return;
            }
            // C2 (TX): decl handle 0x0013 (19), value handle 0x0014 (20 = gattdb_CHIPoBLEChar_Tx), props 0x20 (Indicate)
            if (startHandle <= 0x0013 && endHandle >= 0x0013)
            {
                const uint8_t rsp[23] = {
                    0x09, 0x15, 0x13, 0x00, 0x20, 0x14, 0x00, 0x12, 0x9d, 0x9f, 0x42, 0x9c,
                    0x4f, 0x9f, 0x95, 0x59, 0x45, 0x3d, 0x26, 0xf5, 0x2e, 0xee, 0x18,
                };
                SendHciAclData(connHandle, 0x0004, rsp, sizeof(rsp));
                return;
            }
        }
        SendAttErrorRsp(connHandle, opcode, startHandle, 0x0A);
        break;
    }

    case 0x04: { // ATT_FIND_INFORMATION_REQ
        if (attLen < 5)
        {
            SendAttErrorRsp(connHandle, opcode, 0x0000, 0x04);
            return;
        }
        const uint16_t startHandle = static_cast<uint16_t>(attPdu[1] | (attPdu[2] << 8));
        const uint16_t endHandle   = static_cast<uint16_t>(attPdu[3] | (attPdu[4] << 8));
        // CCCD (0x2902) for C2 (TX) is at handle 0x0015 (21)
        if (startHandle <= 0x0015 && endHandle >= 0x0015)
        {
            const uint8_t rsp[6] = { 0x05, 0x01, 0x15, 0x00, 0x02, 0x29 };
            SendHciAclData(connHandle, 0x0004, rsp, sizeof(rsp));
        }
        else
        {
            SendAttErrorRsp(connHandle, opcode, startHandle, 0x0A);
        }
        break;
    }

    case 0x0A: { // ATT_READ_REQ
        if (attLen < 3)
        {
            SendAttErrorRsp(connHandle, opcode, 0x0000, 0x04);
            return;
        }
        const uint16_t attrHandle = static_cast<uint16_t>(attPdu[1] | (attPdu[2] << 8));
        if (attrHandle == 0x0015)
        {
            const uint16_t cccd  = gCccdValue.load();
            const uint8_t rsp[3] = {
                0x0B,
                static_cast<uint8_t>(cccd & 0xFF),
                static_cast<uint8_t>((cccd >> 8) & 0xFF),
            };
            SendHciAclData(connHandle, 0x0004, rsp, sizeof(rsp));
        }
#if CHIP_ENABLE_ADDITIONAL_DATA_ADVERTISING
        else if (attrHandle == gattdb_CHIPoBLEChar_C3)
        {
            sl_bt_msg_t evt{};
            evt.header                                                = sl_bt_evt_gatt_server_user_read_request_id;
            evt.data.evt_gatt_server_user_read_request.connection     = 1;
            evt.data.evt_gatt_server_user_read_request.characteristic = gattdb_CHIPoBLEChar_C3;
            evt.data.evt_gatt_server_user_read_request.att_opcode     = opcode;
            evt.data.evt_gatt_server_user_read_request.offset         = 0;
            sl_bt_on_event(&evt);
        }
#endif // CHIP_ENABLE_ADDITIONAL_DATA_ADVERTISING
        else
        {
            SendAttErrorRsp(connHandle, opcode, attrHandle, 0x0A);
        }
        break;
    }

    case 0x12:   // ATT_WRITE_REQ
    case 0x52: { // ATT_WRITE_CMD
        if (attLen < 3)
        {
            if (opcode == 0x12)
            {
                SendAttErrorRsp(connHandle, opcode, 0x0000, 0x04);
            }
            return;
        }
        const uint16_t attrHandle = static_cast<uint16_t>(attPdu[1] | (attPdu[2] << 8));
        const uint8_t * valPtr    = attPdu + 3;
        const uint16_t valLen     = static_cast<uint16_t>(attLen - 3);

        if (attrHandle != 0x0015 && attrHandle != gattdb_CHIPoBLEChar_Rx)
        {
            if (opcode == 0x12)
            {
                SendAttErrorRsp(connHandle, opcode, attrHandle, 0x0A);
            }
            return;
        }

        if (opcode == 0x12)
        {
            const uint8_t writeRsp[1] = { 0x13 };
            SendHciAclData(connHandle, 0x0004, writeRsp, sizeof(writeRsp));
        }

        if (attrHandle == 0x0015)
        {
            const uint16_t cccd =
                (valLen >= 2) ? static_cast<uint16_t>(valPtr[0] | (valPtr[1] << 8)) : (valLen == 1 ? valPtr[0] : 0);
            gCccdValue.store(cccd);
            sl_bt_msg_t evt{};
            evt.header                                                         = sl_bt_evt_gatt_server_characteristic_status_id;
            evt.data.evt_gatt_server_characteristic_status.connection          = 1;
            evt.data.evt_gatt_server_characteristic_status.characteristic      = gattdb_CHIPoBLEChar_Tx;
            evt.data.evt_gatt_server_characteristic_status.status_flags        = sl_bt_gatt_server_client_config;
            evt.data.evt_gatt_server_characteristic_status.client_config_flags = cccd;
            sl_bt_on_event(&evt);
        }
        else if (attrHandle == gattdb_CHIPoBLEChar_Rx)
        {
            sl_bt_msg_t evt{};
            evt.header                                                 = sl_bt_evt_gatt_server_attribute_value_id;
            evt.data.evt_gatt_server_user_write_request.connection     = 1;
            evt.data.evt_gatt_server_user_write_request.characteristic = gattdb_CHIPoBLEChar_Rx;
            evt.data.evt_gatt_server_user_write_request.att_opcode     = opcode;
            evt.data.evt_gatt_server_user_write_request.offset         = 0;
            const uint16_t copyLen = std::min<uint16_t>(valLen, sizeof(evt.data.evt_gatt_server_user_write_request.value.data));
            evt.data.evt_gatt_server_user_write_request.value.len = copyLen;
            if (copyLen > 0)
            {
                std::memcpy(evt.data.evt_gatt_server_user_write_request.value.data, valPtr, copyLen);
            }
            sl_bt_on_event(&evt);
        }
        break;
    }

    case 0x1E: { // ATT_HANDLE_VALUE_CFM
        sl_bt_msg_t evt{};
        evt.header                                                         = sl_bt_evt_gatt_server_characteristic_status_id;
        evt.data.evt_gatt_server_characteristic_status.connection          = 1;
        evt.data.evt_gatt_server_characteristic_status.characteristic      = gattdb_CHIPoBLEChar_Tx;
        evt.data.evt_gatt_server_characteristic_status.status_flags        = sl_bt_gatt_server_confirmation;
        evt.data.evt_gatt_server_characteristic_status.client_config_flags = gCccdValue.load();
        sl_bt_on_event(&evt);
        break;
    }

    default:
        if (opcode != 0x01 && (opcode & 0x40) == 0)
        {
            SendAttErrorRsp(connHandle, opcode, 0x0000, 0x06);
        }
        break;
    }
}

void SilabsBtHciReaderLoop()
{
    // Reset the HCI controller. sl_bt_evt_system_boot_id is delivered to
    // BLEManagerImpl only after the controller answers HCI_Reset with a
    // successful Command Complete (handled in the event loop below).
    bool bootDelivered = false;
    if (SendHciCommand(0x0C03, nullptr, 0) != SL_STATUS_OK)
    {
        ChipLogError(DeviceLayer, "[SILABS-BGAPI] Failed to send HCI_Reset on PTY");
        {
            std::lock_guard<std::mutex> lock(gBtBootMutex);
            gBtBootState = BtBootState::kFailed;
        }
        gBtBootCv.notify_all();
        gBtReaderRunning.store(false);
        return;
    }

    while (!gBtReaderStop.load())
    {
        uint8_t pktType = 0;
        if (!ReadExactFromFd(gBtPtyFd, &pktType, 1))
        {
            break;
        }

        if (pktType == 0x04) // HCI Event
        {
            uint8_t hdr[2] = { 0, 0 };
            if (!ReadExactFromFd(gBtPtyFd, hdr, 2))
            {
                break;
            }
            const uint8_t evtCode  = hdr[0];
            const uint8_t paramLen = hdr[1];
            std::vector<uint8_t> params(paramLen);
            if (paramLen > 0 && !ReadExactFromFd(gBtPtyFd, params.data(), paramLen))
            {
                break;
            }

            if (evtCode == 0x0E && paramLen >= 4 && !bootDelivered) // Command Complete
            {
                const uint16_t opcode = static_cast<uint16_t>(params[1] | (params[2] << 8));
                if (opcode == 0x0C03)
                {
                    if (params[3] != 0x00)
                    {
                        ChipLogError(DeviceLayer, "[SILABS-BGAPI] HCI_Reset failed with status 0x%02x",
                                     static_cast<unsigned>(params[3]));
                        {
                            std::lock_guard<std::mutex> lock(gBtBootMutex);
                            gBtBootState = BtBootState::kFailed;
                        }
                        gBtBootCv.notify_all();
                        break;
                    }
                    bootDelivered = true;
                    ChipLogProgress(DeviceLayer, "[SILABS-BGAPI] HCI_Reset Command Complete; delivering system boot event");
                    // Mark bootReady BEFORE delivering sl_bt_on_event(&bootEvt) so
                    // ConfigureBle() unblocks without lock-order inversion.
                    {
                        std::lock_guard<std::mutex> lock(gBtBootMutex);
                        gBtBootState = BtBootState::kReady;
                    }
                    gBtBootCv.notify_all();

                    sl_bt_msg_t bootEvt{};
                    bootEvt.header                     = sl_bt_evt_system_boot_id;
                    bootEvt.data.evt_system_boot.major = 4;
                    bootEvt.data.evt_system_boot.minor = 4;
                    bootEvt.data.evt_system_boot.patch = 0;
                    bootEvt.data.evt_system_boot.build = 1;
                    sl_bt_on_event(&bootEvt);
                }
            }
            else if (evtCode == 0x3E && paramLen >= 1) // LE Meta Event
            {
                const uint8_t subEvt = params[0];
                if ((subEvt == 0x01 && paramLen >= 19) || (subEvt == 0x0A && paramLen >= 31))
                {
                    const uint8_t status = params[1];
                    if (status == 0x00)
                    {
                        const uint16_t connHdl = static_cast<uint16_t>((params[2] | (params[3] << 8)) & 0x0FFF);
                        gActiveHciConnHandle.store(connHdl);
                        gCccdValue.store(0);
                        ChipLogProgress(DeviceLayer, "New BLE connection: conn=0x%02x", static_cast<unsigned>(connHdl));

                        // BGAPI translation of HCI LE (Enhanced) Connection Complete.
                        sl_bt_msg_t openEvt{};
                        openEvt.header                                = sl_bt_evt_connection_opened_id;
                        openEvt.data.evt_connection_opened.connection = 1;
                        openEvt.data.evt_connection_opened.master     = 0;
                        openEvt.data.evt_connection_opened.bonding    = 0xFF;
                        openEvt.data.evt_connection_opened.advertiser = 0;
                        std::memcpy(openEvt.data.evt_connection_opened.address.addr, &params[6], 6);
                        openEvt.data.evt_connection_opened.address_type = params[5];
                        sl_bt_on_event(&openEvt);
                        // sl_bt_evt_gatt_mtu_exchanged_id is emitted only when the
                        // central actually sends ATT_EXCHANGE_MTU_REQ (see HandleAttPdu);
                        // until then BLEManagerImpl keeps the ATT default MTU of 23.
                    }
                }
            }
            else if (evtCode == 0x05 && paramLen >= 4) // Disconnection Complete
            {
                const uint8_t reason = params[3];
                gCccdValue.store(0);
                CancelAllBtSoftTimers();

                uint16_t closeReason = SL_STATUS_BT_CTRL_REMOTE_USER_TERMINATED;
                if (reason == 0x16)
                {
                    closeReason = SL_STATUS_BT_CTRL_CONNECTION_TERMINATED_BY_LOCAL_HOST;
                }
                sl_bt_msg_t closeEvt{};
                closeEvt.header                                = sl_bt_evt_connection_closed_id;
                closeEvt.data.evt_connection_closed.connection = 1;
                closeEvt.data.evt_connection_closed.reason     = closeReason;
                sl_bt_on_event(&closeEvt);
            }
        }
        else if (pktType == 0x02) // HCI ACL Data
        {
            uint8_t hdr[4] = { 0, 0, 0, 0 };
            if (!ReadExactFromFd(gBtPtyFd, hdr, 4))
            {
                break;
            }
            const uint16_t connHandle = static_cast<uint16_t>((hdr[0] | (hdr[1] << 8)) & 0x0FFF);
            const uint16_t aclLen     = static_cast<uint16_t>(hdr[2] | (hdr[3] << 8));
            std::vector<uint8_t> aclPayload(aclLen);
            if (aclLen > 0 && !ReadExactFromFd(gBtPtyFd, aclPayload.data(), aclLen))
            {
                break;
            }
            if (aclLen >= 4)
            {
                const uint16_t l2capLen = static_cast<uint16_t>(aclPayload[0] | (aclPayload[1] << 8));
                const uint16_t cid      = static_cast<uint16_t>(aclPayload[2] | (aclPayload[3] << 8));
                const uint16_t availLen = static_cast<uint16_t>(aclLen - 4);
                const uint16_t pduLen   = std::min<uint16_t>(l2capLen, availLen);
                if (cid == 0x0004 && pduLen > 0)
                {
                    gActiveHciConnHandle.store(connHandle);
                    HandleAttPdu(connHandle, aclPayload.data() + 4, pduLen);
                }
            }
        }
    }

    CancelAllBtSoftTimers();
    {
        std::lock_guard<std::mutex> lock(gBtBootMutex);
        if (gBtBootState == BtBootState::kPending)
        {
            gBtBootState = BtBootState::kFailed;
        }
    }
    gBtBootCv.notify_all();
    gBtReaderRunning.store(false);
}

} // namespace

namespace chip {
namespace DeviceLayer {
namespace Internal {

CHIP_ERROR BLEManagerImpl::ConfigureBle(uint32_t /* aAdapterId */, bool /* aIsCentral */)
{
    if (gBtReaderRunning.load())
    {
        std::lock_guard<std::mutex> lock(gBtBootMutex);
        if (gBtBootState == BtBootState::kReady)
        {
            return CHIP_NO_ERROR;
        }
    }

    // Reap any exited or failed reader thread and close its FD before reconfiguring.
    ShutdownSilabsBlePosix();

    const char * ptyPath = std::getenv("SILABS_BT_PTY_PATH");
    if (ptyPath == nullptr || ptyPath[0] == '\0')
    {
        ptyPath = "/dev/ttySilabsBT0";
    }

    int fd = open(ptyPath, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd >= 0)
    {
        struct termios tio;
        if (tcgetattr(fd, &tio) == 0)
        {
            cfmakeraw(&tio);
            (void) tcsetattr(fd, TCSANOW, &tio);
        }
        {
            std::lock_guard<std::mutex> bootLock(gBtBootMutex);
            gBtBootState = BtBootState::kPending;
        }
        {
            std::lock_guard<std::mutex> lock(gBtPtyMutex);
            gBtPtyFd = fd;
            gBtPtyMode.store(true);
            ChipLogProgress(DeviceLayer, "[SILABS-BGAPI] Opened HCI H4 UART PTY %s (fd=%d)", ptyPath, fd);
            gBtReaderStop.store(false);
            gBtReaderRunning.store(true);
            gBtReaderThread = std::thread(SilabsBtHciReaderLoop);
        }

        BtBootState finalState = BtBootState::kPending;
        {
            std::unique_lock<std::mutex> bootLock(gBtBootMutex);
            (void) gBtBootCv.wait_for(bootLock, std::chrono::seconds(5),
                                      []() { return gBtBootState != BtBootState::kPending || gBtReaderStop.load(); });
            finalState = gBtBootState;
        }
        if (finalState != BtBootState::kReady)
        {
            ChipLogError(DeviceLayer, "[SILABS-BGAPI] HCI_Reset handshake did not complete (state=%u)",
                         static_cast<unsigned>(finalState));
            ShutdownSilabsBlePosix();
            return (finalState == BtBootState::kPending) ? CHIP_ERROR_TIMEOUT : CHIP_ERROR_INTERNAL;
        }
    }
    else
    {
        gBtPtyMode.store(false);
        ChipLogProgress(DeviceLayer, "[SILABS-BGAPI] PTY %s not present (errno=%d); booting Silabs BLE stack in local mode",
                        ptyPath, errno);
        HandleBootEvent();
    }
    return CHIP_NO_ERROR;
}

void ShutdownSilabsBlePosix()
{
    gBtReaderStop.store(true);
    CancelAllBtSoftTimers();
    {
        std::lock_guard<std::mutex> bootLock(gBtBootMutex);
        if (gBtBootState == BtBootState::kPending)
        {
            gBtBootState = BtBootState::kFailed;
        }
    }
    gBtBootCv.notify_all();
    std::thread readerThread;
    {
        std::lock_guard<std::mutex> lock(gBtPtyMutex);
        readerThread = std::move(gBtReaderThread);
    }
    if (readerThread.joinable())
    {
        readerThread.join();
    }
    int fdToClose = -1;
    {
        std::lock_guard<std::mutex> lock(gBtPtyMutex);
        fdToClose = gBtPtyFd;
        gBtPtyFd  = -1;
    }
    if (fdToClose >= 0)
    {
        close(fdToClose);
    }
    gBtReaderRunning.store(false);
}

} // namespace Internal
} // namespace DeviceLayer
} // namespace chip

extern "C" {

void RAIL_GetVersion(RAIL_Version_t * version, bool /* verbose */)
{
    if (version != nullptr)
    {
        version->major = 2;
        version->minor = 16;
        version->rev   = 0;
        version->build = 0;
        version->flags = 0;
    }
}

sl_status_t sl_bt_advertiser_create_set(uint8_t * handle)
{
    if (handle == nullptr)
    {
        return SL_STATUS_INVALID_PARAMETER;
    }
    *handle = 0;
    return SL_STATUS_OK;
}

sl_status_t sl_bt_advertiser_set_random_address(uint8_t /* handle */, uint8_t /* addr_type */, bd_addr address,
                                                bd_addr * address_out)
{
    {
        std::lock_guard<std::mutex> lock(gAdvStateMutex);
        gAdvRandomAddr    = address;
        gHasAdvRandomAddr = true;
    }
    if (address_out != nullptr)
    {
        *address_out = address;
    }
    // HCI_LE_Set_Random_Address (0x2005)
    return SendHciCommand(0x2005, address.addr, 6);
}

sl_status_t sl_bt_legacy_advertiser_set_data(uint8_t /* advertising_set */, uint8_t type, size_t data_len, const uint8_t * data)
{
    if (data_len > 31 || (data_len > 0 && data == nullptr))
    {
        return SL_STATUS_INVALID_PARAMETER;
    }
    uint8_t hciParams[32];
    std::memset(hciParams, 0, sizeof(hciParams));
    hciParams[0] = static_cast<uint8_t>(data_len);
    if (data_len > 0)
    {
        std::memcpy(&hciParams[1], data, data_len);
    }
    // 0x2008 = HCI_LE_Set_Advertising_Data, 0x2009 = HCI_LE_Set_Scan_Response_Data
    const uint16_t opcode = (type == sl_bt_advertiser_advertising_data_packet) ? 0x2008 : 0x2009;
    return SendHciCommand(opcode, hciParams, sizeof(hciParams));
}

sl_status_t sl_bt_advertiser_set_timing(uint8_t /* advertising_set */, uint32_t interval_min, uint32_t interval_max,
                                        uint16_t /* duration */, uint8_t /* max_events */)
{
    gAdvIntervalMin.store(static_cast<uint16_t>(interval_min));
    gAdvIntervalMax.store(static_cast<uint16_t>(interval_max));
    return SL_STATUS_OK;
}

sl_status_t sl_bt_advertiser_configure(uint8_t /* advertising_set */, uint32_t /* flags */)
{
    return SL_STATUS_OK;
}

sl_status_t sl_bt_legacy_advertiser_start(uint8_t /* advertising_set */, uint8_t connect)
{
    uint8_t advParams[15];
    std::memset(advParams, 0, sizeof(advParams));
    const uint16_t intervalMin = gAdvIntervalMin.load();
    const uint16_t intervalMax = gAdvIntervalMax.load();
    bool hasRandomAddr         = false;
    {
        std::lock_guard<std::mutex> lock(gAdvStateMutex);
        hasRandomAddr = gHasAdvRandomAddr;
    }
    advParams[0]  = static_cast<uint8_t>(intervalMin & 0xFF);
    advParams[1]  = static_cast<uint8_t>((intervalMin >> 8) & 0xFF);
    advParams[2]  = static_cast<uint8_t>(intervalMax & 0xFF);
    advParams[3]  = static_cast<uint8_t>((intervalMax >> 8) & 0xFF);
    advParams[4]  = (connect == sl_bt_advertiser_connectable_scannable) ? 0x00 : 0x02;
    advParams[5]  = hasRandomAddr ? 0x01 : 0x00;
    advParams[13] = 0x07; // All 3 advertising channels
    advParams[14] = 0x00;
    // HCI_LE_Set_Advertising_Parameters (0x2006)
    sl_status_t status = SendHciCommand(0x2006, advParams, sizeof(advParams));
    if (status != SL_STATUS_OK)
    {
        return status;
    }

    // HCI_LE_Set_Advertising_Enable (0x200A)
    const uint8_t enable = 0x01;
    status               = SendHciCommand(0x200A, &enable, 1);
    if (status != SL_STATUS_OK)
    {
        return status;
    }
    ChipLogProgress(DeviceLayer, "GATT application registered successfully");
    return SL_STATUS_OK;
}

sl_status_t sl_bt_advertiser_stop(uint8_t /* advertising_set */)
{
    const uint8_t enable = 0x00;
    return SendHciCommand(0x200A, &enable, 1);
}

sl_status_t sl_bt_advertiser_clear_random_address(uint8_t /* advertising_set */)
{
    std::lock_guard<std::mutex> lock(gAdvStateMutex);
    gHasAdvRandomAddr = false;
    return SL_STATUS_OK;
}

sl_status_t sl_bt_advertiser_delete_set(uint8_t /* advertising_set */)
{
    return SL_STATUS_OK;
}

sl_status_t sl_bt_connection_set_default_parameters(uint16_t /* min_interval */, uint16_t /* max_interval */,
                                                    uint16_t /* latency */, uint16_t /* timeout */, uint16_t /* min_ce_length */,
                                                    uint16_t /* max_ce_length */)
{
    return SL_STATUS_OK;
}

sl_status_t sl_bt_connection_set_parameters(uint8_t /* connection */, uint16_t /* min_interval */, uint16_t /* max_interval */,
                                            uint16_t /* latency */, uint16_t /* timeout */, uint16_t /* min_ce_length */,
                                            uint16_t /* max_ce_length */)
{
    return SL_STATUS_OK;
}

sl_status_t sl_bt_connection_close(uint8_t /* connection */)
{
    CancelAllBtSoftTimers();
    const uint16_t connHdl  = gActiveHciConnHandle.load();
    const uint8_t params[3] = {
        static_cast<uint8_t>(connHdl & 0xFF),
        static_cast<uint8_t>((connHdl >> 8) & 0xFF),
        0x13,
    };
    return SendHciCommand(0x0406, params, sizeof(params));
}

sl_status_t sl_bt_system_set_lazy_soft_timer(uint32_t time, uint32_t /* slack */, uint8_t handle, uint8_t single_shot)
{
    if (handle >= kMaxBtSoftTimers)
    {
        return SL_STATUS_INVALID_PARAMETER;
    }
    if (time == 0)
    {
        osTimerId_t timerToStop = nullptr;
        {
            std::lock_guard<std::mutex> lock(gBtSoftTimerMutex);
            auto & entry = gBtSoftTimers[handle];
            entry.gen++;
            entry.active = false;
            timerToStop  = entry.timer;
        }
        if (timerToStop != nullptr)
        {
            (void) osTimerStop(timerToStop);
        }
        return SL_STATUS_OK;
    }

    uint32_t ms = static_cast<uint32_t>((static_cast<uint64_t>(time) * 1000ULL + 32767ULL) / 32768ULL);
    if (ms == 0)
    {
        ms = 1;
    }

    osTimerId_t timerId = nullptr;
    uint32_t packedArg  = 0;
    {
        std::lock_guard<std::mutex> lock(gBtSoftTimerMutex);
        auto & entry     = gBtSoftTimers[handle];
        entry.handle     = handle;
        entry.singleShot = (single_shot != 0);
        entry.gen        = (entry.gen + 1U) & 0x00FFFFFFU;
        if (entry.gen == 0)
        {
            entry.gen = 1U;
        }
        entry.active = true;
        packedArg    = (entry.gen << 8) | static_cast<uint32_t>(handle);
        if (entry.timer == nullptr)
        {
            entry.timer = osTimerNew(BtSoftTimerCallback, entry.singleShot ? osTimerOnce : osTimerPeriodic,
                                     reinterpret_cast<void *>(static_cast<uintptr_t>(packedArg)), nullptr);
        }
        timerId = entry.timer;
    }
    if (timerId == nullptr)
    {
        return SL_STATUS_INVALID_STATE;
    }
    {
        std::lock_guard<std::mutex> lock(gTimerMutex);
        auto * timer = static_cast<PosixTimer *>(timerId);
        timer->type  = (single_shot != 0) ? osTimerOnce : osTimerPeriodic;
        timer->arg   = reinterpret_cast<void *>(static_cast<uintptr_t>(packedArg));
    }
    return (osTimerStart(timerId, ms) == osOK) ? SL_STATUS_OK : SL_STATUS_INVALID_STATE;
}

sl_status_t sl_bt_gatt_server_send_indication(uint8_t /* connection */, uint16_t characteristic, size_t value_len,
                                              const uint8_t * value)
{
    if (value_len > 0 && value == nullptr)
    {
        return SL_STATUS_INVALID_PARAMETER;
    }
    std::vector<uint8_t> attPdu(3 + value_len);
    attPdu[0] = 0x1D; // ATT_HANDLE_VALUE_IND
    attPdu[1] = static_cast<uint8_t>(characteristic & 0xFF);
    attPdu[2] = static_cast<uint8_t>((characteristic >> 8) & 0xFF);
    if (value_len > 0)
    {
        std::memcpy(&attPdu[3], value, value_len);
    }
    return SendHciAclData(gActiveHciConnHandle.load(), 0x0004, attPdu.data(), static_cast<uint16_t>(attPdu.size()));
}

sl_status_t sl_bt_gatt_server_send_user_read_response(uint8_t /* connection */, uint16_t characteristic, uint8_t att_errorcode,
                                                      size_t value_len, const uint8_t * value, uint16_t * sent_len)
{
    const uint16_t connHdl = gActiveHciConnHandle.load();
    if (att_errorcode != 0)
    {
        const sl_status_t st = SendAttErrorRsp(connHdl, 0x0A, characteristic, att_errorcode);
        if (sent_len != nullptr)
        {
            *sent_len = 0;
        }
        return st;
    }
    std::vector<uint8_t> attPdu(1 + value_len);
    attPdu[0] = 0x0B; // ATT_READ_RSP
    if (value_len > 0 && value != nullptr)
    {
        std::memcpy(&attPdu[1], value, value_len);
    }
    const sl_status_t st = SendHciAclData(connHdl, 0x0004, attPdu.data(), static_cast<uint16_t>(attPdu.size()));
    if (sent_len != nullptr)
    {
        *sent_len = (st == SL_STATUS_OK) ? static_cast<uint16_t>(value_len) : 0;
    }
    return st;
}

} // extern "C"

#endif // CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE

// ============================================================================
// Silicon Labs GLib-Free Wi-Fi Commissioning Driver Backend
// ============================================================================

namespace chip {
namespace DeviceLayer {
namespace NetworkCommissioning {

namespace {

std::mutex gWiFiStateMutex;
bool gSilabsWiFiConnected = false;
std::vector<uint8_t> gConnectedSsid;

void NotifyWiFiConnectivityLostIfNeeded()
{
    bool wasConnected = false;
    {
        std::lock_guard<std::mutex> lock(gWiFiStateMutex);
        wasConnected         = gSilabsWiFiConnected;
        gSilabsWiFiConnected = false;
        gConnectedSsid.clear();
    }
    if (wasConnected)
    {
        (void) DeviceLayer::SystemLayer().ScheduleLambda([]() {
            ChipDeviceEvent wifiEvt{};
            wifiEvt.Type                          = DeviceEventType::kWiFiConnectivityChange;
            wifiEvt.WiFiConnectivityChange.Result = kConnectivity_Lost;
            (void) PlatformMgr().PostEvent(&wifiEvt);
        });
    }
}

bool GetInterfaceIPv4Address(const char * ifName, char * outIpBuf, size_t outIpBufLen)
{
    struct ifaddrs * ifaddr = nullptr;
    if (getifaddrs(&ifaddr) != 0)
    {
        return false;
    }
    bool found = false;
    for (struct ifaddrs * ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next)
    {
        if (ifa->ifa_addr == nullptr || ifa->ifa_name == nullptr)
        {
            continue;
        }
        if (std::strcmp(ifa->ifa_name, ifName) == 0 && ifa->ifa_addr->sa_family == AF_INET)
        {
            auto * sa = reinterpret_cast<struct sockaddr_in *>(ifa->ifa_addr);
            if (inet_ntop(AF_INET, &(sa->sin_addr), outIpBuf, static_cast<socklen_t>(outIpBufLen)) != nullptr)
            {
                if (std::strncmp(outIpBuf, "127.", 4) != 0 && std::strncmp(outIpBuf, "0.", 2) != 0)
                {
                    found = true;
                    break;
                }
            }
        }
    }
    freeifaddrs(ifaddr);
    return found;
}

class SilabsScanResponseIterator : public WiFiScanResponseIterator
{
public:
    explicit SilabsScanResponseIterator(std::vector<WiFiScanResponse> items) : mItems(std::move(items)) {}
    size_t Count() override { return mItems.size(); }
    bool Next(WiFiScanResponse & item) override
    {
        if (mIndex >= mItems.size())
        {
            return false;
        }
        item = mItems[mIndex++];
        return true;
    }
    void Release() override {}

private:
    std::vector<WiFiScanResponse> mItems;
    size_t mIndex = 0;
};

// Pure-Python AF_UNIX D-Bus helper (zero gdbus subprocesses, zero credentials in argv).
// Talks directly to fi.w1.wpa_supplicant1 on the system bus using D-Bus wire protocol
// with SASL EXTERNAL auth. Reports only what is read back; errors are redacted to op+type.
constexpr char kWpaDbusHelperSource[] = R"PY(import json, os, select, signal, socket, struct, sys, time

DEST = 'fi.w1.wpa_supplicant1'
ROOT_PATH = '/fi/w1/wpa_supplicant1'
IFACE = 'fi.w1.wpa_supplicant1.Interface'
BSS = 'fi.w1.wpa_supplicant1.BSS'
DBUS_DEST = 'org.freedesktop.DBus'
DBUS_PATH = '/org/freedesktop/DBus'
DBUS_PROPS = 'org.freedesktop.DBus.Properties'

def _align(buf, n):
    rem = len(buf) % n
    if rem:
        buf.extend(b'\x00' * (n - rem))

def _align_pos(pos, n):
    rem = pos % n
    return pos + (n - rem) if rem else pos

def _type_align(sig):
    c = sig[0]
    if c in ('y', 'g'):
        return 1
    if c in ('n', 'q'):
        return 2
    if c in ('b', 'i', 'u', 's', 'o', 'a'):
        return 4
    if c in ('x', 't', 'd', '(', '{'):
        return 8
    return 1

def _split_sig(sig):
    out, i, n = [], 0, len(sig)
    while i < n:
        start = i
        c = sig[i]
        if c == 'a':
            i += 1
            if sig[i] == '{':
                d = 1
                i += 1
                while d:
                    if sig[i] == '{':
                        d += 1
                    elif sig[i] == '}':
                        d -= 1
                    i += 1
            elif sig[i] == '(':
                d = 1
                i += 1
                while d:
                    if sig[i] == '(':
                        d += 1
                    elif sig[i] == ')':
                        d -= 1
                    i += 1
            else:
                sub = _split_sig(sig[i:])[0]
                i += len(sub)
        elif c == '(':
            d = 1
            i += 1
            while d:
                if sig[i] == '(':
                    d += 1
                elif sig[i] == ')':
                    d -= 1
                i += 1
        elif c == '{':
            d = 1
            i += 1
            while d:
                if sig[i] == '{':
                    d += 1
                elif sig[i] == '}':
                    d -= 1
                i += 1
        else:
            i += 1
        out.append(sig[start:i])
    return out

def _marshal(buf, sig, val):
    c = sig[0]
    if c == 'y':
        buf.append(val & 0xFF)
    elif c == 'b':
        _align(buf, 4)
        buf.extend(struct.pack('<I', 1 if val else 0))
    elif c == 'n':
        _align(buf, 2)
        buf.extend(struct.pack('<h', val))
    elif c == 'q':
        _align(buf, 2)
        buf.extend(struct.pack('<H', val))
    elif c == 'i':
        _align(buf, 4)
        buf.extend(struct.pack('<i', val))
    elif c == 'u':
        _align(buf, 4)
        buf.extend(struct.pack('<I', val))
    elif c == 'x':
        _align(buf, 8)
        buf.extend(struct.pack('<q', val))
    elif c == 't':
        _align(buf, 8)
        buf.extend(struct.pack('<Q', val))
    elif c in ('s', 'o'):
        b = val.encode('utf-8') if isinstance(val, str) else bytes(val)
        _align(buf, 4)
        buf.extend(struct.pack('<I', len(b)))
        buf.extend(b)
        buf.append(0)
    elif c == 'g':
        b = val.encode('ascii') if isinstance(val, str) else bytes(val)
        buf.append(len(b))
        buf.extend(b)
        buf.append(0)
    elif c == 'v':
        vsig, vval = val
        _marshal(buf, 'g', vsig)
        _marshal(buf, vsig, vval)
    elif c == 'a':
        elem = sig[1:]
        _align(buf, 4)
        len_pos = len(buf)
        buf.extend(b'\x00\x00\x00\x00')
        _align(buf, _type_align(elem))
        start = len(buf)
        if elem == 'y' and isinstance(val, (bytes, bytearray)):
            buf.extend(val)
        elif elem.startswith('{'):
            ksig, vsig = _split_sig(elem[1:-1])
            items = val.items() if isinstance(val, dict) else val
            for k, v in items:
                _align(buf, 8)
                _marshal(buf, ksig, k)
                _marshal(buf, vsig, v)
        else:
            for item in val:
                _marshal(buf, elem, item)
        struct.pack_into('<I', buf, len_pos, len(buf) - start)
    elif c == '(':
        _align(buf, 8)
        for sub, item in zip(_split_sig(sig[1:-1]), val):
            _marshal(buf, sub, item)
    else:
        raise ValueError('unsupported_sig')

def _unmarshal(data, pos, sig, endian='<'):
    c = sig[0]
    if c == 'y':
        return data[pos], pos + 1
    if c == 'b':
        pos = _align_pos(pos, 4)
        return bool(struct.unpack_from(endian + 'I', data, pos)[0]), pos + 4
    if c == 'n':
        pos = _align_pos(pos, 2)
        return struct.unpack_from(endian + 'h', data, pos)[0], pos + 2
    if c == 'q':
        pos = _align_pos(pos, 2)
        return struct.unpack_from(endian + 'H', data, pos)[0], pos + 2
    if c == 'i':
        pos = _align_pos(pos, 4)
        return struct.unpack_from(endian + 'i', data, pos)[0], pos + 4
    if c == 'u':
        pos = _align_pos(pos, 4)
        return struct.unpack_from(endian + 'I', data, pos)[0], pos + 4
    if c == 'x':
        pos = _align_pos(pos, 8)
        return struct.unpack_from(endian + 'q', data, pos)[0], pos + 8
    if c == 't':
        pos = _align_pos(pos, 8)
        return struct.unpack_from(endian + 'Q', data, pos)[0], pos + 8
    if c == 'd':
        pos = _align_pos(pos, 8)
        return struct.unpack_from(endian + 'd', data, pos)[0], pos + 8
    if c in ('s', 'o'):
        pos = _align_pos(pos, 4)
        n = struct.unpack_from(endian + 'I', data, pos)[0]
        pos += 4
        return data[pos:pos + n].decode('utf-8', 'surrogateescape'), pos + n + 1
    if c == 'g':
        n = data[pos]
        pos += 1
        return data[pos:pos + n].decode('ascii'), pos + n + 1
    if c == 'v':
        vsig, pos = _unmarshal(data, pos, 'g', endian)
        return _unmarshal(data, pos, vsig, endian)
    if c == 'a':
        elem = sig[1:]
        pos = _align_pos(pos, 4)
        n = struct.unpack_from(endian + 'I', data, pos)[0]
        pos += 4
        pos = _align_pos(pos, _type_align(elem))
        end = pos + n
        if elem == 'y':
            return bytes(data[pos:end]), end
        if elem.startswith('{'):
            ksig, vsig = _split_sig(elem[1:-1])
            d = {}
            while pos < end:
                pos = _align_pos(pos, 8)
                k, pos = _unmarshal(data, pos, ksig, endian)
                v, pos = _unmarshal(data, pos, vsig, endian)
                d[k] = v
            return d, end
        arr = []
        while pos < end:
            v, pos = _unmarshal(data, pos, elem, endian)
            arr.append(v)
        return arr, end
    if c == '(':
        pos = _align_pos(pos, 8)
        vals = []
        for sub in _split_sig(sig[1:-1]):
            v, pos = _unmarshal(data, pos, sub, endian)
            vals.append(v)
        return tuple(vals), pos
    raise ValueError('unsupported_sig')

class DBusError(Exception):
    pass

class DBusClient:
    def __init__(self, deadline):
        addr = os.environ.get('DBUS_SYSTEM_BUS_ADDRESS', '')
        path = '/run/dbus/system_bus_socket'
        if addr.startswith('unix:path='):
            path = addr.split('unix:path=', 1)[1].split(',', 1)[0]
        elif not os.path.exists(path) and os.path.exists('/var/run/dbus/system_bus_socket'):
            path = '/var/run/dbus/system_bus_socket'
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(max(0.1, deadline - time.monotonic()))
        self.sock.connect(path)
        self.serial = 0
        self.buf = bytearray()
        self.signals = []
        uid_hex = str(os.geteuid()).encode('ascii').hex().encode('ascii')
        self.sock.sendall(b'\x00AUTH EXTERNAL ' + uid_hex + b'\r\n')
        line = self._readline(deadline)
        if not line.startswith(b'OK '):
            raise DBusError('auth_failed')
        self.sock.sendall(b'BEGIN\r\n')
        self.call(DBUS_DEST, DBUS_PATH, DBUS_DEST, 'Hello', '', (), deadline)

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

    def _recv_into(self, deadline):
        rem = deadline - time.monotonic()
        if rem <= 0:
            raise TimeoutError('dbus_timeout')
        r, _, _ = select.select([self.sock], [], [], rem)
        if not r:
            raise TimeoutError('dbus_timeout')
        chunk = self.sock.recv(65536)
        if not chunk:
            raise EOFError('dbus_eof')
        self.buf.extend(chunk)

    def _readline(self, deadline):
        while True:
            idx = self.buf.find(b'\r\n')
            if idx >= 0:
                line = bytes(self.buf[:idx])
                del self.buf[:idx + 2]
                return line
            self._recv_into(deadline)

    def _read_exact(self, n, deadline):
        while len(self.buf) < n:
            self._recv_into(deadline)
        out = bytes(self.buf[:n])
        del self.buf[:n]
        return out

    def _read_msg(self, deadline):
        fixed = self._read_exact(16, deadline)
        endian = '<' if fixed[0] == ord('l') else '>'
        mtype, flags, ver, body_len, serial, hdr_len = struct.unpack(endian + 'BBBIII', fixed[1:])
        hdr_pad = _align_pos(hdr_len, 8) - hdr_len
        hdr_bytes = self._read_exact(hdr_len + hdr_pad, deadline)
        body_bytes = self._read_exact(body_len, deadline)
        fields = {}
        pos = 0
        while pos < hdr_len:
            pos = _align_pos(pos, 8)
            code = hdr_bytes[pos]
            pos += 1
            val, pos = _unmarshal(hdr_bytes, pos, 'v', endian)
            fields[code] = val
        sig = fields.get(8, '')
        args = []
        if sig:
            bpos = 0
            for sub in _split_sig(sig):
                v, bpos = _unmarshal(body_bytes, bpos, sub, endian)
                args.append(v)
        return mtype, serial, fields, args

    def call(self, dest, path, iface, member, sig, args, deadline):
        self.serial += 1
        ser = self.serial
        body = bytearray()
        if sig:
            for sub, val in zip(_split_sig(sig), args):
                _marshal(body, sub, val)
        fields = [
            (1, ('o', path)),
            (2, ('s', iface)),
            (3, ('s', member)),
            (6, ('s', dest)),
        ]
        if sig:
            fields.append((8, ('g', sig)))
        hdr_arr = bytearray()
        for code, val in fields:
            _align(hdr_arr, 8)
            hdr_arr.append(code)
            _marshal(hdr_arr, 'v', val)
        msg = bytearray(struct.pack('<BBBBIII', ord('l'), 1, 0, 1, len(body), ser, len(hdr_arr)))
        msg.extend(hdr_arr)
        _align(msg, 8)
        msg.extend(body)
        self.sock.settimeout(max(0.1, deadline - time.monotonic()))
        self.sock.sendall(msg)
        while True:
            mtype, _, rfields, rargs = self._read_msg(deadline)
            if mtype == 4:
                self.signals.append((rfields, rargs))
                continue
            if rfields.get(5) != ser:
                continue
            if mtype == 3:
                raise DBusError(rfields.get(4, 'dbus_error'))
            if mtype == 2:
                return rargs

    def wait_signal(self, iface, member, path, deadline):
        for i, (f, a) in enumerate(self.signals):
            if f.get(2) == iface and f.get(3) == member and f.get(1) == path:
                del self.signals[i]
                return a
        while True:
            mtype, _, f, a = self._read_msg(deadline)
            if mtype == 4 and f.get(2) == iface and f.get(3) == member and f.get(1) == path:
                return a

def _security_mask(props):
    privacy = bool(props.get('Privacy', False))
    wpa = props.get('WPA') or {}
    rsn = props.get('RSN') or {}
    wpa_km = set(wpa.get('KeyMgmt') or [])
    rsn_km = set(rsn.get('KeyMgmt') or [])
    mask = 0
    if 'wpa-psk' in wpa_km or 'wpa-psk-sha256' in wpa_km:
        mask |= 0x04
    if 'wpa-psk' in rsn_km or 'wpa-psk-sha256' in rsn_km:
        mask |= 0x08
    if 'sae' in rsn_km or 'sae-ext-key' in rsn_km:
        mask |= 0x10
    if mask == 0:
        if not privacy:
            mask = 0x01
        elif rsn:
            mask = 0x08
        elif wpa:
            mask = 0x04
        else:
            mask = 0x02
    return mask

def _read_bss_props(cli, bpath, deadline):
    try:
        return cli.call(DEST, bpath, DBUS_PROPS, 'GetAll', 's', (BSS,), deadline)[0]
    except DBusError:
        props = {}
        for k in ('SSID', 'BSSID', 'Signal', 'Frequency', 'Privacy', 'WPA', 'RSN'):
            try:
                props[k] = cli.call(DEST, bpath, DBUS_PROPS, 'Get', 'ss', (BSS, k), deadline)[0]
            except DBusError:
                pass
        return props

def _resolve_iface_path(cli, ifname, deadline):
    if not ifname:
        raise ValueError('empty_ifname')
    res = cli.call(DEST, ROOT_PATH, DEST, 'GetInterface', 's', (ifname,), deadline)
    if not res or not res[0]:
        raise RuntimeError('empty_iface_path')
    return str(res[0])

def do_scan(ifname, ssid_hex):
    deadline = time.monotonic() + 12.0
    cli = DBusClient(deadline)
    try:
        iface_path = _resolve_iface_path(cli, ifname, deadline)
        rule = "type='signal',interface='%s',member='ScanDone',path='%s'" % (IFACE, iface_path)
        cli.call(DBUS_DEST, DBUS_PATH, DBUS_DEST, 'AddMatch', 's', (rule,), deadline)
        scan_args = {'Type': ('s', 'active')}
        if ssid_hex:
            scan_args['SSIDs'] = ('aay', [bytes.fromhex(ssid_hex)])
        cli.call(DEST, iface_path, IFACE, 'Scan', 'a{sv}', (scan_args,), deadline)
        done = cli.wait_signal(IFACE, 'ScanDone', iface_path, deadline)
        if done and done[0] is False:
            print('ERROR scan_failed')
            return 2
        bsss = cli.call(DEST, iface_path, DBUS_PROPS, 'Get', 'ss', (IFACE, 'BSSs'), deadline)[0]
        for bpath in bsss:
            props = _read_bss_props(cli, bpath, deadline)
            ssid = props.get('SSID', b'')
            bssid = props.get('BSSID', b'')
            if len(bssid) != 6:
                continue
            sig = int(props.get('Signal', 0))
            freq = int(props.get('Frequency', 0))
            sec = _security_mask(props)
            ssid_field = ssid.hex() if ssid else '-'
            print('BSS %s %s %d %d %d' % (ssid_field, bssid.hex(), sig, freq, sec))
        return 0
    finally:
        cli.close()

def _safe_warn(msg):
    try:
        print('WARN %s' % msg, flush=True)
    except OSError:
        pass

def _handle_sigterm(_signum, _frame):
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    sys.exit(143)

def _cleanup_failed_network(cli, iface_path, net_path):
    if not iface_path or not net_path:
        return
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    cleanup_deadline = time.monotonic() + 2.0
    try:
        cli.call(DEST, iface_path, IFACE, 'RemoveNetwork', 'o', (net_path,), cleanup_deadline)
    except Exception as e:
        _safe_warn('cleanup_remove_network %s %s' % (type(e).__name__, e))
    try:
        cli.call(DEST, iface_path, IFACE, 'Disconnect', '', (), cleanup_deadline)
    except DBusError as e:
        if str(e) != 'fi.w1.wpa_supplicant1.NotConnected':
            _safe_warn('cleanup_disconnect %s %s' % (type(e).__name__, e))
    except Exception as e:
        _safe_warn('cleanup_disconnect %s %s' % (type(e).__name__, e))

def do_connect(ifname, ssid_hex, psk_hex):
    deadline = time.monotonic() + 15.0
    cli = DBusClient(deadline)
    iface_path = ''
    net_path = ''
    completed = False
    try:
        iface_path = _resolve_iface_path(cli, ifname, deadline)
        ssid_bytes = bytes.fromhex(ssid_hex)
        psk_bytes = bytes.fromhex(psk_hex)
        net_args = {'ssid': ('ay', ssid_bytes)}
        if psk_bytes:
            try:
                net_args['psk'] = ('s', psk_bytes.decode('utf-8'))
            except UnicodeDecodeError:
                net_args['psk'] = ('ay', psk_bytes)
        else:
            net_args['key_mgmt'] = ('s', 'NONE')
        net_path = cli.call(DEST, iface_path, IFACE, 'AddNetwork', 'a{sv}', (net_args,), deadline)[0]
        if not net_path:
            print('ERROR add_network_empty')
            return 2
        cli.call(DEST, iface_path, IFACE, 'SelectNetwork', 'o', (net_path,), deadline)
        state = ''
        while time.monotonic() < deadline:
            state = str(cli.call(DEST, iface_path, DBUS_PROPS, 'Get', 'ss', (IFACE, 'State'), deadline)[0])
            if state == 'completed':
                completed = True
                break
            time.sleep(0.2)
        print('STATE %s' % state)
        return 0 if completed else 3
    finally:
        if not completed and net_path:
            _cleanup_failed_network(cli, iface_path, net_path)
        cli.close()

def do_disconnect(ifname):
    deadline = time.monotonic() + 5.0
    cli = DBusClient(deadline)
    try:
        iface_path = _resolve_iface_path(cli, ifname, deadline)
        cli.call(DEST, iface_path, IFACE, 'RemoveAllNetworks', '', (), deadline)
        try:
            cli.call(DEST, iface_path, IFACE, 'Disconnect', '', (), deadline)
        except DBusError as e:
            if str(e) != 'fi.w1.wpa_supplicant1.NotConnected':
                raise
        return 0
    finally:
        cli.close()

if __name__ == '__main__':
    signal.signal(signal.SIGTERM, _handle_sigterm)
    op = 'parse'
    try:
        req = json.load(sys.stdin)
        op = str(req.get('cmd', 'unknown'))
        ifname = str(req.get('ifname', 'wlan0'))
        if op == 'scan':
            sys.exit(do_scan(ifname, req.get('ssid_hex', '')))
        if op == 'disconnect':
            sys.exit(do_disconnect(ifname))
        if op == 'connect':
            sys.exit(do_connect(ifname, req['ssid_hex'], req.get('psk_hex', '')))
        print('ERROR unknown_cmd')
        sys.exit(1)
    except Exception as e:
        print('ERROR %s %s' % (op, type(e).__name__))
        sys.exit(1)
)PY";

std::once_flag gIgnoreSigpipeOnce;

void EnsureSigpipeIgnored()
{
    std::call_once(gIgnoreSigpipeOnce, []() { std::signal(SIGPIPE, SIG_IGN); });
}

bool WriteAllFd(int fd, const void * data, size_t len)
{
    const auto * ptr = static_cast<const uint8_t *>(data);
    size_t off       = 0;
    while (off < len)
    {
        ssize_t n = write(fd, ptr + off, len - off);
        if (n < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return true;
}

std::string BytesToHex(const uint8_t * data, size_t len)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i)
    {
        out.push_back(kHex[(data[i] >> 4) & 0x0F]);
        out.push_back(kHex[data[i] & 0x0F]);
    }
    return out;
}

bool HexToBytes(const std::string & hex, uint8_t * out, size_t outCap, size_t & outLen)
{
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9')
        {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f')
        {
            return 10 + (c - 'a');
        }
        if (c >= 'A' && c <= 'F')
        {
            return 10 + (c - 'A');
        }
        return -1;
    };
    if (hex.size() % 2 != 0 || hex.size() / 2 > outCap)
    {
        return false;
    }
    outLen = hex.size() / 2;
    for (size_t i = 0; i < outLen; ++i)
    {
        const int hi = nibble(hex[2 * i]);
        const int lo = nibble(hex[2 * i + 1]);
        if (hi < 0 || lo < 0)
        {
            return false;
        }
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

void MapWiFiFrequencyToBandAndChannel(int freq, WiFiBand & outBand, uint16_t & outChannel)
{
    if (freq == 5935)
    {
        outBand    = WiFiBand::k6g;
        outChannel = 2;
        return;
    }
    if (freq >= 5955 && freq <= 7115)
    {
        outBand    = WiFiBand::k6g;
        outChannel = static_cast<uint16_t>((freq - 5950) / 5);
        return;
    }
    if (freq >= 4915 && freq < 5925)
    {
        outBand    = WiFiBand::k5g;
        outChannel = ::chip::DeviceLayer::Internal::ConnectivityUtils::MapFrequencyToChannel(static_cast<uint16_t>(freq));
        return;
    }
    outBand    = WiFiBand::k2g4;
    outChannel = (freq > 0 && freq <= UINT16_MAX)
        ? ::chip::DeviceLayer::Internal::ConnectivityUtils::MapFrequencyToChannel(static_cast<uint16_t>(freq))
        : 0;
}

enum class WiFiWorkKind : uint8_t
{
    kScan,
    kConnect,
    kClearProvision,
};

std::mutex gWiFiWorkerMutex;
std::condition_variable gWiFiWorkerCv;
std::thread gWiFiWorkerThread;
bool gWiFiWorkerRunning = false;
std::atomic<uint64_t> gWiFiConnectGen{ 0 };
std::atomic<uint64_t> gWiFiScanGen{ 0 };
std::atomic<bool> gWiFiShutdown{ false };
std::mutex gActiveHelperMutex;
pid_t gActiveHelperPid         = -1;
WiFiWorkKind gActiveHelperKind = WiFiWorkKind::kScan;

std::string GetWiFiInterfaceName()
{
    const char * envIf = std::getenv("SILABS_WIFI_IFACE");
    if (envIf != nullptr && envIf[0] != '\0')
    {
        return std::string(envIf);
    }
    return "wlan0";
}

std::string JsonEscape(const std::string & input)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(input.size());
    for (unsigned char c : input)
    {
        if (c == '\\' || c == '"')
        {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        }
        else if (c == '\b')
        {
            out.append("\\b");
        }
        else if (c == '\f')
        {
            out.append("\\f");
        }
        else if (c == '\n')
        {
            out.append("\\n");
        }
        else if (c == '\r')
        {
            out.append("\\r");
        }
        else if (c == '\t')
        {
            out.append("\\t");
        }
        else if (c < 0x20)
        {
            out.append("\\u00");
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
        else
        {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

struct ClearProvisionSync
{
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    std::atomic<bool> cancelled{ false };
    CHIP_ERROR result = CHIP_ERROR_CANCELLED;
};

struct WiFiWorkItem
{
    WiFiWorkKind kind = WiFiWorkKind::kScan;
    std::vector<uint8_t> ssid;
    std::vector<uint8_t> credentials;
    WiFiDriver::ScanCallback * scanCallback       = nullptr;
    WiFiDriver::ConnectCallback * connectCallback = nullptr;
    uint64_t gen                                  = 0;
    std::shared_ptr<ClearProvisionSync> clearSync;
};

std::deque<WiFiWorkItem> gWiFiWorkQueue;

void CancelActiveHelper(bool cancelConnect, bool cancelScan)
{
    std::lock_guard<std::mutex> lock(gActiveHelperMutex);
    if (gActiveHelperPid > 0)
    {
        const bool shouldCancel = (cancelConnect && gActiveHelperKind == WiFiWorkKind::kConnect) ||
            (cancelScan && gActiveHelperKind == WiFiWorkKind::kScan);
        if (shouldCancel)
        {
            (void) kill(gActiveHelperPid, SIGTERM);
        }
    }
}

void CancelAnyActiveHelper()
{
    std::lock_guard<std::mutex> lock(gActiveHelperMutex);
    if (gActiveHelperPid > 0)
    {
        (void) kill(gActiveHelperPid, SIGTERM);
    }
}

// Runs the pure-Python AF_UNIX D-Bus helper with a 0600 mkstemp script and JSON via
// stdin pipe, avoiding secrets in process argv/cmdline and /tmp fixed-path races.
int RunWpaDbusHelper(const std::string & jsonInput, std::vector<std::string> & lines, WiFiWorkKind workKind, uint64_t workGen,
                     int timeoutMs)
{
    EnsureSigpipeIgnored();

    char tmpl[] = "/tmp/silabs_wpa_dbus_XXXXXX";
    int tmpFd   = mkstemp(tmpl);
    if (tmpFd < 0)
    {
        ChipLogError(NetworkProvisioning, "[SILABS-WIFI] mkstemp failed: %s", strerror(errno));
        return -1;
    }
    const bool wrote = WriteAllFd(tmpFd, kWpaDbusHelperSource, sizeof(kWpaDbusHelperSource) - 1);
    close(tmpFd);
    if (!wrote)
    {
        unlink(tmpl);
        return -1;
    }

    int stdinPipe[2]  = { -1, -1 };
    int stdoutPipe[2] = { -1, -1 };
    if (pipe(stdinPipe) != 0)
    {
        unlink(tmpl);
        return -1;
    }
    if (pipe(stdoutPipe) != 0)
    {
        close(stdinPipe[0]);
        close(stdinPipe[1]);
        unlink(tmpl);
        return -1;
    }

    const pid_t pid = fork();
    if (pid < 0)
    {
        close(stdinPipe[0]);
        close(stdinPipe[1]);
        close(stdoutPipe[0]);
        close(stdoutPipe[1]);
        unlink(tmpl);
        return -1;
    }

    if (pid == 0)
    {
        dup2(stdinPipe[0], STDIN_FILENO);
        dup2(stdoutPipe[1], STDOUT_FILENO);
        dup2(stdoutPipe[1], STDERR_FILENO);
        close(stdinPipe[0]);
        close(stdinPipe[1]);
        close(stdoutPipe[0]);
        close(stdoutPipe[1]);
        const char * const argv[] = { "/usr/bin/python3", tmpl, nullptr };
        execv("/usr/bin/python3", const_cast<char * const *>(argv));
        _exit(127);
    }

    {
        std::lock_guard<std::mutex> lock(gActiveHelperMutex);
        gActiveHelperKind = workKind;
        gActiveHelperPid  = pid;
    }

    close(stdinPipe[0]);
    close(stdoutPipe[1]);

    const bool reqWritten = WriteAllFd(stdinPipe[1], jsonInput.data(), jsonInput.size());
    close(stdinPipe[1]);
    if (!reqWritten)
    {
        ChipLogError(NetworkProvisioning, "[SILABS-WIFI] Failed to write request to D-Bus helper");
        (void) kill(pid, SIGTERM);
        close(stdoutPipe[0]);
        {
            std::lock_guard<std::mutex> lock(gActiveHelperMutex);
            gActiveHelperPid = -1;
        }
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        {
        }
        unlink(tmpl);
        return -1;
    }

    const int flags = fcntl(stdoutPipe[0], F_GETFL, 0);
    if (flags >= 0)
    {
        (void) fcntl(stdoutPipe[0], F_SETFL, flags | O_NONBLOCK);
    }

    std::string collected;
    char buf[512];
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    bool terminated     = false;

    while (true)
    {
        const bool cancelled = gWiFiShutdown.load() || (workKind == WiFiWorkKind::kConnect && workGen != gWiFiConnectGen.load()) ||
            (workKind == WiFiWorkKind::kScan && workGen != gWiFiScanGen.load());
        if (cancelled || std::chrono::steady_clock::now() >= deadline)
        {
            if (!terminated)
            {
                (void) kill(pid, SIGTERM);
                terminated = true;
            }
            break;
        }
        struct pollfd pfd = { stdoutPipe[0], POLLIN, 0 };
        const int pr      = poll(&pfd, 1, 100);
        if (pr < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            break;
        }
        if (pr == 0)
        {
            continue;
        }
        if ((pfd.revents & POLLIN) != 0)
        {
            ssize_t n = read(stdoutPipe[0], buf, sizeof(buf));
            if (n > 0)
            {
                collected.append(buf, static_cast<size_t>(n));
                continue;
            }
            if (n == 0)
            {
                break;
            }
            if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
            {
                break;
            }
        }
        if ((pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0)
        {
            break;
        }
    }
    close(stdoutPipe[0]);

    // Clear gActiveHelperPid under gActiveHelperMutex before reaping pid so no
    // concurrent cancellation can ever signal a recycled PID after waitpid().
    {
        std::lock_guard<std::mutex> lock(gActiveHelperMutex);
        gActiveHelperPid = -1;
    }

    int status = 0;
    if (terminated)
    {
        // Connect cleanup can take up to 2.0s (RemoveNetwork + Disconnect); give kConnect
        // a 2500ms SIGTERM grace window while keeping 500ms for kScan / kClearProvision.
        const int graceMs       = (workKind == WiFiWorkKind::kConnect) ? 2500 : 500;
        const auto killDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(graceMs);
        pid_t w                 = 0;
        while ((w = waitpid(pid, &status, WNOHANG)) == 0 && std::chrono::steady_clock::now() < killDeadline)
        {
            usleep(20000);
        }
        if (w == 0)
        {
            (void) kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            {
            }
        }
    }
    else
    {
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        {
        }
    }

    unlink(tmpl);

    size_t start = 0;
    while (start <= collected.size())
    {
        size_t end       = collected.find('\n', start);
        std::string line = (end == std::string::npos) ? collected.substr(start) : collected.substr(start, end - start);
        while (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        if (!line.empty())
        {
            lines.push_back(std::move(line));
        }
        if (end == std::string::npos)
        {
            break;
        }
        start = end + 1;
    }
    if (terminated)
    {
        return -1;
    }
    return (WIFEXITED(status)) ? WEXITSTATUS(status) : -1;
}

void ExecuteScanWork(const WiFiWorkItem & work)
{
    const uint64_t scanGen = work.gen;
    if (gWiFiShutdown.load() || scanGen != gWiFiScanGen.load())
    {
        return;
    }

    const std::string ifName  = JsonEscape(GetWiFiInterfaceName());
    const std::string ssidHex = BytesToHex(work.ssid.data(), work.ssid.size());
    const std::string payload = std::string("{\"cmd\":\"scan\",\"ifname\":\"") + ifName + "\",\"ssid_hex\":\"" + ssidHex + "\"}";
    std::vector<std::string> lines;
    const int rc = RunWpaDbusHelper(payload, lines, WiFiWorkKind::kScan, scanGen, 15000);

    if (gWiFiShutdown.load() || scanGen != gWiFiScanGen.load())
    {
        return;
    }

    if (rc != 0)
    {
        for (const auto & l : lines)
        {
            ChipLogError(NetworkProvisioning, "[SILABS-WIFI] scan helper: %s", l.c_str());
        }
        ChipLogError(NetworkProvisioning, "[SILABS-WIFI] wpa_supplicant D-Bus scan failed (rc=%d)", rc);
        WiFiDriver::ScanCallback * cb = work.scanCallback;
        const CHIP_ERROR scheduleErr  = DeviceLayer::SystemLayer().ScheduleLambda([cb, scanGen]() {
            if (gWiFiShutdown.load() || scanGen != gWiFiScanGen.load() || cb == nullptr)
            {
                return;
            }
            cb->OnFinished(Status::kUnknownError, CharSpan(), nullptr);
        });
        if (scheduleErr != CHIP_NO_ERROR)
        {
            ChipLogError(NetworkProvisioning, "[SILABS-WIFI] Failed to schedule scan error callback: %" CHIP_ERROR_FORMAT,
                         scheduleErr.Format());
        }
        return;
    }

    std::vector<WiFiScanResponse> results;
    for (const auto & l : lines)
    {
        char ssidField[68] = { 0 };
        char bssidHex[16]  = { 0 };
        int signal         = 0;
        int freq           = 0;
        unsigned secMask   = 0;
        if (std::sscanf(l.c_str(), "BSS %66s %15s %d %d %u", ssidField, bssidHex, &signal, &freq, &secMask) != 5)
        {
            continue;
        }
        WiFiScanResponse resp{};
        size_t ssidLen  = 0;
        size_t bssidLen = 0;
        if (std::strcmp(ssidField, "-") == 0)
        {
            ssidLen = 0;
        }
        else if (!HexToBytes(ssidField, resp.ssid, sizeof(resp.ssid), ssidLen))
        {
            continue;
        }
        if (!HexToBytes(bssidHex, resp.bssid, sizeof(resp.bssid), bssidLen) || bssidLen != 6)
        {
            continue;
        }
        resp.ssidLen = static_cast<uint8_t>(ssidLen);
        if (!work.ssid.empty() && (resp.ssidLen != work.ssid.size() || std::memcmp(resp.ssid, work.ssid.data(), resp.ssidLen) != 0))
        {
            continue;
        }
        if (secMask & 0x01U)
        {
            resp.security.Set(app::Clusters::NetworkCommissioning::WiFiSecurityBitmap::kUnencrypted);
        }
        if (secMask & 0x02U)
        {
            resp.security.Set(app::Clusters::NetworkCommissioning::WiFiSecurityBitmap::kWep);
        }
        if (secMask & 0x04U)
        {
            resp.security.Set(app::Clusters::NetworkCommissioning::WiFiSecurityBitmap::kWpaPersonal);
        }
        if (secMask & 0x08U)
        {
            resp.security.Set(app::Clusters::NetworkCommissioning::WiFiSecurityBitmap::kWpa2Personal);
        }
        if (secMask & 0x10U)
        {
            resp.security.Set(app::Clusters::NetworkCommissioning::WiFiSecurityBitmap::kWpa3Personal);
        }
        MapWiFiFrequencyToBandAndChannel(freq, resp.wiFiBand, resp.channel);
        resp.signal.type     = WirelessSignalType::kdBm;
        resp.signal.strength = static_cast<int8_t>(signal);
        results.push_back(resp);
    }

    ChipLogProgress(NetworkProvisioning, "[SILABS-WIFI] wpa_supplicant D-Bus scan returned %u matching BSS(s)",
                    static_cast<unsigned>(results.size()));

    const Status status           = (!work.ssid.empty() && results.empty()) ? Status::kNetworkNotFound : Status::kSuccess;
    WiFiDriver::ScanCallback * cb = work.scanCallback;
    auto * heapResults            = new std::vector<WiFiScanResponse>(std::move(results));
    const CHIP_ERROR scheduleErr  = DeviceLayer::SystemLayer().ScheduleLambda([cb, scanGen, status, heapResults]() {
        std::unique_ptr<std::vector<WiFiScanResponse>> ownedResults(heapResults);
        if (gWiFiShutdown.load() || scanGen != gWiFiScanGen.load() || cb == nullptr)
        {
            return;
        }
        SilabsScanResponseIterator iter(std::move(*ownedResults));
        cb->OnFinished(status, CharSpan(), &iter);
    });
    if (scheduleErr != CHIP_NO_ERROR)
    {
        ChipLogError(NetworkProvisioning, "[SILABS-WIFI] Failed to schedule scan completion callback: %" CHIP_ERROR_FORMAT,
                     scheduleErr.Format());
        std::unique_ptr<std::vector<WiFiScanResponse>> ownedResults(heapResults);
    }
}

void ExecuteConnectWork(const WiFiWorkItem & work)
{
    if (gWiFiShutdown.load() || work.gen != gWiFiConnectGen.load())
    {
        return;
    }

    const std::string wifiIfName = GetWiFiInterfaceName();
    const std::string payload = std::string("{\"cmd\":\"connect\",\"ifname\":\"") + JsonEscape(wifiIfName) + "\",\"ssid_hex\":\"" +
        BytesToHex(work.ssid.data(), work.ssid.size()) + "\",\"psk_hex\":\"" +
        BytesToHex(work.credentials.data(), work.credentials.size()) + "\"}";
    std::vector<std::string> lines;
    const int rc = RunWpaDbusHelper(payload, lines, WiFiWorkKind::kConnect, work.gen, 20000);
    for (const auto & l : lines)
    {
        ChipLogProgress(NetworkProvisioning, "[SILABS-WIFI] connect helper: %s", l.c_str());
    }

    if (gWiFiShutdown.load() || work.gen != gWiFiConnectGen.load())
    {
        return;
    }

    WiFiDriver::ConnectCallback * callback = work.connectCallback;
    const uint64_t gen                     = work.gen;

    if (rc != 0)
    {
        ChipLogError(NetworkProvisioning, "[SILABS-WIFI] wpa_supplicant did not reach State='completed' (rc=%d)", rc);
        NotifyWiFiConnectivityLostIfNeeded();
        const CHIP_ERROR scheduleErr = DeviceLayer::SystemLayer().ScheduleLambda([callback, gen]() {
            if (gWiFiShutdown.load() || gen != gWiFiConnectGen.load())
            {
                return;
            }
            if (callback != nullptr)
            {
                callback->OnResult(Status::kOtherConnectionFailure, CharSpan(), 0);
            }
        });
        if (scheduleErr != CHIP_NO_ERROR)
        {
            ChipLogError(NetworkProvisioning, "[SILABS-WIFI] Failed to schedule connect error callback: %" CHIP_ERROR_FORMAT,
                         scheduleErr.Format());
        }
        return;
    }

    ChipLogProgress(DeviceLayer, "[SILABS-WIFI] wpa_supplicant State='completed' (read over D-Bus)");

    char ipBuf[Inet::IPAddress::kMaxStringLength] = { 0 };
    bool gotIp                                    = false;
    for (int i = 0; i < 80 && !gotIp && !gWiFiShutdown.load() && gen == gWiFiConnectGen.load(); ++i)
    {
        gotIp = GetInterfaceIPv4Address(wifiIfName.c_str(), ipBuf, sizeof(ipBuf));
        if (!gotIp)
        {
            usleep(100000);
        }
    }
    if (gWiFiShutdown.load() || gen != gWiFiConnectGen.load())
    {
        return;
    }
    if (gotIp)
    {
        ChipLogProgress(NetworkProvisioning, "[SILABS-WIFI] %s DHCPv4 lease %s", wifiIfName.c_str(), ipBuf);
    }
    else
    {
        ChipLogError(NetworkProvisioning, "[SILABS-WIFI] no DHCPv4 lease on %s within 8s", wifiIfName.c_str());
    }

    {
        std::lock_guard<std::mutex> lock(gWiFiStateMutex);
        gSilabsWiFiConnected = true;
        gConnectedSsid       = work.ssid;
    }

    auto deliverConnectSuccess = [callback, gen]() {
        if (gWiFiShutdown.load() || gen != gWiFiConnectGen.load())
        {
            return;
        }
        if (callback != nullptr)
        {
            callback->OnResult(Status::kSuccess, CharSpan(), 0);
        }

        ChipDeviceEvent wifiEvt{};
        wifiEvt.Type                          = DeviceEventType::kWiFiConnectivityChange;
        wifiEvt.WiFiConnectivityChange.Result = kConnectivity_Established;
        (void) PlatformMgr().PostEvent(&wifiEvt);

        const std::string targetIfName = GetWiFiInterfaceName();
        for (chip::Inet::InterfaceAddressIterator it; it.HasCurrent(); it.Next())
        {
            char ifName[Inet::InterfaceId::kMaxIfNameLength] = { 0 };
            if (it.IsUp() && CHIP_NO_ERROR == it.GetInterfaceName(ifName, sizeof(ifName)) &&
                std::strncmp(ifName, targetIfName.c_str(), sizeof(ifName)) == 0)
            {
                chip::Inet::IPAddress addr;
                if (it.GetAddress(addr) != CHIP_NO_ERROR)
                {
                    continue;
                }
                ChipDeviceEvent ipEvt{};
                ipEvt.Type                                 = DeviceEventType::kInternetConnectivityChange;
                ipEvt.InternetConnectivityChange.ipAddress = addr;
                if (addr.IsIPv4())
                {
                    ipEvt.InternetConnectivityChange.IPv4 = kConnectivity_Established;
                    ipEvt.InternetConnectivityChange.IPv6 = kConnectivity_NoChange;
                }
                else
                {
                    ipEvt.InternetConnectivityChange.IPv4 = kConnectivity_NoChange;
                    ipEvt.InternetConnectivityChange.IPv6 = kConnectivity_Established;
                }
                (void) PlatformMgr().PostEvent(&ipEvt);
            }
        }

        (void) DeviceLayer::SystemLayer().StartTimer(
            System::Clock::Milliseconds32(1500), [](System::Layer *, void *) { app::DnssdServer::Instance().StartServer(); },
            nullptr);
    };
    const CHIP_ERROR scheduleErr = DeviceLayer::SystemLayer().ScheduleLambda(deliverConnectSuccess);
    if (scheduleErr != CHIP_NO_ERROR)
    {
        ChipLogError(NetworkProvisioning, "[SILABS-WIFI] Failed to schedule connect completion callback: %" CHIP_ERROR_FORMAT,
                     scheduleErr.Format());
    }
}

void ExecuteClearProvisionWork(const WiFiWorkItem & work)
{
    if (gWiFiShutdown.load() || (work.clearSync != nullptr && work.clearSync->cancelled.load()))
    {
        return;
    }
    const std::string payload = std::string("{\"cmd\":\"disconnect\",\"ifname\":\"") + JsonEscape(GetWiFiInterfaceName()) + "\"}";
    std::vector<std::string> lines;
    const int rc = RunWpaDbusHelper(payload, lines, WiFiWorkKind::kClearProvision, 0, 6000);
    if (rc != 0)
    {
        for (const auto & l : lines)
        {
            ChipLogError(NetworkProvisioning, "[SILABS-WIFI] clear provision helper: %s", l.c_str());
        }
        ChipLogError(NetworkProvisioning, "[SILABS-WIFI] wpa_supplicant D-Bus clear provision failed (rc=%d)", rc);
    }
    NotifyWiFiConnectivityLostIfNeeded();

    if (work.clearSync != nullptr)
    {
        CHIP_ERROR res = (rc == 0) ? CHIP_NO_ERROR : (gWiFiShutdown.load() ? CHIP_ERROR_CANCELLED : CHIP_ERROR_INTERNAL);
        {
            std::lock_guard<std::mutex> lock(work.clearSync->mutex);
            work.clearSync->result = res;
            work.clearSync->done   = true;
        }
        work.clearSync->cv.notify_all();
    }
}

void WiFiWorkerLoop()
{
    while (true)
    {
        WiFiWorkItem item;
        {
            std::unique_lock<std::mutex> lock(gWiFiWorkerMutex);
            gWiFiWorkerCv.wait(lock, []() { return gWiFiShutdown.load() || !gWiFiWorkQueue.empty(); });
            if (gWiFiShutdown.load())
            {
                break;
            }
            item = std::move(gWiFiWorkQueue.front());
            gWiFiWorkQueue.pop_front();
        }

        switch (item.kind)
        {
        case WiFiWorkKind::kScan:
            ExecuteScanWork(item);
            break;
        case WiFiWorkKind::kConnect:
            ExecuteConnectWork(item);
            break;
        case WiFiWorkKind::kClearProvision:
            ExecuteClearProvisionWork(item);
            break;
        }
    }
}

void EnsureWiFiWorkerStartedLocked()
{
    if (!gWiFiWorkerRunning)
    {
        gWiFiWorkerRunning = true;
        gWiFiWorkerThread  = std::thread(WiFiWorkerLoop);
    }
}

} // namespace

void ShutdownSilabsWiFiPosix()
{
    gWiFiShutdown.store(true);
    gWiFiConnectGen.fetch_add(1);
    gWiFiScanGen.fetch_add(1);
    CancelAnyActiveHelper();
    std::vector<std::shared_ptr<ClearProvisionSync>> pendingClears;
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lock(gWiFiWorkerMutex);
        for (const auto & item : gWiFiWorkQueue)
        {
            if (item.clearSync != nullptr)
            {
                pendingClears.push_back(item.clearSync);
            }
        }
        gWiFiWorkQueue.clear();
        gWiFiWorkerCv.notify_all();
        toJoin             = std::move(gWiFiWorkerThread);
        gWiFiWorkerRunning = false;
    }
    for (const auto & sync : pendingClears)
    {
        {
            std::lock_guard<std::mutex> lock(sync->mutex);
            sync->result = CHIP_ERROR_CANCELLED;
            sync->done   = true;
        }
        sync->cv.notify_all();
    }
    if (toJoin.joinable())
    {
        toJoin.join();
    }
}

void SilabsPosixWiFiCancelConnect()
{
    gWiFiConnectGen.fetch_add(1);
    CancelActiveHelper(/* cancelConnect = */ true, /* cancelScan = */ false);
    std::lock_guard<std::mutex> lock(gWiFiWorkerMutex);
    gWiFiWorkQueue.erase(std::remove_if(gWiFiWorkQueue.begin(), gWiFiWorkQueue.end(),
                                        [](const WiFiWorkItem & w) { return w.kind == WiFiWorkKind::kConnect; }),
                         gWiFiWorkQueue.end());
}

void SilabsPosixWiFiCancelScan()
{
    gWiFiScanGen.fetch_add(1);
    CancelActiveHelper(/* cancelConnect = */ false, /* cancelScan = */ true);
    std::lock_guard<std::mutex> lock(gWiFiWorkerMutex);
    gWiFiWorkQueue.erase(std::remove_if(gWiFiWorkQueue.begin(), gWiFiWorkQueue.end(),
                                        [](const WiFiWorkItem & w) { return w.kind == WiFiWorkKind::kScan; }),
                         gWiFiWorkQueue.end());
}

CHIP_ERROR SilabsPosixWiFiClearProvision()
{
    if (gWiFiShutdown.load())
    {
        return CHIP_ERROR_INCORRECT_STATE;
    }
    SilabsPosixWiFiCancelConnect();
    SilabsPosixWiFiCancelScan();
    NotifyWiFiConnectivityLostIfNeeded();

    auto sync = std::make_shared<ClearProvisionSync>();
    {
        std::lock_guard<std::mutex> lock(gWiFiWorkerMutex);
        if (gWiFiShutdown.load())
        {
            return CHIP_ERROR_INCORRECT_STATE;
        }
        EnsureWiFiWorkerStartedLocked();
        WiFiWorkItem item;
        item.kind      = WiFiWorkKind::kClearProvision;
        item.clearSync = sync;
        gWiFiWorkQueue.push_front(std::move(item));
    }
    gWiFiWorkerCv.notify_one();

    bool completed = false;
    CHIP_ERROR res = CHIP_ERROR_TIMEOUT;
    {
        std::unique_lock<std::mutex> lock(sync->mutex);
        completed = sync->cv.wait_for(lock, std::chrono::seconds(8), [&sync]() { return sync->done; });
        if (completed)
        {
            res = sync->result;
        }
    }
    if (!completed)
    {
        sync->cancelled.store(true);
        {
            std::lock_guard<std::mutex> lock(gWiFiWorkerMutex);
            gWiFiWorkQueue.erase(std::remove_if(gWiFiWorkQueue.begin(), gWiFiWorkQueue.end(),
                                                [&sync](const WiFiWorkItem & w) {
                                                    return w.kind == WiFiWorkKind::kClearProvision && w.clearSync == sync;
                                                }),
                                 gWiFiWorkQueue.end());
        }
        ChipLogError(NetworkProvisioning, "[SILABS-WIFI] Timed out waiting for clear provision completion");
        return CHIP_ERROR_TIMEOUT;
    }
    return res;
}

CHIP_ERROR SilabsPosixWiFiScan(ByteSpan ssid, WiFiDriver::ScanCallback * callback)
{
    if (callback == nullptr)
    {
        return CHIP_ERROR_INVALID_ARGUMENT;
    }
    if (gWiFiShutdown.load())
    {
        return CHIP_ERROR_INCORRECT_STATE;
    }

    const uint64_t gen = gWiFiScanGen.fetch_add(1) + 1;
    CancelActiveHelper(/* cancelConnect = */ false, /* cancelScan = */ true);

    WiFiWorkItem item;
    item.kind         = WiFiWorkKind::kScan;
    item.scanCallback = callback;
    item.gen          = gen;
    if (!ssid.empty())
    {
        item.ssid.assign(ssid.data(), ssid.data() + ssid.size());
    }
    {
        std::lock_guard<std::mutex> lock(gWiFiWorkerMutex);
        if (gWiFiShutdown.load() || gen != gWiFiScanGen.load())
        {
            return CHIP_ERROR_INCORRECT_STATE;
        }
        gWiFiWorkQueue.erase(std::remove_if(gWiFiWorkQueue.begin(), gWiFiWorkQueue.end(),
                                            [](const WiFiWorkItem & w) { return w.kind == WiFiWorkKind::kScan; }),
                             gWiFiWorkQueue.end());
        EnsureWiFiWorkerStartedLocked();
        gWiFiWorkQueue.push_back(std::move(item));
    }
    gWiFiWorkerCv.notify_one();
    return CHIP_NO_ERROR;
}

CHIP_ERROR SilabsPosixWiFiConnect(ByteSpan ssid, ByteSpan credentials, WiFiDriver::ConnectCallback * callback)
{
    if (gWiFiShutdown.load())
    {
        return CHIP_ERROR_INCORRECT_STATE;
    }

    ChipLogProgress(NetworkProvisioning, "[SILABS-WIFI] Queuing station connect (ssid_len=%u)", static_cast<unsigned>(ssid.size()));

    if (callback != nullptr)
    {
        SilabsPosixWiFiCancelScan();
    }

    const uint64_t gen = gWiFiConnectGen.fetch_add(1) + 1;
    CancelActiveHelper(/* cancelConnect = */ true, /* cancelScan = */ false);

    WiFiWorkItem item;
    item.kind            = WiFiWorkKind::kConnect;
    item.connectCallback = callback;
    item.gen             = gen;
    if (!ssid.empty())
    {
        item.ssid.assign(ssid.data(), ssid.data() + ssid.size());
    }
    if (!credentials.empty())
    {
        item.credentials.assign(credentials.data(), credentials.data() + credentials.size());
    }

    {
        std::lock_guard<std::mutex> lock(gWiFiWorkerMutex);
        if (gWiFiShutdown.load() || gen != gWiFiConnectGen.load())
        {
            return CHIP_ERROR_INCORRECT_STATE;
        }
        // Drop any superseded queued connect items so the worker proceeds directly
        // to the latest connect request after reaping any active helper.
        gWiFiWorkQueue.erase(std::remove_if(gWiFiWorkQueue.begin(), gWiFiWorkQueue.end(),
                                            [](const WiFiWorkItem & w) { return w.kind == WiFiWorkKind::kConnect; }),
                             gWiFiWorkQueue.end());
        EnsureWiFiWorkerStartedLocked();
        gWiFiWorkQueue.push_back(std::move(item));
    }
    gWiFiWorkerCv.notify_one();
    return CHIP_NO_ERROR;
}

CHIP_ERROR SilabsPosixWiFiCommit()
{
    return CHIP_NO_ERROR;
}

bool SilabsPosixWiFiIsConnected(ByteSpan ssid)
{
    std::lock_guard<std::mutex> lock(gWiFiStateMutex);
    if (!gSilabsWiFiConnected)
    {
        return false;
    }
    if (ssid.empty())
    {
        return true;
    }
    return gConnectedSsid.size() == ssid.size() && std::memcmp(gConnectedSsid.data(), ssid.data(), ssid.size()) == 0;
}

} // namespace NetworkCommissioning
} // namespace DeviceLayer
} // namespace chip

#endif // defined(CHIP_LINUX_USE_SILABS_BLE_WIFI) && CHIP_LINUX_USE_SILABS_BLE_WIFI
