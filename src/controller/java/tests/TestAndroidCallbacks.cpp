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

#include <cstdarg>
#include <cstdint>
#include <jni.h>

#include <pw_unit_test/framework.h>

#include <app/InteractionModelEngine.h>
#include <app/tests/AppTestContext.h>
#include <controller/java/AndroidCallbacks.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPJNIError.h>
#include <lib/support/JniReferences.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>

namespace {

using namespace chip;
using namespace chip::Controller;

struct FakeJniState
{
    JNINativeInterface_ envFunctions{};
    JNIEnv env{};
    JNIInvokeInterface_ vmFunctions{};
    JavaVM vm{};

    bool exceptionPending    = false;
    bool throwOnVoidMethod   = false;
    bool throwOnObjectMethod = false;
    bool checkJniViolation   = false;
    int describeCount        = 0;
    int clearCount           = 0;

    static FakeJniState & Instance()
    {
        static FakeJniState state;
        return state;
    }

    void ResetCounters()
    {
        exceptionPending    = false;
        throwOnVoidMethod   = false;
        throwOnObjectMethod = false;
        checkJniViolation   = false;
        describeCount       = 0;
        clearCount          = 0;
    }

    static jint JNICALL GetEnv(JavaVM *, void ** penv, jint)
    {
        *penv = &Instance().env;
        return JNI_OK;
    }

    static jint JNICALL PushLocalFrame(JNIEnv *, jint) { return 0; }

    static jobject JNICALL PopLocalFrame(JNIEnv *, jobject result) { return result; }

    static jclass JNICALL FindClass(JNIEnv *, const char *)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return nullptr;
        }
        return reinterpret_cast<jclass>(0x101);
    }

    static jclass JNICALL GetObjectClass(JNIEnv *, jobject)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return nullptr;
        }
        return reinterpret_cast<jclass>(0x102);
    }

    static jmethodID JNICALL GetMethodID(JNIEnv *, jclass, const char *, const char *)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return nullptr;
        }
        return reinterpret_cast<jmethodID>(0x201);
    }

    static jobject JNICALL NewGlobalRef(JNIEnv *, jobject obj) { return obj; }

    static void JNICALL DeleteGlobalRef(JNIEnv *, jobject) {}

    static void JNICALL DeleteLocalRef(JNIEnv *, jobject) {}

    static jstring JNICALL NewStringUTF(JNIEnv *, const char *)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return nullptr;
        }
        return reinterpret_cast<jstring>(0x301);
    }

    static jbyteArray JNICALL NewByteArray(JNIEnv *, jsize)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return nullptr;
        }
        return reinterpret_cast<jbyteArray>(0x302);
    }

    static void JNICALL SetByteArrayRegion(JNIEnv *, jbyteArray, jsize, jsize, const jbyte *)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
        }
    }

    static jobject JNICALL NewObjectV(JNIEnv *, jclass, jmethodID, va_list)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return nullptr;
        }
        return reinterpret_cast<jobject>(0x303);
    }

    static jobject JNICALL CallObjectMethodV(JNIEnv *, jobject, jmethodID, va_list)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return nullptr;
        }
        if (s.throwOnObjectMethod)
        {
            s.exceptionPending = true;
            return nullptr;
        }
        return reinterpret_cast<jobject>(0x304);
    }

    static void JNICALL CallVoidMethodV(JNIEnv *, jobject, jmethodID, va_list)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return;
        }
        if (s.throwOnVoidMethod)
        {
            s.exceptionPending = true;
        }
    }

    static jboolean JNICALL ExceptionCheck(JNIEnv *) { return Instance().exceptionPending ? JNI_TRUE : JNI_FALSE; }

    // Android ART's ExceptionDescribe logs the exception without clearing it.
    static void JNICALL ExceptionDescribe(JNIEnv *) { Instance().describeCount++; }

    static void JNICALL ExceptionClear(JNIEnv *)
    {
        auto & s = Instance();
        s.clearCount++;
        s.exceptionPending = false;
    }

    void InitOnce()
    {
        static bool initialized = false;
        if (initialized)
        {
            return;
        }
        initialized = true;

        envFunctions.PushLocalFrame     = &PushLocalFrame;
        envFunctions.PopLocalFrame      = &PopLocalFrame;
        envFunctions.FindClass          = &FindClass;
        envFunctions.GetObjectClass     = &GetObjectClass;
        envFunctions.GetMethodID        = &GetMethodID;
        envFunctions.NewGlobalRef       = &NewGlobalRef;
        envFunctions.DeleteGlobalRef    = &DeleteGlobalRef;
        envFunctions.DeleteLocalRef     = &DeleteLocalRef;
        envFunctions.NewStringUTF       = &NewStringUTF;
        envFunctions.NewByteArray       = &NewByteArray;
        envFunctions.SetByteArrayRegion = &SetByteArrayRegion;
        envFunctions.NewObjectV         = &NewObjectV;
        envFunctions.CallObjectMethodV  = &CallObjectMethodV;
        envFunctions.CallVoidMethodV    = &CallVoidMethodV;
        envFunctions.ExceptionCheck     = &ExceptionCheck;
        envFunctions.ExceptionDescribe  = &ExceptionDescribe;
        envFunctions.ExceptionClear     = &ExceptionClear;
        env.functions                   = &envFunctions;

        vmFunctions.GetEnv = &GetEnv;
        vm.functions       = &vmFunctions;

        JniReferences::GetInstance().SetJavaVm(&vm, "TestClass");
    }
};

constexpr const char * kNodeStateSig = "()Lchip/devicecontroller/model/NodeState;";

void AssertExceptionClearedAndNextJniCallSucceeds(FakeJniState & state)
{
    EXPECT_EQ(state.describeCount, 1);
    EXPECT_FALSE(state.exceptionPending);
    EXPECT_FALSE(state.checkJniViolation);

    // Mirrors the #29997 crash sequence where a subsequent NewByteArray runs on the same thread.
    const uint8_t payload[2] = { 0xAA, 0xBB };
    jbyteArray outArray      = nullptr;
    EXPECT_SUCCESS(JniReferences::GetInstance().N2J_ByteArray(&state.env, payload, 2, outArray));
    EXPECT_FALSE(state.checkJniViolation);
}

class TestAndroidCallbacks : public chip::Testing::AppContext
{
public:
    static void SetUpTestSuite()
    {
        AppContext::SetUpTestSuite();
        FakeJniState::Instance().InitOnce();
    }

    void SetUp() override
    {
        AppContext::SetUp();
        FakeJniState::Instance().ResetCounters();
    }
};

TEST_F(TestAndroidCallbacks, ReportCallbackOnDoneClearsPendingException)
{
    auto & state = FakeJniState::Instance();
    chip::DeviceLayer::StackLock lock;

    ReportCallback cb(reinterpret_cast<jobject>(0x501), nullptr, nullptr, kNodeStateSig);
    state.ResetCounters();
    state.throwOnVoidMethod = true;

    cb.OnDone(nullptr);

    AssertExceptionClearedAndNextJniCallSucceeds(state);
}

TEST_F(TestAndroidCallbacks, ReportCallbackBeginEndErrorSubClearsPendingException)
{
    auto & state = FakeJniState::Instance();
    chip::DeviceLayer::StackLock lock;

    ReportCallback cb(reinterpret_cast<jobject>(0x502), reinterpret_cast<jobject>(0x503), nullptr, kNodeStateSig);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnReportBegin();
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnReportEnd();
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnSubscriptionEstablished(7);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.ReportError(nullptr, nullptr, CHIP_ERROR_TIMEOUT);
    AssertExceptionClearedAndNextJniCallSucceeds(state);
}

TEST_F(TestAndroidCallbacks, ReportCallbackOnResubscriptionNeededClearsPendingException)
{
    auto & state = FakeJniState::Instance();
    chip::DeviceLayer::StackLock lock;

    ReportCallback cb(reinterpret_cast<jobject>(0x50A), nullptr, reinterpret_cast<jobject>(0x50B), kNodeStateSig);
    app::ReadClient readClient(app::InteractionModelEngine::GetInstance(), &GetExchangeManager(), cb,
                               app::ReadClient::InteractionType::Subscribe);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    CHIP_ERROR err          = cb.OnResubscriptionNeeded(&readClient, CHIP_ERROR_TIMEOUT);

    EXPECT_EQ(err, CHIP_JNI_ERROR_EXCEPTION_THROWN);
    AssertExceptionClearedAndNextJniCallSucceeds(state);
}

TEST_F(TestAndroidCallbacks, ReportCallbackAttributeAndEventStatusClearsPendingException)
{
    auto & state = FakeJniState::Instance();
    chip::DeviceLayer::StackLock lock;

    ReportCallback cb(reinterpret_cast<jobject>(0x504), nullptr, nullptr, kNodeStateSig);

    app::ConcreteDataAttributePath attrPath(1, 0x0006, 0x0000);
    app::StatusIB failureStatus(Protocols::InteractionModel::Status::Failure);

    // Throwing from getNodeState() inside GetNodeStateObj().
    state.ResetCounters();
    state.throwOnObjectMethod = true;
    cb.OnAttributeData(attrPath, nullptr, failureStatus);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    // Throwing from addAttributeStatus().
    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnAttributeData(attrPath, nullptr, failureStatus);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    // Throwing from addEventStatus().
    app::EventHeader eventHeader;
    eventHeader.mPath = app::ConcreteEventPath(1, 0x0006, 0x0000);
    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnEventData(eventHeader, nullptr, &failureStatus);
    AssertExceptionClearedAndNextJniCallSucceeds(state);
}

TEST_F(TestAndroidCallbacks, WriteAttributesCallbackClearsPendingException)
{
    auto & state = FakeJniState::Instance();
    chip::DeviceLayer::StackLock lock;

    WriteAttributesCallback cb(reinterpret_cast<jobject>(0x505));
    app::ConcreteDataAttributePath attrPath(1, 0x0006, 0x0000);
    app::StatusIB okStatus(Protocols::InteractionModel::Status::Success);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnResponse(nullptr, attrPath, okStatus);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.ReportError(nullptr, CHIP_ERROR_TIMEOUT);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnDone(nullptr);
    AssertExceptionClearedAndNextJniCallSucceeds(state);
}

TEST_F(TestAndroidCallbacks, InvokeCallbackClearsPendingException)
{
    auto & state = FakeJniState::Instance();
    chip::DeviceLayer::StackLock lock;

    InvokeCallback cb(reinterpret_cast<jobject>(0x506));
    app::ConcreteCommandPath cmdPath(1, 0x0006, 0x0001);
    app::StatusIB okStatus(Protocols::InteractionModel::Status::Success);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnResponse(nullptr, cmdPath, okStatus, nullptr);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.ReportError(CHIP_ERROR_TIMEOUT);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnDone(nullptr);
    AssertExceptionClearedAndNextJniCallSucceeds(state);
}

TEST_F(TestAndroidCallbacks, ExtendableInvokeCallbackClearsPendingException)
{
    auto & state = FakeJniState::Instance();
    chip::DeviceLayer::StackLock lock;

    ExtendableInvokeCallback cb(reinterpret_cast<jobject>(0x507));

    app::ConcreteCommandPath cmdPath(1, 0x0006, 0x0001);
    app::StatusIB okStatus(Protocols::InteractionModel::Status::Success);
    app::CommandSender::ResponseData respData{ cmdPath, okStatus, nullptr, NullOptional };
    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnResponse(nullptr, respData);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    app::CommandSender::NoResponseData noRespData{ 1 };
    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnNoResponse(nullptr, noRespData);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    app::CommandSender::ErrorData errData;
    errData.error = CHIP_ERROR_TIMEOUT;
    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnError(nullptr, errData);
    AssertExceptionClearedAndNextJniCallSucceeds(state);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    cb.OnDone(nullptr);
    AssertExceptionClearedAndNextJniCallSucceeds(state);
}

TEST_F(TestAndroidCallbacks, GetConnectedDeviceFailureCallbackClearsPendingException)
{
    auto & state = FakeJniState::Instance();
    chip::DeviceLayer::StackLock lock;

    GetConnectedDeviceCallback cb(reinterpret_cast<jobject>(0x508), reinterpret_cast<jobject>(0x509));
    OperationalSessionSetup::ConnectionFailureInfo failureInfo(ScopedNodeId(1, 1), CHIP_ERROR_TIMEOUT,
                                                               SessionEstablishmentStage::kSentSigma1);

    state.ResetCounters();
    state.throwOnVoidMethod = true;
    GetConnectedDeviceCallback::OnDeviceConnectionFailureFn(&cb, failureInfo);

    AssertExceptionClearedAndNextJniCallSucceeds(state);
}

} // namespace
