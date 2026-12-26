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

#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPJNIError.h>
#include <lib/support/Defer.h>
#include <lib/support/JniReferences.h>
#include <lib/support/logging/CHIPLogging.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

namespace {

using namespace chip;

struct FakeJniState
{
    JNINativeInterface_ envFunctions{};
    JNIEnv env{};
    JNIInvokeInterface_ vmFunctions{};
    JavaVM vm{};

    bool exceptionPending  = false;
    bool throwOnVoidMethod = false;
    bool failGetMethodId   = false;
    bool checkJniViolation = false;
    int describeCount      = 0;
    int clearCount         = 0;
    int voidMethodCalls    = 0;

    static FakeJniState & Instance()
    {
        static FakeJniState state;
        return state;
    }

    void ResetCounters()
    {
        exceptionPending  = false;
        throwOnVoidMethod = false;
        failGetMethodId   = false;
        checkJniViolation = false;
        describeCount     = 0;
        clearCount        = 0;
        voidMethodCalls   = 0;
    }

    static jint JNICALL GetEnv(JavaVM *, void ** penv, jint)
    {
        *penv = &Instance().env;
        return JNI_OK;
    }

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
        if (s.failGetMethodId)
        {
            s.exceptionPending = true;
            return nullptr;
        }
        return reinterpret_cast<jmethodID>(0x201);
    }

    static jobject JNICALL NewGlobalRef(JNIEnv *, jobject obj) { return obj; }

    static void JNICALL DeleteGlobalRef(JNIEnv *, jobject) {}

    static jobject JNICALL CallObjectMethodV(JNIEnv *, jobject, jmethodID, va_list)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return nullptr;
        }
        return reinterpret_cast<jobject>(0x301);
    }

    static void JNICALL CallVoidMethodV(JNIEnv *, jobject, jmethodID, va_list)
    {
        auto & s = Instance();
        s.voidMethodCalls++;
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

    static jbyteArray JNICALL NewByteArray(JNIEnv *, jsize)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
            return nullptr;
        }
        return reinterpret_cast<jbyteArray>(0x401);
    }

    static void JNICALL SetByteArrayRegion(JNIEnv *, jbyteArray, jsize, jsize, const jbyte *)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.checkJniViolation = true;
        }
    }

    static jboolean JNICALL ExceptionCheck(JNIEnv *) { return Instance().exceptionPending ? JNI_TRUE : JNI_FALSE; }

    // Android ART's ExceptionDescribe logs a pending exception without clearing it.
    static void JNICALL ExceptionDescribe(JNIEnv *)
    {
        auto & s = Instance();
        if (s.exceptionPending)
        {
            s.describeCount++;
        }
    }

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

        envFunctions.FindClass          = &FindClass;
        envFunctions.GetObjectClass     = &GetObjectClass;
        envFunctions.GetMethodID        = &GetMethodID;
        envFunctions.NewGlobalRef       = &NewGlobalRef;
        envFunctions.DeleteGlobalRef    = &DeleteGlobalRef;
        envFunctions.CallObjectMethodV  = &CallObjectMethodV;
        envFunctions.CallVoidMethodV    = &CallVoidMethodV;
        envFunctions.NewByteArray       = &NewByteArray;
        envFunctions.SetByteArrayRegion = &SetByteArrayRegion;
        envFunctions.ExceptionCheck     = &ExceptionCheck;
        envFunctions.ExceptionDescribe  = &ExceptionDescribe;
        envFunctions.ExceptionClear     = &ExceptionClear;
        env.functions                   = &envFunctions;

        vmFunctions.GetEnv = &GetEnv;
        vm.functions       = &vmFunctions;

        JniReferences::GetInstance().SetJavaVm(&vm, "TestClass");
    }
};

class TestJniReferences : public ::testing::Test
{
public:
    static void SetUpTestSuite() { FakeJniState::Instance().InitOnce(); }

    void SetUp() override { FakeJniState::Instance().ResetCounters(); }
};

TEST_F(TestJniReferences, CallVoidIntClearsPendingException)
{
    auto & state            = FakeJniState::Instance();
    state.throwOnVoidMethod = true;
    jobject dummyObj        = reinterpret_cast<jobject>(0x501);

    JniReferences::GetInstance().CallVoidInt(&state.env, dummyObj, "onStatusUpdate", 1);

    EXPECT_EQ(state.describeCount, 1);
    EXPECT_FALSE(state.exceptionPending);
    EXPECT_FALSE(state.checkJniViolation);

    // Verify a subsequent JNI allocation succeeds without a pending exception.
    const uint8_t payload[2] = { 0x01, 0x02 };
    jbyteArray outArray      = nullptr;
    EXPECT_SUCCESS(JniReferences::GetInstance().N2J_ByteArray(&state.env, payload, 2, outArray));
    EXPECT_FALSE(state.checkJniViolation);
}

TEST_F(TestJniReferences, CallVoidLongClearsPendingException)
{
    auto & state            = FakeJniState::Instance();
    state.throwOnVoidMethod = true;
    jobject dummyObj        = reinterpret_cast<jobject>(0x502);

    JniReferences::GetInstance().CallVoidLong(&state.env, dummyObj, "onPairingComplete", 0);

    EXPECT_EQ(state.describeCount, 1);
    EXPECT_FALSE(state.exceptionPending);
    EXPECT_FALSE(state.checkJniViolation);

    const uint8_t payload[2] = { 0x03, 0x04 };
    jbyteArray outArray      = nullptr;
    EXPECT_SUCCESS(JniReferences::GetInstance().N2J_ByteArray(&state.env, payload, 2, outArray));
    EXPECT_FALSE(state.checkJniViolation);
}

TEST_F(TestJniReferences, ReportErrorClearsPendingException)
{
    auto & state           = FakeJniState::Instance();
    state.exceptionPending = true;

    JniReferences::GetInstance().ReportError(&state.env, CHIP_JNI_ERROR_EXCEPTION_THROWN, "TestFunction");

    EXPECT_EQ(state.describeCount, 1);
    EXPECT_EQ(state.clearCount, 1);
    EXPECT_FALSE(state.exceptionPending);
    EXPECT_FALSE(state.checkJniViolation);

    // Null env must not crash.
    JniReferences::GetInstance().ReportError(nullptr, CHIP_JNI_ERROR_EXCEPTION_THROWN, "TestFunction");
}

#if CHIP_ERROR_LOGGING
struct LogRedirectState
{
    int callCount              = 0;
    bool exceptionPendingOnLog = false;
    bool describedBeforeLog    = false;
    bool jniCallSucceededOnLog = false;
};

LogRedirectState gLogRedirectState;

void RecordJniStateOnLog(const char *, uint8_t, const char *, va_list)
{
    auto & state = FakeJniState::Instance();
    gLogRedirectState.callCount++;
    if (state.exceptionPending)
    {
        gLogRedirectState.exceptionPendingOnLog = true;
    }
    if (state.describeCount == 1)
    {
        gLogRedirectState.describedBeforeLog = true;
    }
    // Mirrors AndroidChipLogging's redirect callback entering JNI while logging.
    if (state.env.FindClass("java/lang/String") != nullptr)
    {
        gLogRedirectState.jniCallSucceededOnLog = true;
    }
}

TEST_F(TestJniReferences, ReportErrorClearsPendingExceptionBeforeLogging)
{
    auto & state           = FakeJniState::Instance();
    state.exceptionPending = true;
    gLogRedirectState      = {};

    {
        const uint8_t previousFilter = Logging::GetLogFilter();
        Logging::SetLogFilter(Logging::kLogCategory_Max);
        Logging::SetLogRedirectCallback(&RecordJniStateOnLog);
        auto restoreLogging = MakeDefer([previousFilter]() {
            Logging::SetLogRedirectCallback(nullptr);
            Logging::SetLogFilter(previousFilter);
        });

        JniReferences::GetInstance().ReportError(&state.env, CHIP_JNI_ERROR_EXCEPTION_THROWN, "TestFunction");
    }

    EXPECT_EQ(gLogRedirectState.callCount, 1);
    EXPECT_TRUE(gLogRedirectState.describedBeforeLog);
    EXPECT_FALSE(gLogRedirectState.exceptionPendingOnLog);
    EXPECT_TRUE(gLogRedirectState.jniCallSucceededOnLog);
    EXPECT_FALSE(state.exceptionPending);
    EXPECT_FALSE(state.checkJniViolation);
}
#endif // CHIP_ERROR_LOGGING

TEST_F(TestJniReferences, CallSubscriptionEstablishedClearsPendingException)
{
    auto & state            = FakeJniState::Instance();
    state.throwOnVoidMethod = true;
    jobject dummyObj        = reinterpret_cast<jobject>(0x503);

    CHIP_ERROR err = JniReferences::GetInstance().CallSubscriptionEstablished(dummyObj, 42);

    EXPECT_EQ(err, CHIP_JNI_ERROR_EXCEPTION_THROWN);
    EXPECT_EQ(state.describeCount, 1);
    EXPECT_FALSE(state.exceptionPending);
    EXPECT_FALSE(state.checkJniViolation);

    const uint8_t payload[2] = { 0x05, 0x06 };
    jbyteArray outArray      = nullptr;
    EXPECT_SUCCESS(JniReferences::GetInstance().N2J_ByteArray(&state.env, payload, 2, outArray));
    EXPECT_FALSE(state.checkJniViolation);
}

TEST_F(TestJniReferences, CallVoidReturnsWithoutInvokingWhenMethodNotFound)
{
    auto & state = FakeJniState::Instance();

    JniReferences::GetInstance().CallVoidInt(&state.env, nullptr, "onStatusUpdate", 1);
    JniReferences::GetInstance().CallVoidLong(&state.env, nullptr, "onPairingComplete", 0);

    EXPECT_EQ(state.voidMethodCalls, 0);
    EXPECT_FALSE(state.exceptionPending);
    EXPECT_FALSE(state.checkJniViolation);

    state.ResetCounters();
    state.failGetMethodId = true;
    jobject dummyObj      = reinterpret_cast<jobject>(0x504);

    JniReferences::GetInstance().CallVoidInt(&state.env, dummyObj, "missingIntMethod", 1);
    JniReferences::GetInstance().CallVoidLong(&state.env, dummyObj, "missingLongMethod", 0);

    EXPECT_EQ(state.voidMethodCalls, 0);
    EXPECT_GT(state.clearCount, 0);
    EXPECT_FALSE(state.exceptionPending);
    EXPECT_FALSE(state.checkJniViolation);
}

} // namespace
