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

/**
 * @brief Contains Implementation of the ContentAppCommandDelegate
 */

#include "ContentAppCommandDelegate.h"

#include <app-common/zap-generated/cluster-enums-check.h>
#include <app-common/zap-generated/cluster-objects.h>
#include <app/CommandHandlerInterface.h>
#include <app/util/config.h>
#include <jni.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/CHIPJNIError.h>
#include <lib/support/JniReferences.h>
#include <lib/support/JniTypeWrappers.h>
#include <lib/support/jsontlv/TlvJson.h>
#include <platform/PlatformManager.h>
#include <zap-generated/endpoint_config.h>

#include <cstdint>
#include <limits>
#include <string>

namespace chip {
namespace AppPlatform {

const std::string FAILURE_KEY         = "PlatformError";
const std::string FAILURE_STATUS_KEY  = "Status";
const std::string RESPONSE_STATUS_KEY = "Status";

namespace {

bool ParsePlatformErrorStatus(const Json::Value & root, Protocols::InteractionModel::Status & outStatus)
{
    if (!root.isObject() || !root.isMember(FAILURE_KEY))
    {
        return false;
    }

    const Json::Value & error = root[FAILURE_KEY];
    if (error.isNull())
    {
        return false;
    }

    outStatus = Protocols::InteractionModel::Status::Failure;
    if (error.isObject() && error.isMember(FAILURE_STATUS_KEY))
    {
        const Json::Value & statusValue = error[FAILURE_STATUS_KEY];
        if (statusValue.isUInt())
        {
            const unsigned int rawStatus = statusValue.asUInt();
            if (rawStatus > 0 && rawStatus <= std::numeric_limits<uint8_t>::max())
            {
                outStatus = static_cast<Protocols::InteractionModel::Status>(rawStatus);
            }
        }
    }
    return true;
}

} // namespace

bool isValidJson(const char * response)
{
    if (response == nullptr)
    {
        return false;
    }

    Json::Reader reader;

    Json::CharReaderBuilder readerBuilder;
    std::string errors;

    Json::Value value;
    std::unique_ptr<Json::CharReader> testReader(readerBuilder.newCharReader());

    if (!testReader->parse(response, response + std::strlen(response), &value, &errors))
    {
        ChipLogError(Zcl, "Failed to parse JSON: %s\n", errors.c_str());
        return false;
    }

    // Validate and access JSON data safely
    if (!value.isObject())
    {
        ChipLogError(Zcl, "Invalid JSON structure: not an object");
        return false;
    }

    if (!reader.parse(response, value))
    {
        return false;
    }

    return true;
}

void ContentAppCommandDelegate::InvokeCommand(CommandHandlerInterface::HandlerContext & handlerContext)
{
    if (handlerContext.mRequestPath.mEndpointId >= FIXED_ENDPOINT_COUNT)
    {
        DeviceLayer::StackUnlock unlock;
        TLV::TLVReader readerForJson;
        readerForJson.Init(handlerContext.mPayload);

        CHIP_ERROR err = CHIP_NO_ERROR;
        Json::Value json;
        err = TlvToJson(readerForJson, json);
        if (err != CHIP_NO_ERROR)
        {
            handlerContext.SetCommandHandled();
            handlerContext.mCommandHandler.AddStatus(handlerContext.mRequestPath,
                                                     chip::Protocols::InteractionModel::Status::InvalidCommand);
            return;
        }

        JNIEnv * env        = JniReferences::GetInstance().GetEnvForCurrentThread();
        Json::Value value   = json["value"];
        std::string payload = JsonToString(value);
        UtfString jsonString(env, payload.c_str());

        if (!mContentAppEndpointManager.HasValidObjectRef())
        {
            ChipLogProgress(Zcl, "mContentAppEndpointManager is not valid");
            return;
        }

        jstring resp = static_cast<jstring>(env->CallObjectMethod(
            mContentAppEndpointManager.ObjectRef(), mSendCommandMethod, static_cast<jint>(handlerContext.mRequestPath.mEndpointId),
            static_cast<jlong>(handlerContext.mRequestPath.mClusterId), static_cast<jlong>(handlerContext.mRequestPath.mCommandId),
            jsonString.jniValue()));
        if (env->ExceptionCheck())
        {
            ChipLogError(Zcl, "Java exception in ContentAppCommandDelegate::sendCommand");
            env->ExceptionDescribe();
            env->ExceptionClear();
            FormatResponseData(handlerContext, "{\"value\":{}}");
        }
        else if (resp != nullptr)
        {
            JniUtfString respStr(env, resp);
            if (respStr.c_str() != nullptr)
            {
                ChipLogProgress(Zcl, "ContentAppCommandDelegate::InvokeCommand got response %s", respStr.c_str());
                if (isValidJson(respStr.c_str()))
                {
                    FormatResponseData(handlerContext, respStr.c_str());
                }
                else
                {
                    // return dummy value in case JSON is invalid
                    FormatResponseData(handlerContext, "{\"value\":{}}");
                }
            }
            else
            {
                if (env->ExceptionCheck())
                {
                    env->ExceptionClear();
                }
                FormatResponseData(handlerContext, "{\"value\":{}}");
            }
        }
        else
        {
            FormatResponseData(handlerContext, "{\"value\":{}}");
        }
        env->DeleteLocalRef(resp);
    }
    else
    {
        handlerContext.SetCommandNotHandled();
    }
}

Status ContentAppCommandDelegate::InvokeCommand(EndpointId epId, ClusterId clusterId, CommandId commandId, std::string payload,
                                                bool & commandHandled, Json::Value & value)
{
    if (epId >= FIXED_ENDPOINT_COUNT)
    {
        JNIEnv * env = JniReferences::GetInstance().GetEnvForCurrentThread();
        UtfString jsonString(env, payload.c_str());

        ChipLogProgress(Zcl, "ContentAppCommandDelegate::InvokeCommand send command being called with payload %s", payload.c_str());

        if (!mContentAppEndpointManager.HasValidObjectRef())
        {
            return chip::Protocols::InteractionModel::Status::Failure;
        }

        jstring resp =
            (jstring) env->CallObjectMethod(mContentAppEndpointManager.ObjectRef(), mSendCommandMethod, static_cast<jint>(epId),
                                            static_cast<jlong>(clusterId), static_cast<jlong>(commandId), jsonString.jniValue());
        if (env->ExceptionCheck())
        {
            ChipLogError(Zcl, "Java exception in ContentAppCommandDelegate::sendCommand");
            env->ExceptionDescribe();
            env->ExceptionClear();
            env->DeleteLocalRef(resp);
            return chip::Protocols::InteractionModel::Status::Failure;
        }

        bool responseIsValidObject = false;
        if (resp != nullptr)
        {
            // Scope respStr so its UTF chars are released before the local ref is deleted.
            JniUtfString respStr(env, resp);
            if (respStr.c_str() == nullptr)
            {
                if (env->ExceptionCheck())
                {
                    env->ExceptionClear();
                }
                ChipLogError(Zcl, "ContentAppCommandDelegate::InvokeCommand failed to read response UTF chars");
            }
            else
            {
                ChipLogProgress(Zcl, "ContentAppCommandDelegate::InvokeCommand got response %s", respStr.c_str());

                Json::CharReaderBuilder readerBuilder;
                std::string errors;

                std::unique_ptr<Json::CharReader> testReader(readerBuilder.newCharReader());

                if (!testReader->parse(respStr.c_str(), respStr.c_str() + static_cast<size_t>(respStr.size()), &value, &errors))
                {
                    ChipLogError(Zcl, "Failed to parse JSON: %s\n", errors.c_str());
                }
                else if (!value.isObject())
                {
                    ChipLogError(Zcl, "Invalid JSON structure: not an object");
                }
                else
                {
                    responseIsValidObject = true;
                }
            }
        }
        else
        {
            ChipLogError(Zcl, "ContentAppCommandDelegate::InvokeCommand received null response");
        }
        // Always release the response local ref: this runs on a long-lived attached thread, so
        // early returns that skip it would slowly fill the JNI local reference table.
        env->DeleteLocalRef(resp);
        if (!responseIsValidObject)
        {
            return chip::Protocols::InteractionModel::Status::Failure;
        }

        // Parse response here in case there is failure response.
        // Return non-success error code to indicate to caller it should not parse response.
        Protocols::InteractionModel::Status errorStatus;
        if (ParsePlatformErrorStatus(value, errorStatus))
        {
            return errorStatus;
        }

        // Return success to indicate command has been sent, response returned and parsed successfully.
        // Caller has to manually parse value input/output parameter to get response status/object.
        return chip::Protocols::InteractionModel::Status::Success;
    }
    else
    {
        commandHandled = false;
        return chip::Protocols::InteractionModel::Status::UnsupportedEndpoint;
    }
}

void ContentAppCommandDelegate::FormatResponseData(CommandHandlerInterface::HandlerContext & handlerContext, const char * response)
{
    handlerContext.SetCommandHandled();
    Json::Reader reader;
    Json::Value value;
    if (!reader.parse(response, value))
    {
        return;
    }

    // handle errors from platform-app
    Protocols::InteractionModel::Status errorStatus;
    if (ParsePlatformErrorStatus(value, errorStatus))
    {
        handlerContext.mCommandHandler.AddStatus(handlerContext.mRequestPath, errorStatus);
        return;
    }

    switch (handlerContext.mRequestPath.mClusterId)
    {
    case app::Clusters::ContentLauncher::Id: {
        Status status;
        LaunchResponseType launchResponse = FormatContentLauncherResponse(value, status);
        if (status != chip::Protocols::InteractionModel::Status::Success)
        {
            handlerContext.mCommandHandler.AddStatus(handlerContext.mRequestPath, status);
        }
        else
        {
            handlerContext.mCommandHandler.AddResponse(handlerContext.mRequestPath, launchResponse);
        }
        break;
    }

    case app::Clusters::TargetNavigator::Id: {
        Status status;
        NavigateTargetResponseType navigateTargetResponse = FormatNavigateTargetResponse(value, status);
        if (status != chip::Protocols::InteractionModel::Status::Success)
        {
            handlerContext.mCommandHandler.AddStatus(handlerContext.mRequestPath, status);
        }
        else
        {
            handlerContext.mCommandHandler.AddResponse(handlerContext.mRequestPath, navigateTargetResponse);
        }
        break;
    }

    case app::Clusters::MediaPlayback::Id: {
        Status status;
        PlaybackResponseType playbackResponse = FormatMediaPlaybackResponse(value, status);
        if (status != chip::Protocols::InteractionModel::Status::Success)
        {
            handlerContext.mCommandHandler.AddStatus(handlerContext.mRequestPath, status);
        }
        else
        {
            handlerContext.mCommandHandler.AddResponse(handlerContext.mRequestPath, playbackResponse);
        }
        break;
    }

    case app::Clusters::AccountLogin::Id: {
        switch (handlerContext.mRequestPath.mCommandId)
        {
        case app::Clusters::AccountLogin::Commands::GetSetupPIN::Id: {
            Status status;
            GetSetupPINResponseType getSetupPINresponse = FormatGetSetupPINResponse(value, status);
            if (status != chip::Protocols::InteractionModel::Status::Success)
            {
                handlerContext.mCommandHandler.AddStatus(handlerContext.mRequestPath, status);
            }
            else
            {
                handlerContext.mCommandHandler.AddResponse(handlerContext.mRequestPath, getSetupPINresponse);
            }
            break;
        }
        case app::Clusters::AccountLogin::Commands::Login::Id: {
            handlerContext.mCommandHandler.AddStatus(handlerContext.mRequestPath, FormatStatusResponse(value));
            break;
        }
        case app::Clusters::AccountLogin::Commands::Logout::Id: {
            handlerContext.mCommandHandler.AddStatus(handlerContext.mRequestPath, FormatStatusResponse(value));
            break;
        }
        default:
            break;
        }
        break;
    }
    default:
        handlerContext.SetCommandNotHandled();
    }
}

namespace {

// jsoncpp asserts when operator[] is applied to non-object values or asInt() to non-numeric values,
// so validate the content app's JSON shape and uint8_t enum range before reading response fields.
bool HasIntField(const Json::Value & value, const std::string & fieldId)
{
    return value.isObject() && value[fieldId].isInt() && value[fieldId].asInt() >= 0 &&
        value[fieldId].asInt() <= std::numeric_limits<uint8_t>::max();
}

bool HasNonEmptyStringField(const Json::Value & value, const std::string & fieldId)
{
    return value.isObject() && value[fieldId].isString() && value[fieldId].asCString()[0] != '\0';
}

} // namespace

LaunchResponseType ContentAppCommandDelegate::FormatContentLauncherResponse(const Json::Value & value, Status & status)
{
    status = chip::Protocols::InteractionModel::Status::Success;
    LaunchResponseType launchResponse;
    std::string statusFieldId =
        std::to_string(to_underlying(app::Clusters::ContentLauncher::Commands::LauncherResponse::Fields::kStatus));
    if (!HasIntField(value, statusFieldId))
    {
        status = chip::Protocols::InteractionModel::Status::Failure;
        return launchResponse;
    }

    auto enumStatus =
        app::Clusters::EnsureKnownEnumValue(static_cast<app::Clusters::ContentLauncher::StatusEnum>(value[statusFieldId].asInt()));
    if (enumStatus == app::Clusters::ContentLauncher::StatusEnum::kUnknownEnumValue)
    {
        status = chip::Protocols::InteractionModel::Status::Failure;
        return launchResponse;
    }

    launchResponse.status = enumStatus;
    std::string dataFieldId =
        std::to_string(to_underlying(app::Clusters::ContentLauncher::Commands::LauncherResponse::Fields::kData));
    if (value[dataFieldId].isString())
    {
        launchResponse.data = chip::MakeOptional(CharSpan::fromCharString(value[dataFieldId].asCString()));
    }
    return launchResponse;
}

NavigateTargetResponseType ContentAppCommandDelegate::FormatNavigateTargetResponse(const Json::Value & value, Status & status)
{
    status = chip::Protocols::InteractionModel::Status::Success;
    NavigateTargetResponseType navigateTargetResponse;
    std::string statusFieldId =
        std::to_string(to_underlying(app::Clusters::TargetNavigator::Commands::NavigateTargetResponse::Fields::kStatus));
    if (!HasIntField(value, statusFieldId))
    {
        status = chip::Protocols::InteractionModel::Status::Failure;
        return navigateTargetResponse;
    }

    auto enumStatus =
        app::Clusters::EnsureKnownEnumValue(static_cast<app::Clusters::TargetNavigator::StatusEnum>(value[statusFieldId].asInt()));
    if (enumStatus == app::Clusters::TargetNavigator::StatusEnum::kUnknownEnumValue)
    {
        status = chip::Protocols::InteractionModel::Status::Failure;
        return navigateTargetResponse;
    }

    navigateTargetResponse.status = enumStatus;
    std::string dataFieldId =
        std::to_string(to_underlying(app::Clusters::TargetNavigator::Commands::NavigateTargetResponse::Fields::kData));
    if (value[dataFieldId].isString())
    {
        navigateTargetResponse.data = chip::MakeOptional(CharSpan::fromCharString(value[dataFieldId].asCString()));
    }
    return navigateTargetResponse;
}

PlaybackResponseType ContentAppCommandDelegate::FormatMediaPlaybackResponse(const Json::Value & value, Status & status)
{
    status = chip::Protocols::InteractionModel::Status::Success;
    PlaybackResponseType playbackResponse;
    std::string statusFieldId =
        std::to_string(to_underlying(app::Clusters::MediaPlayback::Commands::PlaybackResponse::Fields::kStatus));
    if (!HasIntField(value, statusFieldId))
    {
        status = chip::Protocols::InteractionModel::Status::Failure;
        return playbackResponse;
    }

    auto enumStatus =
        app::Clusters::EnsureKnownEnumValue(static_cast<app::Clusters::MediaPlayback::StatusEnum>(value[statusFieldId].asInt()));
    if (enumStatus == app::Clusters::MediaPlayback::StatusEnum::kUnknownEnumValue)
    {
        status = chip::Protocols::InteractionModel::Status::Failure;
        return playbackResponse;
    }

    playbackResponse.status = enumStatus;
    std::string dataFieldId =
        std::to_string(to_underlying(app::Clusters::MediaPlayback::Commands::PlaybackResponse::Fields::kData));
    if (value[dataFieldId].isString())
    {
        playbackResponse.data = chip::MakeOptional(CharSpan::fromCharString(value[dataFieldId].asCString()));
    }
    return playbackResponse;
}

GetSetupPINResponseType ContentAppCommandDelegate::FormatGetSetupPINResponse(const Json::Value & value, Status & status)
{
    status = chip::Protocols::InteractionModel::Status::Success;
    GetSetupPINResponseType getSetupPINresponse;
    std::string setupPINFieldId =
        std::to_string(to_underlying(app::Clusters::AccountLogin::Commands::GetSetupPINResponse::Fields::kSetupPIN));
    if (HasNonEmptyStringField(value, setupPINFieldId))
    {
        getSetupPINresponse.setupPIN = CharSpan::fromCharString(value[setupPINFieldId].asCString());
    }
    else
    {
        status = chip::Protocols::InteractionModel::Status::Failure;
    }
    return getSetupPINresponse;
}

Status ContentAppCommandDelegate::FormatStatusResponse(const Json::Value & value)
{
    // check if JSON has "Status" key
    if (value.isObject() && value[RESPONSE_STATUS_KEY].isUInt() &&
        value[RESPONSE_STATUS_KEY].asUInt() <= std::numeric_limits<uint8_t>::max())
    {
        return static_cast<Protocols::InteractionModel::Status>(value[RESPONSE_STATUS_KEY].asUInt());
    }
    else
    {
        return chip::Protocols::InteractionModel::Status::Failure;
    }
}

} // namespace AppPlatform
} // namespace chip
