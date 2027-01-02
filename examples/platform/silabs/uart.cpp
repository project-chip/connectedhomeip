/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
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
#include "uart.h"
#include "AppConfig.h"
#ifdef ENABLE_CHIP_SHELL
#include "shell/MatterShell.h" // nogncheck
#endif
#include <cmsis_os2.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/silabs/Logging.h>
#include <sl_cmsis_os2_common.h>

#include <cinttypes>
#include <stddef.h>
#include <string.h>

// GN fix that SLC doesn't need (probably)
#ifndef SLI_SI91X_MCU_INTERFACE
#define SLI_SI91X_MCU_INTERFACE 0
#endif

#define UART_CONSOLE_ERR -1 // Negative value in case of UART Console action failed. Triggers a failure for PW_RPC
#ifdef CHIP_SHELL_MAX_LINE_SIZE
#define MAX_BUFFER_SIZE CHIP_SHELL_MAX_LINE_SIZE
#else
#define MAX_BUFFER_SIZE 256
#endif
#define MAX_DMA_BUFFER_SIZE (MAX_BUFFER_SIZE / 2)

#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
#include "USART.h"
#if defined(SL_SI91X_BOARD_INIT)
#include "rsi_board.h"
#endif // SL_SI91X_BOARD_INIT
#include "rsi_debug.h"
#include "rsi_rom_egpio.h"
extern osMutexId_t si91x_prints_mutex;
#else // For EFR32
#if (_SILICON_LABS_32B_SERIES < 3)
#include "em_core.h"
#include "em_usart.h"
#else
#include "sl_hal_eusart.h"
#endif //_SILICON_LABS_32B_SERIES
#include "uartdrv.h"
#ifdef SL_BOARD_NAME
#include "sl_board_control.h"
#endif
#include "sl_uartdrv_instances.h"
#if defined(SL_WIFI) && SL_WIFI
#include <platform/silabs/wifi/ncp/spi_multiplex.h>
#endif // SL_WIFI
#ifdef SL_CATALOG_UARTDRV_EUSART_PRESENT
#include "sl_uartdrv_eusart_vcom_config.h"
#endif
#ifdef SL_CATALOG_UARTDRV_USART_PRESENT
#include "sl_uartdrv_usart_vcom_config.h"
#endif // SL_CATALOG_UARTDRV_USART_PRESENT

#if defined(SL_CATALOG_POWER_MANAGER_PRESENT)
#include "sl_power_manager.h"
#endif

#ifdef SL_CATALOG_UARTDRV_EUSART_PRESENT
#define HELPER1(x) EUSART##x##_RX_IRQn
#else
#define HELPER1(x) USART##x##_RX_IRQn
#endif

#define HELPER2(x) HELPER1(x)

#ifdef SL_CATALOG_UARTDRV_EUSART_PRESENT
#define HELPER3(x) EUSART##x##_RX_IRQHandler
#else
#define HELPER3(x) USART##x##_RX_IRQHandler
#endif

#define HELPER4(x) HELPER3(x)

// On MG24 boards VCOM runs on the EUSART device
#ifdef SL_CATALOG_UARTDRV_EUSART_PRESENT
#define USART_IRQ HELPER2(SL_UARTDRV_EUSART_VCOM_PERIPHERAL_NO)
#define USART_IRQHandler HELPER4(SL_UARTDRV_EUSART_VCOM_PERIPHERAL_NO)
#define vcom_handle sl_uartdrv_eusart_vcom_handle

#if (_SILICON_LABS_32B_SERIES < 3)
#define EUSART_INT_ENABLE EUSART_IntEnable
#define EUSART_INT_DISABLE EUSART_IntDisable
#define EUSART_INT_CLEAR EUSART_IntClear
#define EUSART_CLEAR_RX(x) (void) x
#define EUSART_GET_PENDING_INT EUSART_IntGet
#define EUSART_ENABLE(eusart) EUSART_Enable(eusart, eusartEnable)
#else
#define EUSART_INT_ENABLE sl_hal_eusart_enable_interrupts
#define EUSART_INT_DISABLE sl_hal_eusart_disable_interrupts
#define EUSART_INT_SET sl_hal_eusart_set_interrupts
#define EUSART_INT_CLEAR sl_hal_eusart_clear_interrupts
#define EUSART_CLEAR_RX sl_hal_eusart_clear_rx
#define EUSART_GET_PENDING_INT sl_hal_eusart_get_pending_interrupts
#define EUSART_ENABLE(eusart)                                                                                                      \
    {                                                                                                                              \
        sl_hal_eusart_enable(eusart);                                                                                              \
        sl_hal_eusart_enable_tx(eusart);                                                                                           \
        sl_hal_eusart_enable_rx(eusart);                                                                                           \
    }
#endif //_SILICON_LABS_32B_SERIES

#else
#define USART_IRQ HELPER2(SL_UARTDRV_USART_VCOM_PERIPHERAL_NO)
#define USART_IRQHandler HELPER4(SL_UARTDRV_USART_VCOM_PERIPHERAL_NO)
#define vcom_handle sl_uartdrv_usart_vcom_handle
#endif // SL_CATALOG_UARTDRV_EUSART_PRESENT

namespace {
// In order to reduce the probability of data loss during the dmaFull callback handler we use
// two duplicate receive buffers so we can always have one "active" receive queue.
uint8_t sRxDmaBuffer[MAX_DMA_BUFFER_SIZE]  = { 0 };
uint8_t sRxDmaBuffer2[MAX_DMA_BUFFER_SIZE] = { 0 };
uint16_t lastCount                         = 0; // Nb of bytes already processed from the active dmaBuffer
} // namespace

#endif // SLI_SI91X_MCU_INTERFACE

typedef struct
{
    // The data buffer
    uint8_t * pBuffer;
    // The offset of the first item written to the list.
    volatile uint16_t Head;
    // The offset of the next item to be written to the list.
    volatile uint16_t Tail;
    // Maxium size of data that can be hold in buffer before overwriting
    uint16_t MaxSize;
} Fifo_t;

#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
#define UART_MAX_QUEUE_SIZE 125
#else
static constexpr uint32_t kUartTxCompleteFlag = 1;
#if CHIP_DETAIL_LOGGING
#define UART_MAX_QUEUE_SIZE 60
#else
#define UART_MAX_QUEUE_SIZE 25
#endif
#endif

#ifndef SL_MATTER_UART_TX_BUF_SIZE
#define SL_MATTER_UART_TX_BUF_SIZE 100 // Just large enough for a QR code
#endif

// Stack-allocated TX buffer for force-transmit logs (avoids the full queued size).
constexpr size_t kUartTxImmediateSize = 100;

static_assert(SL_MATTER_UART_TX_BUF_SIZE >= kUartTxImmediateSize, "UART TX buffer must hold at least a QR code");

#define SILABS_TRUNCATED_TERMINATOR "....."

static osThreadId_t sUartTaskHandle;
#if defined(SILABS_LOG_ENABLED) && SILABS_LOG_ENABLED
// formatAndSendLog keeps a ~BUF-sized scratch buffer on the UART task stack.
constexpr uint32_t kUartTaskSize = 768 + SL_MATTER_UART_TX_BUF_SIZE;
#else
constexpr uint32_t kUartTaskSize              = 768;
#endif
static uint8_t uartStack[kUartTaskSize];
static osThread_t sUartTaskControlBlock;
constexpr osThreadAttr_t kUartTaskAttr = {
    .name       = "UART",
    .attr_bits  = osThreadDetached,
    .cb_mem     = &sUartTaskControlBlock,
    .cb_size    = osThreadCbSize,
    .stack_mem  = uartStack,
    .stack_size = kUartTaskSize,
#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
    .priority = osPriorityBelowNormal, // for SOC, must be below Matter Task priority
#else
                 .priority = osPriorityRealtime6, // Must be above Matter Task priority
#endif                               // SLI_SI91X_MCU_INTERFACE
};                                   // Must be above Matter Task priority
static uint32_t sMissedLogCount = 0; // Count of logs that were not sent to the UART due to queue full

namespace SilabsCoreLogs = chip::Logging::Platform;

template <size_t N>
struct UartTx
{
    uint8_t data[N];
    uint64_t timestamp = 0;
    size_t length      = 0;
    uint8_t category   = 0;
    bool isLog         = false;
};

using UartTxQueued    = UartTx<SL_MATTER_UART_TX_BUF_SIZE>;
using UartTxImmediate = UartTx<kUartTxImmediateSize>;

static struct UartTxPool
{
    UartTxQueued items[UART_MAX_QUEUE_SIZE];
    UartTxQueued * freeList[UART_MAX_QUEUE_SIZE];
    size_t freeCount    = 0;
    osSemaphoreId_t sem = nullptr;
    osSemaphore_t semCb = {};
} sUartTxPool;

static void initWorkPool()
{
    sUartTxPool.freeCount = UART_MAX_QUEUE_SIZE;
    for (size_t i = 0; i < UART_MAX_QUEUE_SIZE; i++)
    {
        sUartTxPool.freeList[i] = &sUartTxPool.items[i];
    }

    const osSemaphoreAttr_t semAttr = {
        .name      = "UartTxPool",
        .attr_bits = 0,
        .cb_mem    = &sUartTxPool.semCb,
        .cb_size   = osSemaphoreCbSize,
    };
    sUartTxPool.sem = osSemaphoreNew(UART_MAX_QUEUE_SIZE, UART_MAX_QUEUE_SIZE, &semAttr);
    VerifyOrDie(sUartTxPool.sem != nullptr);
}

static UartTxQueued * getworkBuffer(uint32_t timeout)
{
    if (osSemaphoreAcquire(sUartTxPool.sem, timeout) != osOK)
    {
        return nullptr;
    }

    taskENTER_CRITICAL();
    VerifyOrDie(sUartTxPool.freeCount > 0);
    UartTxQueued * item = sUartTxPool.freeList[--sUartTxPool.freeCount];
    taskEXIT_CRITICAL();

    // Avoid zeroing the buffer, since it's about to get overwritten anyway.
    item->timestamp = 0;
    item->length    = 0;
    item->category  = 0;
    item->isLog     = false;

    return item;
}

static void releaseworkBuffer(UartTxQueued * item)
{
    VerifyOrDie(item != nullptr);

    taskENTER_CRITICAL();
    VerifyOrDie(sUartTxPool.freeCount < UART_MAX_QUEUE_SIZE);
    sUartTxPool.freeList[sUartTxPool.freeCount++] = item;
    taskEXIT_CRITICAL();

    osSemaphoreRelease(sUartTxPool.sem);
}

static osMessageQueueId_t sUartTxQueue;
static osMessageQueue_t sUartTxQueueStruct;
uint8_t sUartTxQueueBuffer[UART_MAX_QUEUE_SIZE * sizeof(UartTxQueued *)];
constexpr osMessageQueueAttr_t kUartTxQueueAttr = { .cb_mem  = &sUartTxQueueStruct,
                                                    .cb_size = osMessageQueueCbSize,
                                                    .mq_mem  = sUartTxQueueBuffer,
                                                    .mq_size = sizeof(sUartTxQueueBuffer) };

// Rx buffer for the receive Fifo
static uint8_t sRxFifoBuffer[MAX_BUFFER_SIZE];
static Fifo_t sReceiveFifo;

// Force transmit logs by default during the Init sequence
static bool sSendLogImmediately = true;

void sendLogImmediately(bool force)
{
    taskENTER_CRITICAL();
    sSendLogImmediately = force;
    taskEXIT_CRITICAL();
}

template <size_t N>
static int16_t formatAndSendLog(UartTx<N> & logStruct, bool forceTransmit);

#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE == 0
static void UART_rx_callback(UARTDRV_Handle_t handle, Ecode_t transferStatus, uint8_t * data, UARTDRV_Count_t transferCount);
#endif // SLI_SI91X_MCU_INTERFACE == 0
static void uartSendBytes(uint8_t * data, size_t length);

#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
template <size_t N>
static void ensureNullTermination(UartTx<N> & bufferStruct)
{
    if (bufferStruct.length > 0 && bufferStruct.length < N && bufferStruct.data[bufferStruct.length - 1] != '\0')
    {
        bufferStruct.data[bufferStruct.length] = '\0';
    }
    else
    {
        uint16_t nullPos           = (bufferStruct.length == 0) ? 0 : N - 1;
        bufferStruct.data[nullPos] = '\0';
    }
}
#endif

static bool InitFifo(Fifo_t * fifo, uint8_t * pDataBuffer, uint16_t bufferSize)
{
    if (fifo == NULL || pDataBuffer == NULL)
    {
        return false;
    }

    fifo->pBuffer = pDataBuffer;
    fifo->MaxSize = bufferSize;
    fifo->Tail = fifo->Head = 0;

    return true;
}

/*
 *   @brief Get the amount of unprocessed bytes in the fifo buffer
 *   @param Ptr to the fifo
 *   @return Nb of "unread" bytes available in the fifo
 */
static uint16_t AvailableDataCount(Fifo_t * fifo)
{
    uint16_t size = 0;

    // if equal there is no data return 0 directly
    if (fifo->Tail != fifo->Head)
    {
        // determine if a wrap around occurred to get the right data size avalaible.
        size = (fifo->Tail < fifo->Head) ? (fifo->MaxSize - fifo->Head + fifo->Tail) : (fifo->Tail - fifo->Head);
    }

    return size;
}

/*
 *   @brief Get the available space in the fifo buffer to insert new data
 *   @param Ptr to the fifo
 *   @return Nb of free bytes left in te buffer
 */
static uint16_t RemainingSpace(Fifo_t * fifo)
{
    return fifo->MaxSize - AvailableDataCount(fifo);
}

/*
 *   @brief Write data in the fifo as a circular buffer
 *   @param Ptr to the fifo, ptr of the data to write, nb of bytes to write
 */
static void WriteToFifo(Fifo_t * fifo, uint8_t * pDataToWrite, uint16_t SizeToWrite)
{
    VerifyOrDie(fifo != nullptr);
    VerifyOrDie(pDataToWrite != nullptr);
    VerifyOrDie(SizeToWrite <= fifo->MaxSize);

    // Overwrite is not allowed
    if (RemainingSpace(fifo) >= SizeToWrite)
    {
        uint16_t nBytesBeforWrap = (fifo->MaxSize - fifo->Tail);
        if (SizeToWrite > nBytesBeforWrap)
        {
            // The number of bytes to write is bigger than the remaining bytes
            // in the buffer, we have to wrap around
            memcpy(fifo->pBuffer + fifo->Tail, pDataToWrite, nBytesBeforWrap);
            memcpy(fifo->pBuffer, pDataToWrite + nBytesBeforWrap, SizeToWrite - nBytesBeforWrap);
        }
        else
        {
            memcpy(fifo->pBuffer + fifo->Tail, pDataToWrite, SizeToWrite);
        }

        fifo->Tail = (fifo->Tail + SizeToWrite) % fifo->MaxSize; // increment tail with wraparound
    }
}

/*
 *   @brief Write data in the fifo as a circular buffer
 *   @param Ptr to the fifo, ptr to contain the data to process, nb of bytes to pull from the fifo
 *   @return Nb of bytes that were retrieved.
 */
static uint16_t RetrieveFromFifo(Fifo_t * fifo, uint8_t * pData, uint16_t SizeToRead)
{
    VerifyOrDie(fifo != nullptr);
    VerifyOrDie(pData != nullptr);
    VerifyOrDie(SizeToRead <= fifo->MaxSize);

    uint16_t ReadSize        = std::min(SizeToRead, AvailableDataCount(fifo));
    uint16_t nBytesBeforWrap = (fifo->MaxSize - fifo->Head);

    if (ReadSize > nBytesBeforWrap)
    {
        memcpy(pData, fifo->pBuffer + fifo->Head, nBytesBeforWrap);
        memcpy(pData + nBytesBeforWrap, fifo->pBuffer, ReadSize - nBytesBeforWrap);
    }
    else
    {
        memcpy(pData, (fifo->pBuffer + fifo->Head), ReadSize);
    }

    fifo->Head = (fifo->Head + ReadSize) % fifo->MaxSize; // increment tail with wraparound

    return ReadSize;
}

/*
 *   @brief Init the the UART for serial communication, Start DMA reception
 *          and init Fifo to handle the received data from this uart
 *
 *   @Note This UART is used for pigweed rpc
 */
void uartConsoleInit(void)
{
    if (sUartTaskHandle != NULL)
    {
        // Init was already done
        return;
    }

    initWorkPool();
    sUartTxQueue    = osMessageQueueNew(UART_MAX_QUEUE_SIZE, sizeof(UartTxQueued *), &kUartTxQueueAttr);
    sUartTaskHandle = osThreadNew(uartMainLoop, nullptr, &kUartTaskAttr);

    // Init a fifo for the data received on the uart
    InitFifo(&sReceiveFifo, sRxFifoBuffer, MAX_BUFFER_SIZE);

    VerifyOrDie(sUartTaskHandle != nullptr);
    VerifyOrDie(sUartTxQueue != nullptr);

#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE == 0
#ifdef SL_BOARD_NAME
    sl_board_enable_vcom();
#endif

    // Activate 2 dma queues to always have one active
    UARTDRV_Receive(vcom_handle, sRxDmaBuffer, MAX_DMA_BUFFER_SIZE, UART_rx_callback);
    UARTDRV_Receive(vcom_handle, sRxDmaBuffer2, MAX_DMA_BUFFER_SIZE, UART_rx_callback);

    // Enable USART0/EUSART0 interrupt to wake OT task when data arrives
    NVIC_ClearPendingIRQ(USART_IRQ);
    NVIC_EnableIRQ(USART_IRQ);

#ifdef SL_CATALOG_UARTDRV_EUSART_PRESENT
    // Clear previous RX interrupts
    EUSART_INT_CLEAR(SL_UARTDRV_EUSART_VCOM_PERIPHERAL, (EUSART_IF_RXFL | EUSART_IF_RXOF));
    EUSART_CLEAR_RX(SL_UARTDRV_EUSART_VCOM_PERIPHERAL);

    // Enable RX interrupts
    EUSART_INT_ENABLE(SL_UARTDRV_EUSART_VCOM_PERIPHERAL, EUSART_IF_RXFL);

    // Enable EUSART
    EUSART_ENABLE(SL_UARTDRV_EUSART_VCOM_PERIPHERAL);
#else
    USART_IntEnable(SL_UARTDRV_USART_VCOM_PERIPHERAL, USART_IF_RXDATAV);
#endif // SL_CATALOG_UARTDRV_EUSART_PRESENT
#endif // SLI_SI91X_MCU_INTERFACE == 0
}

#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
void cache_uart_rx_data(char character)
{
    if (RemainingSpace(&sReceiveFifo) >= 1)
    {
        WriteToFifo(&sReceiveFifo, (uint8_t *) &character, 1);
    }
#ifdef ENABLE_CHIP_SHELL
    chip::NotifyShellProcess();
#endif // ENABLE_CHIP_SHELL
}
#endif // SLI_SI91X_MCU_INTERFACE

#if !defined(SLI_SI91X_MCU_INTERFACE) || !SLI_SI91X_MCU_INTERFACE
// For EFR32
void USART_IRQHandler(void)
{
#ifdef ENABLE_CHIP_SHELL
    chip::NotifyShellProcess();
#elif !defined(PW_RPC_ENABLED) && CHIP_DEVICE_CONFIG_THREAD_ENABLE_CLI
    otSysEventSignalPending();
#endif
#ifdef SL_CATALOG_UARTDRV_EUSART_PRESENT
    // disable RXFL IRQ until data read by uartConsoleRead
    EUSART_INT_DISABLE(SL_UARTDRV_EUSART_VCOM_PERIPHERAL, EUSART_IF_RXFL);
    EUSART_INT_CLEAR(SL_UARTDRV_EUSART_VCOM_PERIPHERAL, EUSART_IF_RXFL);

    if (EUSART_GET_PENDING_INT(SL_UARTDRV_EUSART_VCOM_PERIPHERAL) & EUSART_IF_RXOF)
    {
        EUSART_CLEAR_RX(SL_UARTDRV_EUSART_VCOM_PERIPHERAL);
    }
#endif
}

/**
 * @brief Transmit complete callback
 *
 * @param handle
 * @param transferStatus
 * @param data
 * @param transferCount
 */
void UART_tx_callback(struct UARTDRV_HandleData * handle, Ecode_t transferStatus, uint8_t * data, UARTDRV_Count_t transferCount)
{
    // This function may be called from Interrupt Service Routines.
    osThreadFlagsSet(sUartTaskHandle, kUartTxCompleteFlag);
}

/*
 *   @brief Callback triggered when a UARTDRV DMA buffer is full
 */
static void UART_rx_callback(UARTDRV_Handle_t handle, Ecode_t transferStatus, uint8_t * data, UARTDRV_Count_t transferCount)
{
    (void) transferStatus;

    uint8_t writeSize = (transferCount - lastCount);
    if (RemainingSpace(&sReceiveFifo) >= writeSize)
    {
        WriteToFifo(&sReceiveFifo, data + lastCount, writeSize);
        lastCount = 0;
    }

    UARTDRV_Receive(vcom_handle, data, transferCount, UART_rx_callback);

#ifdef ENABLE_CHIP_SHELL
    chip::NotifyShellProcess();
#elif !defined(PW_RPC_ENABLED) && CHIP_DEVICE_CONFIG_THREAD_ENABLE_CLI
    otSysEventSignalPending();
#endif
}
#endif // SLI_SI91X_MCU_INTERFACE == 0

/**
 * @brief Read the data available from the console Uart
 *
 * @param Buf Buffer that contains the data to write
 * @param BufLength number bytes to write
 * @return int16_t Amount of bytes written or ERROR (-1)
 */
int16_t uartConsoleWrite(const char * Buf, size_t BufLength)
{
    if (Buf == NULL || BufLength < 1 || BufLength > SL_MATTER_UART_TX_BUF_SIZE)
    {
        return UART_CONSOLE_ERR;
    }

    if (NULL == sUartTxQueue)
    {
        // This is to prevent the first prompt from OTCLI to be rejected and to break the OTCli output
        uartConsoleInit();
    }

#ifdef PW_RPC_ENABLED
    // Pigweed Logger is already thread safe.
    UARTDRV_ForceTransmit(vcom_handle, (uint8_t *) Buf, BufLength);
    return BufLength;
#else

    UartTxQueued * workBuffer = getworkBuffer(osWaitForever);
    if (workBuffer == nullptr)
    {
        return UART_CONSOLE_ERR;
    }

    memcpy(workBuffer->data, Buf, BufLength);
    workBuffer->length = BufLength;

    // this is usually a command response. Wait on queue if full.
    if (osMessageQueuePut(sUartTxQueue, &workBuffer, osPriorityNormal, osWaitForever) == osOK)
    {
        return BufLength;
    }

    releaseworkBuffer(workBuffer);
    return UART_CONSOLE_ERR;
#endif // PW_RPC_ENABLED
}

/**
 * @brief Write Logs to the Uart. Appends a return character
 *
 * @param log pointer to the logs
 * @param length number of bytes to write
 * @return int16_t Amount of bytes written or ERROR (-1)
 */
int16_t uartLogWrite(const char * log, size_t length, uint8_t category, uint64_t timestamp)
{
    if (log == NULL || length < 2)
    {
        return UART_CONSOLE_ERR;
    }

    if (sSendLogImmediately)
    {
        bool truncated = false;
        if (length > kUartTxImmediateSize)
        {
            length    = kUartTxImmediateSize - sizeof(SILABS_TRUNCATED_TERMINATOR); // Reserve space for ...
            truncated = true;
        }

        UartTxImmediate workBuffer;
        memcpy(workBuffer.data, log, length);
        if (truncated)
        {
            memcpy(workBuffer.data + length, SILABS_TRUNCATED_TERMINATOR, sizeof(SILABS_TRUNCATED_TERMINATOR));
            length += sizeof(SILABS_TRUNCATED_TERMINATOR);
        }
        workBuffer.length    = length;
        workBuffer.isLog     = true;
        workBuffer.category  = category;
        workBuffer.timestamp = timestamp;
        return formatAndSendLog(workBuffer, true);
    }

    bool truncated = false;
    if (length > SL_MATTER_UART_TX_BUF_SIZE)
    {
        length    = SL_MATTER_UART_TX_BUF_SIZE - sizeof(SILABS_TRUNCATED_TERMINATOR); // Reserve space for ...
        truncated = true;
    }

    UartTxQueued * workBuffer = getworkBuffer(0);
    if (workBuffer == nullptr)
    {
        sMissedLogCount++;
        return UART_CONSOLE_ERR;
    }

    memcpy(workBuffer->data, log, length);
    if (truncated)
    {
        memcpy(workBuffer->data + length, SILABS_TRUNCATED_TERMINATOR, sizeof(SILABS_TRUNCATED_TERMINATOR));
        length += sizeof(SILABS_TRUNCATED_TERMINATOR);
    }
    workBuffer->length    = length;
    workBuffer->isLog     = true;
    workBuffer->category  = category;
    workBuffer->timestamp = timestamp;

    // Don't wait when queue is full. Drop the log and return UART_CONSOLE_ERR
    if (osMessageQueuePut(sUartTxQueue, &workBuffer, osPriorityNormal, 0) == osOK)
    {
        return static_cast<int16_t>(length);
    }

    releaseworkBuffer(workBuffer);
    sMissedLogCount++;
    return UART_CONSOLE_ERR;
}

/**
 *   @brief Read the data available from the console Uart
 *   @param Buffer for the data to be read, number bytes to read.
 *   @return Amount of bytes that was read from the rx fifo or ERROR (-1)
 */
int16_t uartConsoleRead(char * Buf, uint16_t NbBytesToRead)
{
#ifdef SL_CATALOG_UARTDRV_EUSART_PRESENT
    EUSART_INT_ENABLE(SL_UARTDRV_EUSART_VCOM_PERIPHERAL, EUSART_IF_RXFL);
#endif

    if (Buf == NULL || NbBytesToRead < 1)
    {
        return UART_CONSOLE_ERR;
    }
#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE == 0
    uint8_t * data;
    if (NbBytesToRead > AvailableDataCount(&sReceiveFifo))
    {
        UARTDRV_Count_t count, remaining;
        // Not enough data available in the fifo for the read size request
        // If there is data available in dma buffer, get it now.
        CORE_ATOMIC_SECTION(UARTDRV_GetReceiveStatus(vcom_handle, &data, &count, &remaining); if (count > lastCount) {
            WriteToFifo(&sReceiveFifo, data + lastCount, count - lastCount);
            lastCount = count;
        })
    }
#endif // SLI_SI91X_MCU_INTERFACE == 0

    return (int16_t) RetrieveFromFifo(&sReceiveFifo, (uint8_t *) Buf, NbBytesToRead);
}

template <size_t N>
static int16_t formatAndSendLog(UartTx<N> & logStruct, bool forceTransmit)
{
#if defined(SILABS_LOG_ENABLED) && SILABS_LOG_ENABLED
    uint8_t timeStampString[SilabsCoreLogs::kTimeStampStringSize];
    // Sized to the caller's UartTx payload so immediate TX keeps a smaller stack frame.
    uint8_t logWorkBuffer[kHeaderSize + SilabsCoreLogs::kTimeStampStringSize + SilabsCoreLogs::kMaxCategoryStrLen + N +
                          kEndOfLineSize + kFooterSize]; // Header + Timestamp + Category + Data + \r\n + Footer
    SilabsCoreLogs::FormatTimestamp(reinterpret_cast<char *>(timeStampString), sizeof(timeStampString), logStruct.timestamp);
    int32_t len = snprintf(reinterpret_cast<char *>(logWorkBuffer), sizeof(logWorkBuffer), "%c%s%s%.*s\r\n%c", kLogHeader,
                           timeStampString, SilabsCoreLogs::GetCategoryString(SilabsCoreLogs::LogCategory(logStruct.category)),
                           static_cast<int>(logStruct.length), logStruct.data, kLogFooter);
    if (len > 0)
    {
        if (forceTransmit)
        {
#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
            Board_UARTPutSTR(logWorkBuffer);
#else
            UARTDRV_ForceTransmit(vcom_handle, logWorkBuffer, static_cast<uint16_t>(len));
#endif
        }
        else
        {
            uartSendBytes(logWorkBuffer, static_cast<size_t>(len));
        }
    }
    return static_cast<int16_t>(len);
#else
    return 0;
#endif // SILABS_LOG_ENABLED
}

void uartMainLoop(void * args)
{
    UartTxQueued * workBuffer = nullptr;
    while (1)
    {
        osStatus_t eventReceived = osMessageQueueGet(sUartTxQueue, &workBuffer, nullptr, osWaitForever);
        while (eventReceived == osOK)
        {
            VerifyOrDie(workBuffer != nullptr);
            if (workBuffer->isLog)
            {
#if defined(SILABS_LOG_ENABLED) && SILABS_LOG_ENABLED
                formatAndSendLog(*workBuffer, false);
#endif // SILABS_LOG_ENABLED
            }
            else
            {
                uartSendBytes(workBuffer->data, workBuffer->length);
            }
            if (sMissedLogCount)
            {
                // If there are missed logs, log the count
                workBuffer->length = static_cast<size_t>(
                    sprintf(reinterpret_cast<char *>(workBuffer->data), "\r\nMissed Logs: %" PRIu32 "\r\n", sMissedLogCount));
                sMissedLogCount = 0; // Reset the count after logging
                uartSendBytes(workBuffer->data, workBuffer->length);
            }
            releaseworkBuffer(workBuffer);
            workBuffer    = nullptr;
            eventReceived = osMessageQueueGet(sUartTxQueue, &workBuffer, nullptr, 0);
        }
    }
}

/**
 * @brief Send Bytes to UART. This blocks the UART task.
 *
 * @param data pointer to the data to send
 * @param length number of bytes to send
 */
void uartSendBytes(uint8_t * data, size_t length)
{
    if (data == nullptr || length == 0)
    {
        return;
    }
#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
    // Not optimal, waiting for a more efficient way to send logs over UART on SI91x
    //
    // Board_UARTPutSTR(data) does the exact same thing and is not compatible with
    // the Silabs Matter console.
    osMutexAcquire(si91x_prints_mutex, osWaitForever);
    for (size_t i = 0; i < length; i++)
    {
        Board_UARTPutChar(data[i]);
    }
    osMutexRelease(si91x_prints_mutex);
#else
#if defined(SL_CATALOG_POWER_MANAGER_PRESENT)
    sl_power_manager_add_em_requirement(SL_POWER_MANAGER_EM1);
#endif // SL_CATALOG_POWER_MANAGER_PRESENT

    // Non Blocking Transmit
    UARTDRV_Transmit(vcom_handle, data, length, UART_tx_callback);
    osThreadFlagsWait(kUartTxCompleteFlag, osFlagsWaitAny, osWaitForever);

#if defined(SL_CATALOG_POWER_MANAGER_PRESENT)
    sl_power_manager_remove_em_requirement(SL_POWER_MANAGER_EM1);
#endif // SL_CATALOG_POWER_MANAGER_PRESENT
#endif // SLI_SI91X_MCU_INTERFACE
}

/**
 * @brief Flush the UART TX queue in a blocking manner.
 *   UART logs are non blocking, so we need to flush the queue here otherwise the logs will not get logged in case of a hard
 *   fault as they rely on the UART task to send the logs.
 */
void uartFlushTxQueue(void)
{
    UartTxQueued * workBuffer = nullptr;

    while (osMessageQueueGet(sUartTxQueue, &workBuffer, nullptr, 0) == osOK)
    {
        VerifyOrDie(workBuffer != nullptr);
#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
        ensureNullTermination(*workBuffer);
        Board_UARTPutSTR(workBuffer->data);
#else
        UARTDRV_ForceTransmit(vcom_handle, workBuffer->data, workBuffer->length);
#endif
        releaseworkBuffer(workBuffer);
        workBuffer = nullptr;
    }
}

#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
/**
 * @brief Blocking UART transmit using direct register polling.
 *
 * This function bypasses the interrupt-driven UART driver and writes directly
 * to the UART registers. It is intended ONLY for use in crash/failure scenarios
 * (e.g., chipDie) where interrupts may be disabled or the system is in an
 * undefined state.
 *
 * @param data   Pointer to data buffer to transmit
 * @param length Number of bytes to transmit
 */
static void uartBlockingTransmit(const char * data, size_t length)
{
    VerifyOrReturn(data != nullptr && length > 0);

    // Matter always uses ULP_UART for debug output on SiWx917
    USART0_Type * uart = ULP_UART;
    VerifyOrReturn(uart != nullptr);

    for (size_t i = 0; i < length; i++)
    {
        // Wait for Transmit Holding Register to be empty (LSR bit 5)
        while (!(uart->LSR_b.THRE))
        {
            // Busy wait - no timeout since we're in a crash state anyway
        }
        // Write byte to Transmit Holding Register
        uart->THR = data[i];
    }

    // Wait for transmitter to fully complete (LSR bit 6 - TEMT)
    while (!(uart->LSR_b.TEMT))
    {
        // Busy wait for last byte to finish transmitting
    }
}
#endif // SLI_SI91X_MCU_INTERFACE

void uartForceTransmit(const char * data, size_t length)
{
    VerifyOrReturn(data != nullptr && length > 0);

#if defined(SLI_SI91X_MCU_INTERFACE) && SLI_SI91X_MCU_INTERFACE
    uartBlockingTransmit(data, length);
#else
    UARTDRV_ForceTransmit(vcom_handle, reinterpret_cast<uint8_t *>(const_cast<char *>(data)), length);
#endif
}
