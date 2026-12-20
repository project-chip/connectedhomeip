/*
 *
 *    Copyright (c) 2022 Project CHIP Authors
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

#include <controller/java/CHIPAttributeTLVValueDecoder.h>

#include <app-common/zap-generated/cluster-objects.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app-common/zap-generated/ids/Events.h>
#include <app/data-model/DecodableList.h>
#include <app/data-model/Decode.h>
#include <jni.h>
#include <lib/support/JniReferences.h>
#include <lib/support/JniTypeWrappers.h>
#include <lib/support/TypeTraits.h>

namespace chip {

jobject DecodeEventValue(const app::ConcreteEventPath & aPath, TLV::TLVReader & aReader, CHIP_ERROR * aError)
{
    JNIEnv * env   = JniReferences::GetInstance().GetEnvForCurrentThread();
    CHIP_ERROR err = CHIP_NO_ERROR;

    switch (aPath.mClusterId)
    {
    case app::Clusters::Identify::Id: {
        using namespace app::Clusters::Identify;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Groups::Id: {
        using namespace app::Clusters::Groups;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::OnOff::Id: {
        using namespace app::Clusters::OnOff;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::LevelControl::Id: {
        using namespace app::Clusters::LevelControl;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::PulseWidthModulation::Id: {
        using namespace app::Clusters::PulseWidthModulation;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Descriptor::Id: {
        using namespace app::Clusters::Descriptor;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Binding::Id: {
        using namespace app::Clusters::Binding;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::AccessControl::Id: {
        using namespace app::Clusters::AccessControl;
        switch (aPath.mEventId)
        {
        case Events::AccessControlEntryChanged::Id: {
            Events::AccessControlEntryChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_adminNodeID;
            if (cppValue.adminNodeID.IsNull())
            {
                value_adminNodeID = nullptr;
            }
            else
            {
                std::string value_adminNodeIDClassName     = "java/lang/Long";
                std::string value_adminNodeIDCtorSignature = "(J)V";
                jlong jnivalue_adminNodeID                 = static_cast<jlong>(cppValue.adminNodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_adminNodeIDClassName.c_str(), value_adminNodeIDCtorSignature.c_str(), jnivalue_adminNodeID,
                    value_adminNodeID);
            }

            jobject value_adminPasscodeID;
            if (cppValue.adminPasscodeID.IsNull())
            {
                value_adminPasscodeID = nullptr;
            }
            else
            {
                std::string value_adminPasscodeIDClassName     = "java/lang/Integer";
                std::string value_adminPasscodeIDCtorSignature = "(I)V";
                jint jnivalue_adminPasscodeID                  = static_cast<jint>(cppValue.adminPasscodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_adminPasscodeIDClassName.c_str(), value_adminPasscodeIDCtorSignature.c_str(), jnivalue_adminPasscodeID,
                    value_adminPasscodeID);
            }

            jobject value_changeType;
            std::string value_changeTypeClassName     = "java/lang/Integer";
            std::string value_changeTypeCtorSignature = "(I)V";
            jint jnivalue_changeType                  = static_cast<jint>(cppValue.changeType);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_changeTypeClassName.c_str(), value_changeTypeCtorSignature.c_str(), jnivalue_changeType, value_changeType);

            jobject value_latestValue;
            if (cppValue.latestValue.IsNull())
            {
                value_latestValue = nullptr;
            }
            else
            {
                jobject value_latestValue_privilege;
                std::string value_latestValue_privilegeClassName     = "java/lang/Integer";
                std::string value_latestValue_privilegeCtorSignature = "(I)V";
                jint jnivalue_latestValue_privilege                  = static_cast<jint>(cppValue.latestValue.Value().privilege);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_latestValue_privilegeClassName.c_str(), value_latestValue_privilegeCtorSignature.c_str(),
                    jnivalue_latestValue_privilege, value_latestValue_privilege);
                jobject value_latestValue_authMode;
                std::string value_latestValue_authModeClassName     = "java/lang/Integer";
                std::string value_latestValue_authModeCtorSignature = "(I)V";
                jint jnivalue_latestValue_authMode                  = static_cast<jint>(cppValue.latestValue.Value().authMode);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_latestValue_authModeClassName.c_str(), value_latestValue_authModeCtorSignature.c_str(),
                    jnivalue_latestValue_authMode, value_latestValue_authMode);
                jobject value_latestValue_subjects;
                if (cppValue.latestValue.Value().subjects.IsNull())
                {
                    value_latestValue_subjects = nullptr;
                }
                else
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_latestValue_subjects);

                    auto iter_value_latestValue_subjects_3 = cppValue.latestValue.Value().subjects.Value().begin();
                    while (iter_value_latestValue_subjects_3.Next())
                    {
                        auto & entry_3 = iter_value_latestValue_subjects_3.GetValue();
                        jobject newElement_3;
                        std::string newElement_3ClassName     = "java/lang/Long";
                        std::string newElement_3CtorSignature = "(J)V";
                        jlong jninewElement_3                 = static_cast<jlong>(entry_3);
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                            newElement_3ClassName.c_str(), newElement_3CtorSignature.c_str(), jninewElement_3, newElement_3);
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_latestValue_subjects,
                                                                                              newElement_3);
                    }
                }
                jobject value_latestValue_targets;
                if (cppValue.latestValue.Value().targets.IsNull())
                {
                    value_latestValue_targets = nullptr;
                }
                else
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_latestValue_targets);

                    auto iter_value_latestValue_targets_3 = cppValue.latestValue.Value().targets.Value().begin();
                    while (iter_value_latestValue_targets_3.Next())
                    {
                        auto & entry_3 = iter_value_latestValue_targets_3.GetValue();
                        jobject newElement_3;
                        jobject newElement_3_cluster;
                        if (entry_3.cluster.IsNull())
                        {
                            newElement_3_cluster = nullptr;
                        }
                        else
                        {
                            std::string newElement_3_clusterClassName     = "java/lang/Long";
                            std::string newElement_3_clusterCtorSignature = "(J)V";
                            jlong jninewElement_3_cluster                 = static_cast<jlong>(entry_3.cluster.Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                                newElement_3_clusterClassName.c_str(), newElement_3_clusterCtorSignature.c_str(),
                                jninewElement_3_cluster, newElement_3_cluster);
                        }
                        jobject newElement_3_endpoint;
                        if (entry_3.endpoint.IsNull())
                        {
                            newElement_3_endpoint = nullptr;
                        }
                        else
                        {
                            std::string newElement_3_endpointClassName     = "java/lang/Integer";
                            std::string newElement_3_endpointCtorSignature = "(I)V";
                            jint jninewElement_3_endpoint                  = static_cast<jint>(entry_3.endpoint.Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                                newElement_3_endpointClassName.c_str(), newElement_3_endpointCtorSignature.c_str(),
                                jninewElement_3_endpoint, newElement_3_endpoint);
                        }
                        jobject newElement_3_deviceType;
                        if (entry_3.deviceType.IsNull())
                        {
                            newElement_3_deviceType = nullptr;
                        }
                        else
                        {
                            std::string newElement_3_deviceTypeClassName     = "java/lang/Long";
                            std::string newElement_3_deviceTypeCtorSignature = "(J)V";
                            jlong jninewElement_3_deviceType                 = static_cast<jlong>(entry_3.deviceType.Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                                newElement_3_deviceTypeClassName.c_str(), newElement_3_deviceTypeCtorSignature.c_str(),
                                jninewElement_3_deviceType, newElement_3_deviceType);
                        }

                        {
                            jclass accessControlTargetStructStructClass_4;
                            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                                env, "chip/devicecontroller/ChipStructs$AccessControlClusterAccessControlTargetStruct",
                                accessControlTargetStructStructClass_4);
                            if (err != CHIP_NO_ERROR)
                            {
                                ChipLogError(Zcl, "Could not find class ChipStructs$AccessControlClusterAccessControlTargetStruct");
                                return nullptr;
                            }

                            jmethodID accessControlTargetStructStructCtor_4;
                            err = chip::JniReferences::GetInstance().FindMethod(
                                env, accessControlTargetStructStructClass_4, "<init>",
                                "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Long;)V", &accessControlTargetStructStructCtor_4);
                            if (err != CHIP_NO_ERROR || accessControlTargetStructStructCtor_4 == nullptr)
                            {
                                ChipLogError(
                                    Zcl, "Could not find ChipStructs$AccessControlClusterAccessControlTargetStruct constructor");
                                return nullptr;
                            }

                            newElement_3 =
                                env->NewObject(accessControlTargetStructStructClass_4, accessControlTargetStructStructCtor_4,
                                               newElement_3_cluster, newElement_3_endpoint, newElement_3_deviceType);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_latestValue_targets,
                                                                                              newElement_3);
                    }
                }
                jobject value_latestValue_auxiliaryType;
                if (!cppValue.latestValue.Value().auxiliaryType.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                               value_latestValue_auxiliaryType);
                }
                else
                {
                    jobject value_latestValue_auxiliaryTypeInsideOptional;
                    std::string value_latestValue_auxiliaryTypeInsideOptionalClassName     = "java/lang/Integer";
                    std::string value_latestValue_auxiliaryTypeInsideOptionalCtorSignature = "(I)V";
                    jint jnivalue_latestValue_auxiliaryTypeInsideOptional =
                        static_cast<jint>(cppValue.latestValue.Value().auxiliaryType.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        value_latestValue_auxiliaryTypeInsideOptionalClassName.c_str(),
                        value_latestValue_auxiliaryTypeInsideOptionalCtorSignature.c_str(),
                        jnivalue_latestValue_auxiliaryTypeInsideOptional, value_latestValue_auxiliaryTypeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_latestValue_auxiliaryTypeInsideOptional, value_latestValue_auxiliaryType);
                }
                jobject value_latestValue_fabricIndex;
                std::string value_latestValue_fabricIndexClassName     = "java/lang/Integer";
                std::string value_latestValue_fabricIndexCtorSignature = "(I)V";
                jint jnivalue_latestValue_fabricIndex = static_cast<jint>(cppValue.latestValue.Value().fabricIndex);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_latestValue_fabricIndexClassName.c_str(), value_latestValue_fabricIndexCtorSignature.c_str(),
                    jnivalue_latestValue_fabricIndex, value_latestValue_fabricIndex);

                {
                    jclass accessControlEntryStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$AccessControlClusterAccessControlEntryStruct",
                        accessControlEntryStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl, "Could not find class ChipStructs$AccessControlClusterAccessControlEntryStruct");
                        return nullptr;
                    }

                    jmethodID accessControlEntryStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, accessControlEntryStructStructClass_1, "<init>",
                        "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/util/ArrayList;Ljava/util/ArrayList;Ljava/util/"
                        "Optional;Ljava/lang/Integer;)V",
                        &accessControlEntryStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || accessControlEntryStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(Zcl, "Could not find ChipStructs$AccessControlClusterAccessControlEntryStruct constructor");
                        return nullptr;
                    }

                    value_latestValue =
                        env->NewObject(accessControlEntryStructStructClass_1, accessControlEntryStructStructCtor_1,
                                       value_latestValue_privilege, value_latestValue_authMode, value_latestValue_subjects,
                                       value_latestValue_targets, value_latestValue_auxiliaryType, value_latestValue_fabricIndex);
                }
            }

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass accessControlEntryChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AccessControlClusterAccessControlEntryChangedEvent",
                accessControlEntryChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AccessControlClusterAccessControlEntryChangedEvent");
                return nullptr;
            }

            jmethodID accessControlEntryChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, accessControlEntryChangedStructClass, "<init>",
                "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Integer;Lchip/devicecontroller/"
                "ChipStructs$AccessControlClusterAccessControlEntryStruct;Ljava/lang/Integer;)V",
                &accessControlEntryChangedStructCtor);
            if (err != CHIP_NO_ERROR || accessControlEntryChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$AccessControlClusterAccessControlEntryChangedEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(accessControlEntryChangedStructClass, accessControlEntryChangedStructCtor, value_adminNodeID,
                               value_adminPasscodeID, value_changeType, value_latestValue, value_fabricIndex);

            return value;
        }
        case Events::AccessControlExtensionChanged::Id: {
            Events::AccessControlExtensionChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_adminNodeID;
            if (cppValue.adminNodeID.IsNull())
            {
                value_adminNodeID = nullptr;
            }
            else
            {
                std::string value_adminNodeIDClassName     = "java/lang/Long";
                std::string value_adminNodeIDCtorSignature = "(J)V";
                jlong jnivalue_adminNodeID                 = static_cast<jlong>(cppValue.adminNodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_adminNodeIDClassName.c_str(), value_adminNodeIDCtorSignature.c_str(), jnivalue_adminNodeID,
                    value_adminNodeID);
            }

            jobject value_adminPasscodeID;
            if (cppValue.adminPasscodeID.IsNull())
            {
                value_adminPasscodeID = nullptr;
            }
            else
            {
                std::string value_adminPasscodeIDClassName     = "java/lang/Integer";
                std::string value_adminPasscodeIDCtorSignature = "(I)V";
                jint jnivalue_adminPasscodeID                  = static_cast<jint>(cppValue.adminPasscodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_adminPasscodeIDClassName.c_str(), value_adminPasscodeIDCtorSignature.c_str(), jnivalue_adminPasscodeID,
                    value_adminPasscodeID);
            }

            jobject value_changeType;
            std::string value_changeTypeClassName     = "java/lang/Integer";
            std::string value_changeTypeCtorSignature = "(I)V";
            jint jnivalue_changeType                  = static_cast<jint>(cppValue.changeType);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_changeTypeClassName.c_str(), value_changeTypeCtorSignature.c_str(), jnivalue_changeType, value_changeType);

            jobject value_latestValue;
            if (cppValue.latestValue.IsNull())
            {
                value_latestValue = nullptr;
            }
            else
            {
                jobject value_latestValue_data;
                jbyteArray value_latestValue_dataByteArray =
                    env->NewByteArray(static_cast<jsize>(cppValue.latestValue.Value().data.size()));
                env->SetByteArrayRegion(value_latestValue_dataByteArray, 0,
                                        static_cast<jsize>(cppValue.latestValue.Value().data.size()),
                                        reinterpret_cast<const jbyte *>(cppValue.latestValue.Value().data.data()));
                value_latestValue_data = value_latestValue_dataByteArray;
                jobject value_latestValue_fabricIndex;
                std::string value_latestValue_fabricIndexClassName     = "java/lang/Integer";
                std::string value_latestValue_fabricIndexCtorSignature = "(I)V";
                jint jnivalue_latestValue_fabricIndex = static_cast<jint>(cppValue.latestValue.Value().fabricIndex);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_latestValue_fabricIndexClassName.c_str(), value_latestValue_fabricIndexCtorSignature.c_str(),
                    jnivalue_latestValue_fabricIndex, value_latestValue_fabricIndex);

                {
                    jclass accessControlExtensionStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$AccessControlClusterAccessControlExtensionStruct",
                        accessControlExtensionStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl, "Could not find class ChipStructs$AccessControlClusterAccessControlExtensionStruct");
                        return nullptr;
                    }

                    jmethodID accessControlExtensionStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(env, accessControlExtensionStructStructClass_1, "<init>",
                                                                        "([BLjava/lang/Integer;)V",
                                                                        &accessControlExtensionStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || accessControlExtensionStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(Zcl,
                                     "Could not find ChipStructs$AccessControlClusterAccessControlExtensionStruct constructor");
                        return nullptr;
                    }

                    value_latestValue =
                        env->NewObject(accessControlExtensionStructStructClass_1, accessControlExtensionStructStructCtor_1,
                                       value_latestValue_data, value_latestValue_fabricIndex);
                }
            }

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass accessControlExtensionChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AccessControlClusterAccessControlExtensionChangedEvent",
                accessControlExtensionChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AccessControlClusterAccessControlExtensionChangedEvent");
                return nullptr;
            }

            jmethodID accessControlExtensionChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, accessControlExtensionChangedStructClass, "<init>",
                "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Integer;Lchip/devicecontroller/"
                "ChipStructs$AccessControlClusterAccessControlExtensionStruct;Ljava/lang/Integer;)V",
                &accessControlExtensionChangedStructCtor);
            if (err != CHIP_NO_ERROR || accessControlExtensionChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$AccessControlClusterAccessControlExtensionChangedEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(accessControlExtensionChangedStructClass, accessControlExtensionChangedStructCtor, value_adminNodeID,
                               value_adminPasscodeID, value_changeType, value_latestValue, value_fabricIndex);

            return value;
        }
        case Events::FabricRestrictionReviewUpdate::Id: {
            Events::FabricRestrictionReviewUpdate::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_token;
            std::string value_tokenClassName     = "java/lang/Long";
            std::string value_tokenCtorSignature = "(J)V";
            jlong jnivalue_token                 = static_cast<jlong>(cppValue.token);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_tokenClassName.c_str(), value_tokenCtorSignature.c_str(), jnivalue_token, value_token);

            jobject value_instruction;
            if (!cppValue.instruction.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_instruction);
            }
            else
            {
                jobject value_instructionInsideOptional;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(cppValue.instruction.Value(),
                                                                                     value_instructionInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_instructionInsideOptional,
                                                                                           value_instruction);
            }

            jobject value_ARLRequestFlowUrl;
            if (!cppValue.ARLRequestFlowUrl.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_ARLRequestFlowUrl);
            }
            else
            {
                jobject value_ARLRequestFlowUrlInsideOptional;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(cppValue.ARLRequestFlowUrl.Value(),
                                                                                     value_ARLRequestFlowUrlInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_ARLRequestFlowUrlInsideOptional,
                                                                                           value_ARLRequestFlowUrl);
            }

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass fabricRestrictionReviewUpdateStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AccessControlClusterFabricRestrictionReviewUpdateEvent",
                fabricRestrictionReviewUpdateStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AccessControlClusterFabricRestrictionReviewUpdateEvent");
                return nullptr;
            }

            jmethodID fabricRestrictionReviewUpdateStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, fabricRestrictionReviewUpdateStructClass, "<init>",
                "(Ljava/lang/Long;Ljava/util/Optional;Ljava/util/Optional;Ljava/lang/Integer;)V",
                &fabricRestrictionReviewUpdateStructCtor);
            if (err != CHIP_NO_ERROR || fabricRestrictionReviewUpdateStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$AccessControlClusterFabricRestrictionReviewUpdateEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(fabricRestrictionReviewUpdateStructClass, fabricRestrictionReviewUpdateStructCtor,
                                           value_token, value_instruction, value_ARLRequestFlowUrl, value_fabricIndex);

            return value;
        }
        case Events::AuxiliaryAccessUpdated::Id: {
            Events::AuxiliaryAccessUpdated::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_adminNodeID;
            if (cppValue.adminNodeID.IsNull())
            {
                value_adminNodeID = nullptr;
            }
            else
            {
                std::string value_adminNodeIDClassName     = "java/lang/Long";
                std::string value_adminNodeIDCtorSignature = "(J)V";
                jlong jnivalue_adminNodeID                 = static_cast<jlong>(cppValue.adminNodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_adminNodeIDClassName.c_str(), value_adminNodeIDCtorSignature.c_str(), jnivalue_adminNodeID,
                    value_adminNodeID);
            }

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass auxiliaryAccessUpdatedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AccessControlClusterAuxiliaryAccessUpdatedEvent",
                auxiliaryAccessUpdatedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AccessControlClusterAuxiliaryAccessUpdatedEvent");
                return nullptr;
            }

            jmethodID auxiliaryAccessUpdatedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, auxiliaryAccessUpdatedStructClass, "<init>",
                                                                "(Ljava/lang/Long;Ljava/lang/Integer;)V",
                                                                &auxiliaryAccessUpdatedStructCtor);
            if (err != CHIP_NO_ERROR || auxiliaryAccessUpdatedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$AccessControlClusterAuxiliaryAccessUpdatedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(auxiliaryAccessUpdatedStructClass, auxiliaryAccessUpdatedStructCtor, value_adminNodeID,
                                           value_fabricIndex);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Actions::Id: {
        using namespace app::Clusters::Actions;
        switch (aPath.mEventId)
        {
        case Events::StateChanged::Id: {
            Events::StateChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_actionID;
            std::string value_actionIDClassName     = "java/lang/Integer";
            std::string value_actionIDCtorSignature = "(I)V";
            jint jnivalue_actionID                  = static_cast<jint>(cppValue.actionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_actionIDClassName.c_str(), value_actionIDCtorSignature.c_str(), jnivalue_actionID, value_actionID);

            jobject value_invokeID;
            std::string value_invokeIDClassName     = "java/lang/Long";
            std::string value_invokeIDCtorSignature = "(J)V";
            jlong jnivalue_invokeID                 = static_cast<jlong>(cppValue.invokeID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_invokeIDClassName.c_str(), value_invokeIDCtorSignature.c_str(), jnivalue_invokeID, value_invokeID);

            jobject value_newState;
            std::string value_newStateClassName     = "java/lang/Integer";
            std::string value_newStateCtorSignature = "(I)V";
            jint jnivalue_newState                  = static_cast<jint>(cppValue.newState);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_newStateClassName.c_str(), value_newStateCtorSignature.c_str(), jnivalue_newState, value_newState);

            jclass stateChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ActionsClusterStateChangedEvent", stateChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ActionsClusterStateChangedEvent");
                return nullptr;
            }

            jmethodID stateChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, stateChangedStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/lang/Long;Ljava/lang/Integer;)V",
                                                                &stateChangedStructCtor);
            if (err != CHIP_NO_ERROR || stateChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ActionsClusterStateChangedEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(stateChangedStructClass, stateChangedStructCtor, value_actionID, value_invokeID, value_newState);

            return value;
        }
        case Events::ActionFailed::Id: {
            Events::ActionFailed::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_actionID;
            std::string value_actionIDClassName     = "java/lang/Integer";
            std::string value_actionIDCtorSignature = "(I)V";
            jint jnivalue_actionID                  = static_cast<jint>(cppValue.actionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_actionIDClassName.c_str(), value_actionIDCtorSignature.c_str(), jnivalue_actionID, value_actionID);

            jobject value_invokeID;
            std::string value_invokeIDClassName     = "java/lang/Long";
            std::string value_invokeIDCtorSignature = "(J)V";
            jlong jnivalue_invokeID                 = static_cast<jlong>(cppValue.invokeID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_invokeIDClassName.c_str(), value_invokeIDCtorSignature.c_str(), jnivalue_invokeID, value_invokeID);

            jobject value_newState;
            std::string value_newStateClassName     = "java/lang/Integer";
            std::string value_newStateCtorSignature = "(I)V";
            jint jnivalue_newState                  = static_cast<jint>(cppValue.newState);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_newStateClassName.c_str(), value_newStateCtorSignature.c_str(), jnivalue_newState, value_newState);

            jobject value_error;
            std::string value_errorClassName     = "java/lang/Integer";
            std::string value_errorCtorSignature = "(I)V";
            jint jnivalue_error                  = static_cast<jint>(cppValue.error);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_errorClassName.c_str(), value_errorCtorSignature.c_str(), jnivalue_error, value_error);

            jclass actionFailedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ActionsClusterActionFailedEvent", actionFailedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ActionsClusterActionFailedEvent");
                return nullptr;
            }

            jmethodID actionFailedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, actionFailedStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Integer;)V", &actionFailedStructCtor);
            if (err != CHIP_NO_ERROR || actionFailedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ActionsClusterActionFailedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(actionFailedStructClass, actionFailedStructCtor, value_actionID, value_invokeID,
                                           value_newState, value_error);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::BasicInformation::Id: {
        using namespace app::Clusters::BasicInformation;
        switch (aPath.mEventId)
        {
        case Events::StartUp::Id: {
            Events::StartUp::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_softwareVersion;
            std::string value_softwareVersionClassName     = "java/lang/Long";
            std::string value_softwareVersionCtorSignature = "(J)V";
            jlong jnivalue_softwareVersion                 = static_cast<jlong>(cppValue.softwareVersion);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_softwareVersionClassName.c_str(), value_softwareVersionCtorSignature.c_str(), jnivalue_softwareVersion,
                value_softwareVersion);

            jclass startUpStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BasicInformationClusterStartUpEvent", startUpStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BasicInformationClusterStartUpEvent");
                return nullptr;
            }

            jmethodID startUpStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, startUpStructClass, "<init>", "(Ljava/lang/Long;)V",
                                                                &startUpStructCtor);
            if (err != CHIP_NO_ERROR || startUpStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$BasicInformationClusterStartUpEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(startUpStructClass, startUpStructCtor, value_softwareVersion);

            return value;
        }
        case Events::ShutDown::Id: {
            Events::ShutDown::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass shutDownStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BasicInformationClusterShutDownEvent", shutDownStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BasicInformationClusterShutDownEvent");
                return nullptr;
            }

            jmethodID shutDownStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, shutDownStructClass, "<init>", "()V", &shutDownStructCtor);
            if (err != CHIP_NO_ERROR || shutDownStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$BasicInformationClusterShutDownEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(shutDownStructClass, shutDownStructCtor);

            return value;
        }
        case Events::Leave::Id: {
            Events::Leave::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass leaveStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BasicInformationClusterLeaveEvent", leaveStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BasicInformationClusterLeaveEvent");
                return nullptr;
            }

            jmethodID leaveStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, leaveStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &leaveStructCtor);
            if (err != CHIP_NO_ERROR || leaveStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$BasicInformationClusterLeaveEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(leaveStructClass, leaveStructCtor, value_fabricIndex);

            return value;
        }
        case Events::ReachableChanged::Id: {
            Events::ReachableChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_reachableNewValue;
            std::string value_reachableNewValueClassName     = "java/lang/Boolean";
            std::string value_reachableNewValueCtorSignature = "(Z)V";
            jboolean jnivalue_reachableNewValue              = static_cast<jboolean>(cppValue.reachableNewValue);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_reachableNewValueClassName.c_str(), value_reachableNewValueCtorSignature.c_str(), jnivalue_reachableNewValue,
                value_reachableNewValue);

            jclass reachableChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BasicInformationClusterReachableChangedEvent",
                reachableChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BasicInformationClusterReachableChangedEvent");
                return nullptr;
            }

            jmethodID reachableChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, reachableChangedStructClass, "<init>",
                                                                "(Ljava/lang/Boolean;)V", &reachableChangedStructCtor);
            if (err != CHIP_NO_ERROR || reachableChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$BasicInformationClusterReachableChangedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(reachableChangedStructClass, reachableChangedStructCtor, value_reachableNewValue);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::OtaSoftwareUpdateProvider::Id: {
        using namespace app::Clusters::OtaSoftwareUpdateProvider;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::OtaSoftwareUpdateRequestor::Id: {
        using namespace app::Clusters::OtaSoftwareUpdateRequestor;
        switch (aPath.mEventId)
        {
        case Events::StateTransition::Id: {
            Events::StateTransition::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousState;
            std::string value_previousStateClassName     = "java/lang/Integer";
            std::string value_previousStateCtorSignature = "(I)V";
            jint jnivalue_previousState                  = static_cast<jint>(cppValue.previousState);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_previousStateClassName.c_str(), value_previousStateCtorSignature.c_str(), jnivalue_previousState,
                value_previousState);

            jobject value_newState;
            std::string value_newStateClassName     = "java/lang/Integer";
            std::string value_newStateCtorSignature = "(I)V";
            jint jnivalue_newState                  = static_cast<jint>(cppValue.newState);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_newStateClassName.c_str(), value_newStateCtorSignature.c_str(), jnivalue_newState, value_newState);

            jobject value_reason;
            std::string value_reasonClassName     = "java/lang/Integer";
            std::string value_reasonCtorSignature = "(I)V";
            jint jnivalue_reason                  = static_cast<jint>(cppValue.reason);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_reasonClassName.c_str(), value_reasonCtorSignature.c_str(), jnivalue_reason, value_reason);

            jobject value_targetSoftwareVersion;
            if (cppValue.targetSoftwareVersion.IsNull())
            {
                value_targetSoftwareVersion = nullptr;
            }
            else
            {
                std::string value_targetSoftwareVersionClassName     = "java/lang/Long";
                std::string value_targetSoftwareVersionCtorSignature = "(J)V";
                jlong jnivalue_targetSoftwareVersion                 = static_cast<jlong>(cppValue.targetSoftwareVersion.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_targetSoftwareVersionClassName.c_str(), value_targetSoftwareVersionCtorSignature.c_str(),
                    jnivalue_targetSoftwareVersion, value_targetSoftwareVersion);
            }

            jclass stateTransitionStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$OtaSoftwareUpdateRequestorClusterStateTransitionEvent",
                stateTransitionStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$OtaSoftwareUpdateRequestorClusterStateTransitionEvent");
                return nullptr;
            }

            jmethodID stateTransitionStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, stateTransitionStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Long;)V", &stateTransitionStructCtor);
            if (err != CHIP_NO_ERROR || stateTransitionStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$OtaSoftwareUpdateRequestorClusterStateTransitionEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(stateTransitionStructClass, stateTransitionStructCtor, value_previousState,
                                           value_newState, value_reason, value_targetSoftwareVersion);

            return value;
        }
        case Events::VersionApplied::Id: {
            Events::VersionApplied::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_softwareVersion;
            std::string value_softwareVersionClassName     = "java/lang/Long";
            std::string value_softwareVersionCtorSignature = "(J)V";
            jlong jnivalue_softwareVersion                 = static_cast<jlong>(cppValue.softwareVersion);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_softwareVersionClassName.c_str(), value_softwareVersionCtorSignature.c_str(), jnivalue_softwareVersion,
                value_softwareVersion);

            jobject value_productID;
            std::string value_productIDClassName     = "java/lang/Integer";
            std::string value_productIDCtorSignature = "(I)V";
            jint jnivalue_productID                  = static_cast<jint>(cppValue.productID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_productIDClassName.c_str(), value_productIDCtorSignature.c_str(), jnivalue_productID, value_productID);

            jclass versionAppliedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$OtaSoftwareUpdateRequestorClusterVersionAppliedEvent",
                versionAppliedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$OtaSoftwareUpdateRequestorClusterVersionAppliedEvent");
                return nullptr;
            }

            jmethodID versionAppliedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, versionAppliedStructClass, "<init>", "(Ljava/lang/Long;Ljava/lang/Integer;)V", &versionAppliedStructCtor);
            if (err != CHIP_NO_ERROR || versionAppliedStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$OtaSoftwareUpdateRequestorClusterVersionAppliedEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(versionAppliedStructClass, versionAppliedStructCtor, value_softwareVersion, value_productID);

            return value;
        }
        case Events::DownloadError::Id: {
            Events::DownloadError::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_softwareVersion;
            std::string value_softwareVersionClassName     = "java/lang/Long";
            std::string value_softwareVersionCtorSignature = "(J)V";
            jlong jnivalue_softwareVersion                 = static_cast<jlong>(cppValue.softwareVersion);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_softwareVersionClassName.c_str(), value_softwareVersionCtorSignature.c_str(), jnivalue_softwareVersion,
                value_softwareVersion);

            jobject value_bytesDownloaded;
            std::string value_bytesDownloadedClassName     = "java/lang/Long";
            std::string value_bytesDownloadedCtorSignature = "(J)V";
            jlong jnivalue_bytesDownloaded                 = static_cast<jlong>(cppValue.bytesDownloaded);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_bytesDownloadedClassName.c_str(), value_bytesDownloadedCtorSignature.c_str(), jnivalue_bytesDownloaded,
                value_bytesDownloaded);

            jobject value_progressPercent;
            if (cppValue.progressPercent.IsNull())
            {
                value_progressPercent = nullptr;
            }
            else
            {
                std::string value_progressPercentClassName     = "java/lang/Integer";
                std::string value_progressPercentCtorSignature = "(I)V";
                jint jnivalue_progressPercent                  = static_cast<jint>(cppValue.progressPercent.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_progressPercentClassName.c_str(), value_progressPercentCtorSignature.c_str(), jnivalue_progressPercent,
                    value_progressPercent);
            }

            jobject value_platformCode;
            if (cppValue.platformCode.IsNull())
            {
                value_platformCode = nullptr;
            }
            else
            {
                std::string value_platformCodeClassName     = "java/lang/Long";
                std::string value_platformCodeCtorSignature = "(J)V";
                jlong jnivalue_platformCode                 = static_cast<jlong>(cppValue.platformCode.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_platformCodeClassName.c_str(), value_platformCodeCtorSignature.c_str(), jnivalue_platformCode,
                    value_platformCode);
            }

            jclass downloadErrorStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$OtaSoftwareUpdateRequestorClusterDownloadErrorEvent",
                downloadErrorStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$OtaSoftwareUpdateRequestorClusterDownloadErrorEvent");
                return nullptr;
            }

            jmethodID downloadErrorStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, downloadErrorStructClass, "<init>", "(Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Long;)V",
                &downloadErrorStructCtor);
            if (err != CHIP_NO_ERROR || downloadErrorStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$OtaSoftwareUpdateRequestorClusterDownloadErrorEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(downloadErrorStructClass, downloadErrorStructCtor, value_softwareVersion,
                                           value_bytesDownloaded, value_progressPercent, value_platformCode);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::LocalizationConfiguration::Id: {
        using namespace app::Clusters::LocalizationConfiguration;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TimeFormatLocalization::Id: {
        using namespace app::Clusters::TimeFormatLocalization;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::UnitLocalization::Id: {
        using namespace app::Clusters::UnitLocalization;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::PowerSourceConfiguration::Id: {
        using namespace app::Clusters::PowerSourceConfiguration;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::PowerSource::Id: {
        using namespace app::Clusters::PowerSource;
        switch (aPath.mEventId)
        {
        case Events::WiredFaultChange::Id: {
            Events::WiredFaultChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_current;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_current);

            auto iter_value_current_0 = cppValue.current.begin();
            while (iter_value_current_0.Next())
            {
                auto & entry_0 = iter_value_current_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_current, newElement_0);
            }

            jobject value_previous;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_previous);

            auto iter_value_previous_0 = cppValue.previous.begin();
            while (iter_value_previous_0.Next())
            {
                auto & entry_0 = iter_value_previous_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_previous, newElement_0);
            }

            jclass wiredFaultChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PowerSourceClusterWiredFaultChangeEvent", wiredFaultChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PowerSourceClusterWiredFaultChangeEvent");
                return nullptr;
            }

            jmethodID wiredFaultChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, wiredFaultChangeStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/util/ArrayList;)V",
                                                                &wiredFaultChangeStructCtor);
            if (err != CHIP_NO_ERROR || wiredFaultChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$PowerSourceClusterWiredFaultChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(wiredFaultChangeStructClass, wiredFaultChangeStructCtor, value_current, value_previous);

            return value;
        }
        case Events::BatFaultChange::Id: {
            Events::BatFaultChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_current;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_current);

            auto iter_value_current_0 = cppValue.current.begin();
            while (iter_value_current_0.Next())
            {
                auto & entry_0 = iter_value_current_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_current, newElement_0);
            }

            jobject value_previous;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_previous);

            auto iter_value_previous_0 = cppValue.previous.begin();
            while (iter_value_previous_0.Next())
            {
                auto & entry_0 = iter_value_previous_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_previous, newElement_0);
            }

            jclass batFaultChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PowerSourceClusterBatFaultChangeEvent", batFaultChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PowerSourceClusterBatFaultChangeEvent");
                return nullptr;
            }

            jmethodID batFaultChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, batFaultChangeStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/util/ArrayList;)V",
                                                                &batFaultChangeStructCtor);
            if (err != CHIP_NO_ERROR || batFaultChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$PowerSourceClusterBatFaultChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(batFaultChangeStructClass, batFaultChangeStructCtor, value_current, value_previous);

            return value;
        }
        case Events::BatChargeFaultChange::Id: {
            Events::BatChargeFaultChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_current;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_current);

            auto iter_value_current_0 = cppValue.current.begin();
            while (iter_value_current_0.Next())
            {
                auto & entry_0 = iter_value_current_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_current, newElement_0);
            }

            jobject value_previous;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_previous);

            auto iter_value_previous_0 = cppValue.previous.begin();
            while (iter_value_previous_0.Next())
            {
                auto & entry_0 = iter_value_previous_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_previous, newElement_0);
            }

            jclass batChargeFaultChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PowerSourceClusterBatChargeFaultChangeEvent",
                batChargeFaultChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PowerSourceClusterBatChargeFaultChangeEvent");
                return nullptr;
            }

            jmethodID batChargeFaultChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, batChargeFaultChangeStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/util/ArrayList;)V",
                                                                &batChargeFaultChangeStructCtor);
            if (err != CHIP_NO_ERROR || batChargeFaultChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$PowerSourceClusterBatChargeFaultChangeEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(batChargeFaultChangeStructClass, batChargeFaultChangeStructCtor, value_current, value_previous);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::GeneralCommissioning::Id: {
        using namespace app::Clusters::GeneralCommissioning;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::NetworkCommissioning::Id: {
        using namespace app::Clusters::NetworkCommissioning;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::DiagnosticLogs::Id: {
        using namespace app::Clusters::DiagnosticLogs;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::GeneralDiagnostics::Id: {
        using namespace app::Clusters::GeneralDiagnostics;
        switch (aPath.mEventId)
        {
        case Events::HardwareFaultChange::Id: {
            Events::HardwareFaultChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_current;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_current);

            auto iter_value_current_0 = cppValue.current.begin();
            while (iter_value_current_0.Next())
            {
                auto & entry_0 = iter_value_current_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_current, newElement_0);
            }

            jobject value_previous;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_previous);

            auto iter_value_previous_0 = cppValue.previous.begin();
            while (iter_value_previous_0.Next())
            {
                auto & entry_0 = iter_value_previous_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_previous, newElement_0);
            }

            jclass hardwareFaultChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$GeneralDiagnosticsClusterHardwareFaultChangeEvent",
                hardwareFaultChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$GeneralDiagnosticsClusterHardwareFaultChangeEvent");
                return nullptr;
            }

            jmethodID hardwareFaultChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, hardwareFaultChangeStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/util/ArrayList;)V",
                                                                &hardwareFaultChangeStructCtor);
            if (err != CHIP_NO_ERROR || hardwareFaultChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$GeneralDiagnosticsClusterHardwareFaultChangeEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(hardwareFaultChangeStructClass, hardwareFaultChangeStructCtor, value_current, value_previous);

            return value;
        }
        case Events::RadioFaultChange::Id: {
            Events::RadioFaultChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_current;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_current);

            auto iter_value_current_0 = cppValue.current.begin();
            while (iter_value_current_0.Next())
            {
                auto & entry_0 = iter_value_current_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_current, newElement_0);
            }

            jobject value_previous;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_previous);

            auto iter_value_previous_0 = cppValue.previous.begin();
            while (iter_value_previous_0.Next())
            {
                auto & entry_0 = iter_value_previous_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_previous, newElement_0);
            }

            jclass radioFaultChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$GeneralDiagnosticsClusterRadioFaultChangeEvent",
                radioFaultChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$GeneralDiagnosticsClusterRadioFaultChangeEvent");
                return nullptr;
            }

            jmethodID radioFaultChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, radioFaultChangeStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/util/ArrayList;)V",
                                                                &radioFaultChangeStructCtor);
            if (err != CHIP_NO_ERROR || radioFaultChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$GeneralDiagnosticsClusterRadioFaultChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(radioFaultChangeStructClass, radioFaultChangeStructCtor, value_current, value_previous);

            return value;
        }
        case Events::NetworkFaultChange::Id: {
            Events::NetworkFaultChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_current;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_current);

            auto iter_value_current_0 = cppValue.current.begin();
            while (iter_value_current_0.Next())
            {
                auto & entry_0 = iter_value_current_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_current, newElement_0);
            }

            jobject value_previous;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_previous);

            auto iter_value_previous_0 = cppValue.previous.begin();
            while (iter_value_previous_0.Next())
            {
                auto & entry_0 = iter_value_previous_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_previous, newElement_0);
            }

            jclass networkFaultChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$GeneralDiagnosticsClusterNetworkFaultChangeEvent",
                networkFaultChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$GeneralDiagnosticsClusterNetworkFaultChangeEvent");
                return nullptr;
            }

            jmethodID networkFaultChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, networkFaultChangeStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/util/ArrayList;)V",
                                                                &networkFaultChangeStructCtor);
            if (err != CHIP_NO_ERROR || networkFaultChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$GeneralDiagnosticsClusterNetworkFaultChangeEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(networkFaultChangeStructClass, networkFaultChangeStructCtor, value_current, value_previous);

            return value;
        }
        case Events::BootReason::Id: {
            Events::BootReason::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_bootReason;
            std::string value_bootReasonClassName     = "java/lang/Integer";
            std::string value_bootReasonCtorSignature = "(I)V";
            jint jnivalue_bootReason                  = static_cast<jint>(cppValue.bootReason);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_bootReasonClassName.c_str(), value_bootReasonCtorSignature.c_str(), jnivalue_bootReason, value_bootReason);

            jclass bootReasonStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$GeneralDiagnosticsClusterBootReasonEvent", bootReasonStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$GeneralDiagnosticsClusterBootReasonEvent");
                return nullptr;
            }

            jmethodID bootReasonStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, bootReasonStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &bootReasonStructCtor);
            if (err != CHIP_NO_ERROR || bootReasonStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$GeneralDiagnosticsClusterBootReasonEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(bootReasonStructClass, bootReasonStructCtor, value_bootReason);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::SoftwareDiagnostics::Id: {
        using namespace app::Clusters::SoftwareDiagnostics;
        switch (aPath.mEventId)
        {
        case Events::SoftwareFault::Id: {
            Events::SoftwareFault::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_id;
            std::string value_idClassName     = "java/lang/Long";
            std::string value_idCtorSignature = "(J)V";
            jlong jnivalue_id                 = static_cast<jlong>(cppValue.id);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_idClassName.c_str(), value_idCtorSignature.c_str(), jnivalue_id, value_id);

            jobject value_name;
            if (!cppValue.name.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_name);
            }
            else
            {
                jobject value_nameInsideOptional;
                LogErrorOnFailure(
                    chip::JniReferences::GetInstance().CharToStringUTF(cppValue.name.Value(), value_nameInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_nameInsideOptional, value_name);
            }

            jobject value_faultRecording;
            if (!cppValue.faultRecording.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_faultRecording);
            }
            else
            {
                jobject value_faultRecordingInsideOptional;
                jbyteArray value_faultRecordingInsideOptionalByteArray =
                    env->NewByteArray(static_cast<jsize>(cppValue.faultRecording.Value().size()));
                env->SetByteArrayRegion(value_faultRecordingInsideOptionalByteArray, 0,
                                        static_cast<jsize>(cppValue.faultRecording.Value().size()),
                                        reinterpret_cast<const jbyte *>(cppValue.faultRecording.Value().data()));
                value_faultRecordingInsideOptional = value_faultRecordingInsideOptionalByteArray;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_faultRecordingInsideOptional,
                                                                                           value_faultRecording);
            }

            jclass softwareFaultStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SoftwareDiagnosticsClusterSoftwareFaultEvent",
                softwareFaultStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SoftwareDiagnosticsClusterSoftwareFaultEvent");
                return nullptr;
            }

            jmethodID softwareFaultStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, softwareFaultStructClass, "<init>",
                                                                "(Ljava/lang/Long;Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &softwareFaultStructCtor);
            if (err != CHIP_NO_ERROR || softwareFaultStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SoftwareDiagnosticsClusterSoftwareFaultEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(softwareFaultStructClass, softwareFaultStructCtor, value_id, value_name, value_faultRecording);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ThreadNetworkDiagnostics::Id: {
        using namespace app::Clusters::ThreadNetworkDiagnostics;
        switch (aPath.mEventId)
        {
        case Events::ConnectionStatus::Id: {
            Events::ConnectionStatus::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_connectionStatus;
            std::string value_connectionStatusClassName     = "java/lang/Integer";
            std::string value_connectionStatusCtorSignature = "(I)V";
            jint jnivalue_connectionStatus                  = static_cast<jint>(cppValue.connectionStatus);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_connectionStatusClassName.c_str(), value_connectionStatusCtorSignature.c_str(), jnivalue_connectionStatus,
                value_connectionStatus);

            jclass connectionStatusStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThreadNetworkDiagnosticsClusterConnectionStatusEvent",
                connectionStatusStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThreadNetworkDiagnosticsClusterConnectionStatusEvent");
                return nullptr;
            }

            jmethodID connectionStatusStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, connectionStatusStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &connectionStatusStructCtor);
            if (err != CHIP_NO_ERROR || connectionStatusStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$ThreadNetworkDiagnosticsClusterConnectionStatusEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(connectionStatusStructClass, connectionStatusStructCtor, value_connectionStatus);

            return value;
        }
        case Events::NetworkFaultChange::Id: {
            Events::NetworkFaultChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_current;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_current);

            auto iter_value_current_0 = cppValue.current.begin();
            while (iter_value_current_0.Next())
            {
                auto & entry_0 = iter_value_current_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_current, newElement_0);
            }

            jobject value_previous;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_previous);

            auto iter_value_previous_0 = cppValue.previous.begin();
            while (iter_value_previous_0.Next())
            {
                auto & entry_0 = iter_value_previous_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_previous, newElement_0);
            }

            jclass networkFaultChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThreadNetworkDiagnosticsClusterNetworkFaultChangeEvent",
                networkFaultChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThreadNetworkDiagnosticsClusterNetworkFaultChangeEvent");
                return nullptr;
            }

            jmethodID networkFaultChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, networkFaultChangeStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/util/ArrayList;)V",
                                                                &networkFaultChangeStructCtor);
            if (err != CHIP_NO_ERROR || networkFaultChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$ThreadNetworkDiagnosticsClusterNetworkFaultChangeEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(networkFaultChangeStructClass, networkFaultChangeStructCtor, value_current, value_previous);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::WiFiNetworkDiagnostics::Id: {
        using namespace app::Clusters::WiFiNetworkDiagnostics;
        switch (aPath.mEventId)
        {
        case Events::Disconnection::Id: {
            Events::Disconnection::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_reasonCode;
            std::string value_reasonCodeClassName     = "java/lang/Integer";
            std::string value_reasonCodeCtorSignature = "(I)V";
            jint jnivalue_reasonCode                  = static_cast<jint>(cppValue.reasonCode);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_reasonCodeClassName.c_str(), value_reasonCodeCtorSignature.c_str(), jnivalue_reasonCode, value_reasonCode);

            jclass disconnectionStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$WiFiNetworkDiagnosticsClusterDisconnectionEvent",
                disconnectionStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$WiFiNetworkDiagnosticsClusterDisconnectionEvent");
                return nullptr;
            }

            jmethodID disconnectionStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, disconnectionStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &disconnectionStructCtor);
            if (err != CHIP_NO_ERROR || disconnectionStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$WiFiNetworkDiagnosticsClusterDisconnectionEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(disconnectionStructClass, disconnectionStructCtor, value_reasonCode);

            return value;
        }
        case Events::AssociationFailure::Id: {
            Events::AssociationFailure::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_associationFailureCause;
            std::string value_associationFailureCauseClassName     = "java/lang/Integer";
            std::string value_associationFailureCauseCtorSignature = "(I)V";
            jint jnivalue_associationFailureCause                  = static_cast<jint>(cppValue.associationFailureCause);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_associationFailureCauseClassName.c_str(), value_associationFailureCauseCtorSignature.c_str(),
                jnivalue_associationFailureCause, value_associationFailureCause);

            jobject value_status;
            std::string value_statusClassName     = "java/lang/Integer";
            std::string value_statusCtorSignature = "(I)V";
            jint jnivalue_status                  = static_cast<jint>(cppValue.status);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_statusClassName.c_str(), value_statusCtorSignature.c_str(), jnivalue_status, value_status);

            jclass associationFailureStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$WiFiNetworkDiagnosticsClusterAssociationFailureEvent",
                associationFailureStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$WiFiNetworkDiagnosticsClusterAssociationFailureEvent");
                return nullptr;
            }

            jmethodID associationFailureStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, associationFailureStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/lang/Integer;)V",
                                                                &associationFailureStructCtor);
            if (err != CHIP_NO_ERROR || associationFailureStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$WiFiNetworkDiagnosticsClusterAssociationFailureEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(associationFailureStructClass, associationFailureStructCtor,
                                           value_associationFailureCause, value_status);

            return value;
        }
        case Events::ConnectionStatus::Id: {
            Events::ConnectionStatus::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_connectionStatus;
            std::string value_connectionStatusClassName     = "java/lang/Integer";
            std::string value_connectionStatusCtorSignature = "(I)V";
            jint jnivalue_connectionStatus                  = static_cast<jint>(cppValue.connectionStatus);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_connectionStatusClassName.c_str(), value_connectionStatusCtorSignature.c_str(), jnivalue_connectionStatus,
                value_connectionStatus);

            jclass connectionStatusStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$WiFiNetworkDiagnosticsClusterConnectionStatusEvent",
                connectionStatusStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$WiFiNetworkDiagnosticsClusterConnectionStatusEvent");
                return nullptr;
            }

            jmethodID connectionStatusStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, connectionStatusStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &connectionStatusStructCtor);
            if (err != CHIP_NO_ERROR || connectionStatusStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$WiFiNetworkDiagnosticsClusterConnectionStatusEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(connectionStatusStructClass, connectionStatusStructCtor, value_connectionStatus);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::EthernetNetworkDiagnostics::Id: {
        using namespace app::Clusters::EthernetNetworkDiagnostics;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TimeSynchronization::Id: {
        using namespace app::Clusters::TimeSynchronization;
        switch (aPath.mEventId)
        {
        case Events::DSTTableEmpty::Id: {
            Events::DSTTableEmpty::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass DSTTableEmptyStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$TimeSynchronizationClusterDSTTableEmptyEvent",
                DSTTableEmptyStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$TimeSynchronizationClusterDSTTableEmptyEvent");
                return nullptr;
            }

            jmethodID DSTTableEmptyStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, DSTTableEmptyStructClass, "<init>", "()V",
                                                                &DSTTableEmptyStructCtor);
            if (err != CHIP_NO_ERROR || DSTTableEmptyStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$TimeSynchronizationClusterDSTTableEmptyEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(DSTTableEmptyStructClass, DSTTableEmptyStructCtor);

            return value;
        }
        case Events::DSTStatus::Id: {
            Events::DSTStatus::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_DSTOffsetActive;
            std::string value_DSTOffsetActiveClassName     = "java/lang/Boolean";
            std::string value_DSTOffsetActiveCtorSignature = "(Z)V";
            jboolean jnivalue_DSTOffsetActive              = static_cast<jboolean>(cppValue.DSTOffsetActive);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_DSTOffsetActiveClassName.c_str(), value_DSTOffsetActiveCtorSignature.c_str(), jnivalue_DSTOffsetActive,
                value_DSTOffsetActive);

            jclass DSTStatusStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$TimeSynchronizationClusterDSTStatusEvent", DSTStatusStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$TimeSynchronizationClusterDSTStatusEvent");
                return nullptr;
            }

            jmethodID DSTStatusStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, DSTStatusStructClass, "<init>", "(Ljava/lang/Boolean;)V",
                                                                &DSTStatusStructCtor);
            if (err != CHIP_NO_ERROR || DSTStatusStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$TimeSynchronizationClusterDSTStatusEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(DSTStatusStructClass, DSTStatusStructCtor, value_DSTOffsetActive);

            return value;
        }
        case Events::TimeZoneStatus::Id: {
            Events::TimeZoneStatus::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_offset;
            std::string value_offsetClassName     = "java/lang/Long";
            std::string value_offsetCtorSignature = "(J)V";
            jlong jnivalue_offset                 = static_cast<jlong>(cppValue.offset);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_offsetClassName.c_str(), value_offsetCtorSignature.c_str(), jnivalue_offset, value_offset);

            jobject value_name;
            if (!cppValue.name.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_name);
            }
            else
            {
                jobject value_nameInsideOptional;
                LogErrorOnFailure(
                    chip::JniReferences::GetInstance().CharToStringUTF(cppValue.name.Value(), value_nameInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_nameInsideOptional, value_name);
            }

            jclass timeZoneStatusStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$TimeSynchronizationClusterTimeZoneStatusEvent",
                timeZoneStatusStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$TimeSynchronizationClusterTimeZoneStatusEvent");
                return nullptr;
            }

            jmethodID timeZoneStatusStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, timeZoneStatusStructClass, "<init>", "(Ljava/lang/Long;Ljava/util/Optional;)V", &timeZoneStatusStructCtor);
            if (err != CHIP_NO_ERROR || timeZoneStatusStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$TimeSynchronizationClusterTimeZoneStatusEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(timeZoneStatusStructClass, timeZoneStatusStructCtor, value_offset, value_name);

            return value;
        }
        case Events::TimeFailure::Id: {
            Events::TimeFailure::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass timeFailureStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$TimeSynchronizationClusterTimeFailureEvent", timeFailureStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$TimeSynchronizationClusterTimeFailureEvent");
                return nullptr;
            }

            jmethodID timeFailureStructCtor;
            err =
                chip::JniReferences::GetInstance().FindMethod(env, timeFailureStructClass, "<init>", "()V", &timeFailureStructCtor);
            if (err != CHIP_NO_ERROR || timeFailureStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$TimeSynchronizationClusterTimeFailureEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(timeFailureStructClass, timeFailureStructCtor);

            return value;
        }
        case Events::MissingTrustedTimeSource::Id: {
            Events::MissingTrustedTimeSource::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass missingTrustedTimeSourceStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$TimeSynchronizationClusterMissingTrustedTimeSourceEvent",
                missingTrustedTimeSourceStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$TimeSynchronizationClusterMissingTrustedTimeSourceEvent");
                return nullptr;
            }

            jmethodID missingTrustedTimeSourceStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, missingTrustedTimeSourceStructClass, "<init>", "()V",
                                                                &missingTrustedTimeSourceStructCtor);
            if (err != CHIP_NO_ERROR || missingTrustedTimeSourceStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$TimeSynchronizationClusterMissingTrustedTimeSourceEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(missingTrustedTimeSourceStructClass, missingTrustedTimeSourceStructCtor);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::BridgedDeviceBasicInformation::Id: {
        using namespace app::Clusters::BridgedDeviceBasicInformation;
        switch (aPath.mEventId)
        {
        case Events::StartUp::Id: {
            Events::StartUp::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_softwareVersion;
            std::string value_softwareVersionClassName     = "java/lang/Long";
            std::string value_softwareVersionCtorSignature = "(J)V";
            jlong jnivalue_softwareVersion                 = static_cast<jlong>(cppValue.softwareVersion);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_softwareVersionClassName.c_str(), value_softwareVersionCtorSignature.c_str(), jnivalue_softwareVersion,
                value_softwareVersion);

            jclass startUpStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BridgedDeviceBasicInformationClusterStartUpEvent", startUpStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BridgedDeviceBasicInformationClusterStartUpEvent");
                return nullptr;
            }

            jmethodID startUpStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, startUpStructClass, "<init>", "(Ljava/lang/Long;)V",
                                                                &startUpStructCtor);
            if (err != CHIP_NO_ERROR || startUpStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$BridgedDeviceBasicInformationClusterStartUpEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(startUpStructClass, startUpStructCtor, value_softwareVersion);

            return value;
        }
        case Events::ShutDown::Id: {
            Events::ShutDown::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass shutDownStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BridgedDeviceBasicInformationClusterShutDownEvent",
                shutDownStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BridgedDeviceBasicInformationClusterShutDownEvent");
                return nullptr;
            }

            jmethodID shutDownStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, shutDownStructClass, "<init>", "()V", &shutDownStructCtor);
            if (err != CHIP_NO_ERROR || shutDownStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$BridgedDeviceBasicInformationClusterShutDownEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(shutDownStructClass, shutDownStructCtor);

            return value;
        }
        case Events::Leave::Id: {
            Events::Leave::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass leaveStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BridgedDeviceBasicInformationClusterLeaveEvent", leaveStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BridgedDeviceBasicInformationClusterLeaveEvent");
                return nullptr;
            }

            jmethodID leaveStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, leaveStructClass, "<init>", "()V", &leaveStructCtor);
            if (err != CHIP_NO_ERROR || leaveStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$BridgedDeviceBasicInformationClusterLeaveEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(leaveStructClass, leaveStructCtor);

            return value;
        }
        case Events::ReachableChanged::Id: {
            Events::ReachableChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_reachableNewValue;
            std::string value_reachableNewValueClassName     = "java/lang/Boolean";
            std::string value_reachableNewValueCtorSignature = "(Z)V";
            jboolean jnivalue_reachableNewValue              = static_cast<jboolean>(cppValue.reachableNewValue);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_reachableNewValueClassName.c_str(), value_reachableNewValueCtorSignature.c_str(), jnivalue_reachableNewValue,
                value_reachableNewValue);

            jclass reachableChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BridgedDeviceBasicInformationClusterReachableChangedEvent",
                reachableChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$BridgedDeviceBasicInformationClusterReachableChangedEvent");
                return nullptr;
            }

            jmethodID reachableChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, reachableChangedStructClass, "<init>",
                                                                "(Ljava/lang/Boolean;)V", &reachableChangedStructCtor);
            if (err != CHIP_NO_ERROR || reachableChangedStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$BridgedDeviceBasicInformationClusterReachableChangedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(reachableChangedStructClass, reachableChangedStructCtor, value_reachableNewValue);

            return value;
        }
        case Events::ActiveChanged::Id: {
            Events::ActiveChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_promisedActiveDuration;
            std::string value_promisedActiveDurationClassName     = "java/lang/Long";
            std::string value_promisedActiveDurationCtorSignature = "(J)V";
            jlong jnivalue_promisedActiveDuration                 = static_cast<jlong>(cppValue.promisedActiveDuration);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_promisedActiveDurationClassName.c_str(), value_promisedActiveDurationCtorSignature.c_str(),
                jnivalue_promisedActiveDuration, value_promisedActiveDuration);

            jclass activeChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BridgedDeviceBasicInformationClusterActiveChangedEvent",
                activeChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BridgedDeviceBasicInformationClusterActiveChangedEvent");
                return nullptr;
            }

            jmethodID activeChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, activeChangedStructClass, "<init>", "(Ljava/lang/Long;)V",
                                                                &activeChangedStructCtor);
            if (err != CHIP_NO_ERROR || activeChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$BridgedDeviceBasicInformationClusterActiveChangedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(activeChangedStructClass, activeChangedStructCtor, value_promisedActiveDuration);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Switch::Id: {
        using namespace app::Clusters::Switch;
        switch (aPath.mEventId)
        {
        case Events::SwitchLatched::Id: {
            Events::SwitchLatched::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_newPosition;
            std::string value_newPositionClassName     = "java/lang/Integer";
            std::string value_newPositionCtorSignature = "(I)V";
            jint jnivalue_newPosition                  = static_cast<jint>(cppValue.newPosition);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_newPositionClassName.c_str(), value_newPositionCtorSignature.c_str(), jnivalue_newPosition,
                value_newPosition);

            jclass switchLatchedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SwitchClusterSwitchLatchedEvent", switchLatchedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SwitchClusterSwitchLatchedEvent");
                return nullptr;
            }

            jmethodID switchLatchedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, switchLatchedStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &switchLatchedStructCtor);
            if (err != CHIP_NO_ERROR || switchLatchedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SwitchClusterSwitchLatchedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(switchLatchedStructClass, switchLatchedStructCtor, value_newPosition);

            return value;
        }
        case Events::InitialPress::Id: {
            Events::InitialPress::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_newPosition;
            std::string value_newPositionClassName     = "java/lang/Integer";
            std::string value_newPositionCtorSignature = "(I)V";
            jint jnivalue_newPosition                  = static_cast<jint>(cppValue.newPosition);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_newPositionClassName.c_str(), value_newPositionCtorSignature.c_str(), jnivalue_newPosition,
                value_newPosition);

            jclass initialPressStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SwitchClusterInitialPressEvent", initialPressStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SwitchClusterInitialPressEvent");
                return nullptr;
            }

            jmethodID initialPressStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, initialPressStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &initialPressStructCtor);
            if (err != CHIP_NO_ERROR || initialPressStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SwitchClusterInitialPressEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(initialPressStructClass, initialPressStructCtor, value_newPosition);

            return value;
        }
        case Events::LongPress::Id: {
            Events::LongPress::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_newPosition;
            std::string value_newPositionClassName     = "java/lang/Integer";
            std::string value_newPositionCtorSignature = "(I)V";
            jint jnivalue_newPosition                  = static_cast<jint>(cppValue.newPosition);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_newPositionClassName.c_str(), value_newPositionCtorSignature.c_str(), jnivalue_newPosition,
                value_newPosition);

            jclass longPressStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SwitchClusterLongPressEvent", longPressStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SwitchClusterLongPressEvent");
                return nullptr;
            }

            jmethodID longPressStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, longPressStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &longPressStructCtor);
            if (err != CHIP_NO_ERROR || longPressStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SwitchClusterLongPressEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(longPressStructClass, longPressStructCtor, value_newPosition);

            return value;
        }
        case Events::ShortRelease::Id: {
            Events::ShortRelease::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousPosition;
            std::string value_previousPositionClassName     = "java/lang/Integer";
            std::string value_previousPositionCtorSignature = "(I)V";
            jint jnivalue_previousPosition                  = static_cast<jint>(cppValue.previousPosition);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_previousPositionClassName.c_str(), value_previousPositionCtorSignature.c_str(), jnivalue_previousPosition,
                value_previousPosition);

            jclass shortReleaseStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SwitchClusterShortReleaseEvent", shortReleaseStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SwitchClusterShortReleaseEvent");
                return nullptr;
            }

            jmethodID shortReleaseStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, shortReleaseStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &shortReleaseStructCtor);
            if (err != CHIP_NO_ERROR || shortReleaseStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SwitchClusterShortReleaseEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(shortReleaseStructClass, shortReleaseStructCtor, value_previousPosition);

            return value;
        }
        case Events::LongRelease::Id: {
            Events::LongRelease::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousPosition;
            std::string value_previousPositionClassName     = "java/lang/Integer";
            std::string value_previousPositionCtorSignature = "(I)V";
            jint jnivalue_previousPosition                  = static_cast<jint>(cppValue.previousPosition);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_previousPositionClassName.c_str(), value_previousPositionCtorSignature.c_str(), jnivalue_previousPosition,
                value_previousPosition);

            jclass longReleaseStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SwitchClusterLongReleaseEvent", longReleaseStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SwitchClusterLongReleaseEvent");
                return nullptr;
            }

            jmethodID longReleaseStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, longReleaseStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &longReleaseStructCtor);
            if (err != CHIP_NO_ERROR || longReleaseStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SwitchClusterLongReleaseEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(longReleaseStructClass, longReleaseStructCtor, value_previousPosition);

            return value;
        }
        case Events::MultiPressOngoing::Id: {
            Events::MultiPressOngoing::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_newPosition;
            std::string value_newPositionClassName     = "java/lang/Integer";
            std::string value_newPositionCtorSignature = "(I)V";
            jint jnivalue_newPosition                  = static_cast<jint>(cppValue.newPosition);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_newPositionClassName.c_str(), value_newPositionCtorSignature.c_str(), jnivalue_newPosition,
                value_newPosition);

            jobject value_currentNumberOfPressesCounted;
            std::string value_currentNumberOfPressesCountedClassName     = "java/lang/Integer";
            std::string value_currentNumberOfPressesCountedCtorSignature = "(I)V";
            jint jnivalue_currentNumberOfPressesCounted = static_cast<jint>(cppValue.currentNumberOfPressesCounted);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_currentNumberOfPressesCountedClassName.c_str(), value_currentNumberOfPressesCountedCtorSignature.c_str(),
                jnivalue_currentNumberOfPressesCounted, value_currentNumberOfPressesCounted);

            jclass multiPressOngoingStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SwitchClusterMultiPressOngoingEvent", multiPressOngoingStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SwitchClusterMultiPressOngoingEvent");
                return nullptr;
            }

            jmethodID multiPressOngoingStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, multiPressOngoingStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/lang/Integer;)V",
                                                                &multiPressOngoingStructCtor);
            if (err != CHIP_NO_ERROR || multiPressOngoingStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SwitchClusterMultiPressOngoingEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(multiPressOngoingStructClass, multiPressOngoingStructCtor, value_newPosition,
                                           value_currentNumberOfPressesCounted);

            return value;
        }
        case Events::MultiPressComplete::Id: {
            Events::MultiPressComplete::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousPosition;
            std::string value_previousPositionClassName     = "java/lang/Integer";
            std::string value_previousPositionCtorSignature = "(I)V";
            jint jnivalue_previousPosition                  = static_cast<jint>(cppValue.previousPosition);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_previousPositionClassName.c_str(), value_previousPositionCtorSignature.c_str(), jnivalue_previousPosition,
                value_previousPosition);

            jobject value_totalNumberOfPressesCounted;
            std::string value_totalNumberOfPressesCountedClassName     = "java/lang/Integer";
            std::string value_totalNumberOfPressesCountedCtorSignature = "(I)V";
            jint jnivalue_totalNumberOfPressesCounted                  = static_cast<jint>(cppValue.totalNumberOfPressesCounted);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_totalNumberOfPressesCountedClassName.c_str(), value_totalNumberOfPressesCountedCtorSignature.c_str(),
                jnivalue_totalNumberOfPressesCounted, value_totalNumberOfPressesCounted);

            jclass multiPressCompleteStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SwitchClusterMultiPressCompleteEvent", multiPressCompleteStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SwitchClusterMultiPressCompleteEvent");
                return nullptr;
            }

            jmethodID multiPressCompleteStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, multiPressCompleteStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/lang/Integer;)V",
                                                                &multiPressCompleteStructCtor);
            if (err != CHIP_NO_ERROR || multiPressCompleteStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SwitchClusterMultiPressCompleteEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(multiPressCompleteStructClass, multiPressCompleteStructCtor, value_previousPosition,
                                           value_totalNumberOfPressesCounted);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::AdministratorCommissioning::Id: {
        using namespace app::Clusters::AdministratorCommissioning;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::OperationalCredentials::Id: {
        using namespace app::Clusters::OperationalCredentials;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::GroupKeyManagement::Id: {
        using namespace app::Clusters::GroupKeyManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::FixedLabel::Id: {
        using namespace app::Clusters::FixedLabel;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::UserLabel::Id: {
        using namespace app::Clusters::UserLabel;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ProxyConfiguration::Id: {
        using namespace app::Clusters::ProxyConfiguration;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ProxyDiscovery::Id: {
        using namespace app::Clusters::ProxyDiscovery;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ProxyValid::Id: {
        using namespace app::Clusters::ProxyValid;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::BooleanState::Id: {
        using namespace app::Clusters::BooleanState;
        switch (aPath.mEventId)
        {
        case Events::StateChange::Id: {
            Events::StateChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_stateValue;
            std::string value_stateValueClassName     = "java/lang/Boolean";
            std::string value_stateValueCtorSignature = "(Z)V";
            jboolean jnivalue_stateValue              = static_cast<jboolean>(cppValue.stateValue);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_stateValueClassName.c_str(), value_stateValueCtorSignature.c_str(), jnivalue_stateValue, value_stateValue);

            jclass stateChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BooleanStateClusterStateChangeEvent", stateChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BooleanStateClusterStateChangeEvent");
                return nullptr;
            }

            jmethodID stateChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, stateChangeStructClass, "<init>", "(Ljava/lang/Boolean;)V",
                                                                &stateChangeStructCtor);
            if (err != CHIP_NO_ERROR || stateChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$BooleanStateClusterStateChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(stateChangeStructClass, stateChangeStructCtor, value_stateValue);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::IcdManagement::Id: {
        using namespace app::Clusters::IcdManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::OvenCavityOperationalState::Id: {
        using namespace app::Clusters::OvenCavityOperationalState;
        switch (aPath.mEventId)
        {
        case Events::OperationalError::Id: {
            Events::OperationalError::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_errorState;
            jobject value_errorState_errorStateID;
            std::string value_errorState_errorStateIDClassName     = "java/lang/Integer";
            std::string value_errorState_errorStateIDCtorSignature = "(I)V";
            jint jnivalue_errorState_errorStateID                  = static_cast<jint>(cppValue.errorState.errorStateID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_errorState_errorStateIDClassName.c_str(), value_errorState_errorStateIDCtorSignature.c_str(),
                jnivalue_errorState_errorStateID, value_errorState_errorStateID);
            jobject value_errorState_errorStateLabel;
            if (!cppValue.errorState.errorStateLabel.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_errorState_errorStateLabel);
            }
            else
            {
                jobject value_errorState_errorStateLabelInsideOptional;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                    cppValue.errorState.errorStateLabel.Value(), value_errorState_errorStateLabelInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_errorState_errorStateLabelInsideOptional, value_errorState_errorStateLabel);
            }
            jobject value_errorState_errorStateDetails;
            if (!cppValue.errorState.errorStateDetails.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_errorState_errorStateDetails);
            }
            else
            {
                jobject value_errorState_errorStateDetailsInsideOptional;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                    cppValue.errorState.errorStateDetails.Value(), value_errorState_errorStateDetailsInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_errorState_errorStateDetailsInsideOptional, value_errorState_errorStateDetails);
            }

            {
                jclass errorStateStructStructClass_0;
                err = chip::JniReferences::GetInstance().GetLocalClassRef(
                    env, "chip/devicecontroller/ChipStructs$OvenCavityOperationalStateClusterErrorStateStruct",
                    errorStateStructStructClass_0);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(Zcl, "Could not find class ChipStructs$OvenCavityOperationalStateClusterErrorStateStruct");
                    return nullptr;
                }

                jmethodID errorStateStructStructCtor_0;
                err = chip::JniReferences::GetInstance().FindMethod(
                    env, errorStateStructStructClass_0, "<init>", "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V",
                    &errorStateStructStructCtor_0);
                if (err != CHIP_NO_ERROR || errorStateStructStructCtor_0 == nullptr)
                {
                    ChipLogError(Zcl, "Could not find ChipStructs$OvenCavityOperationalStateClusterErrorStateStruct constructor");
                    return nullptr;
                }

                value_errorState =
                    env->NewObject(errorStateStructStructClass_0, errorStateStructStructCtor_0, value_errorState_errorStateID,
                                   value_errorState_errorStateLabel, value_errorState_errorStateDetails);
            }

            jclass operationalErrorStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$OvenCavityOperationalStateClusterOperationalErrorEvent",
                operationalErrorStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$OvenCavityOperationalStateClusterOperationalErrorEvent");
                return nullptr;
            }

            jmethodID operationalErrorStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, operationalErrorStructClass, "<init>",
                "(Lchip/devicecontroller/ChipStructs$OvenCavityOperationalStateClusterErrorStateStruct;)V",
                &operationalErrorStructCtor);
            if (err != CHIP_NO_ERROR || operationalErrorStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$OvenCavityOperationalStateClusterOperationalErrorEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(operationalErrorStructClass, operationalErrorStructCtor, value_errorState);

            return value;
        }
        case Events::OperationCompletion::Id: {
            Events::OperationCompletion::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_completionErrorCode;
            std::string value_completionErrorCodeClassName     = "java/lang/Integer";
            std::string value_completionErrorCodeCtorSignature = "(I)V";
            jint jnivalue_completionErrorCode                  = static_cast<jint>(cppValue.completionErrorCode);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_completionErrorCodeClassName.c_str(), value_completionErrorCodeCtorSignature.c_str(),
                jnivalue_completionErrorCode, value_completionErrorCode);

            jobject value_totalOperationalTime;
            if (!cppValue.totalOperationalTime.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_totalOperationalTime);
            }
            else
            {
                jobject value_totalOperationalTimeInsideOptional;
                if (cppValue.totalOperationalTime.Value().IsNull())
                {
                    value_totalOperationalTimeInsideOptional = nullptr;
                }
                else
                {
                    std::string value_totalOperationalTimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_totalOperationalTimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_totalOperationalTimeInsideOptional =
                        static_cast<jlong>(cppValue.totalOperationalTime.Value().Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_totalOperationalTimeInsideOptionalClassName.c_str(),
                        value_totalOperationalTimeInsideOptionalCtorSignature.c_str(), jnivalue_totalOperationalTimeInsideOptional,
                        value_totalOperationalTimeInsideOptional);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_totalOperationalTimeInsideOptional,
                                                                                           value_totalOperationalTime);
            }

            jobject value_pausedTime;
            if (!cppValue.pausedTime.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_pausedTime);
            }
            else
            {
                jobject value_pausedTimeInsideOptional;
                if (cppValue.pausedTime.Value().IsNull())
                {
                    value_pausedTimeInsideOptional = nullptr;
                }
                else
                {
                    std::string value_pausedTimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_pausedTimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_pausedTimeInsideOptional = static_cast<jlong>(cppValue.pausedTime.Value().Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_pausedTimeInsideOptionalClassName.c_str(), value_pausedTimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_pausedTimeInsideOptional, value_pausedTimeInsideOptional);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_pausedTimeInsideOptional,
                                                                                           value_pausedTime);
            }

            jclass operationCompletionStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$OvenCavityOperationalStateClusterOperationCompletionEvent",
                operationCompletionStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$OvenCavityOperationalStateClusterOperationCompletionEvent");
                return nullptr;
            }

            jmethodID operationCompletionStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, operationCompletionStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &operationCompletionStructCtor);
            if (err != CHIP_NO_ERROR || operationCompletionStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$OvenCavityOperationalStateClusterOperationCompletionEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(operationCompletionStructClass, operationCompletionStructCtor, value_completionErrorCode,
                                           value_totalOperationalTime, value_pausedTime);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::OvenMode::Id: {
        using namespace app::Clusters::OvenMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::LaundryDryerControls::Id: {
        using namespace app::Clusters::LaundryDryerControls;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TemperatureControlledCabinetTopology::Id: {
        using namespace app::Clusters::TemperatureControlledCabinetTopology;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ModeSelect::Id: {
        using namespace app::Clusters::ModeSelect;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::LaundryWasherMode::Id: {
        using namespace app::Clusters::LaundryWasherMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::RefrigeratorAndTemperatureControlledCabinetMode::Id: {
        using namespace app::Clusters::RefrigeratorAndTemperatureControlledCabinetMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::LaundryWasherControls::Id: {
        using namespace app::Clusters::LaundryWasherControls;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::RvcRunMode::Id: {
        using namespace app::Clusters::RvcRunMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::RvcCleanMode::Id: {
        using namespace app::Clusters::RvcCleanMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TemperatureControl::Id: {
        using namespace app::Clusters::TemperatureControl;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::RefrigeratorAlarm::Id: {
        using namespace app::Clusters::RefrigeratorAlarm;
        switch (aPath.mEventId)
        {
        case Events::Notify::Id: {
            Events::Notify::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_active;
            std::string value_activeClassName     = "java/lang/Long";
            std::string value_activeCtorSignature = "(J)V";
            jlong jnivalue_active                 = static_cast<jlong>(cppValue.active.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_activeClassName.c_str(), value_activeCtorSignature.c_str(), jnivalue_active, value_active);

            jobject value_inactive;
            std::string value_inactiveClassName     = "java/lang/Long";
            std::string value_inactiveCtorSignature = "(J)V";
            jlong jnivalue_inactive                 = static_cast<jlong>(cppValue.inactive.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_inactiveClassName.c_str(), value_inactiveCtorSignature.c_str(), jnivalue_inactive, value_inactive);

            jobject value_state;
            std::string value_stateClassName     = "java/lang/Long";
            std::string value_stateCtorSignature = "(J)V";
            jlong jnivalue_state                 = static_cast<jlong>(cppValue.state.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_stateClassName.c_str(), value_stateCtorSignature.c_str(), jnivalue_state, value_state);

            jobject value_mask;
            std::string value_maskClassName     = "java/lang/Long";
            std::string value_maskCtorSignature = "(J)V";
            jlong jnivalue_mask                 = static_cast<jlong>(cppValue.mask.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_maskClassName.c_str(), value_maskCtorSignature.c_str(), jnivalue_mask, value_mask);

            jclass notifyStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$RefrigeratorAlarmClusterNotifyEvent", notifyStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$RefrigeratorAlarmClusterNotifyEvent");
                return nullptr;
            }

            jmethodID notifyStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, notifyStructClass, "<init>", "(Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Long;)V",
                &notifyStructCtor);
            if (err != CHIP_NO_ERROR || notifyStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$RefrigeratorAlarmClusterNotifyEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(notifyStructClass, notifyStructCtor, value_active, value_inactive, value_state, value_mask);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::DishwasherMode::Id: {
        using namespace app::Clusters::DishwasherMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::AirQuality::Id: {
        using namespace app::Clusters::AirQuality;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::SmokeCoAlarm::Id: {
        using namespace app::Clusters::SmokeCoAlarm;
        switch (aPath.mEventId)
        {
        case Events::SmokeAlarm::Id: {
            Events::SmokeAlarm::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_alarmSeverityLevel;
            std::string value_alarmSeverityLevelClassName     = "java/lang/Integer";
            std::string value_alarmSeverityLevelCtorSignature = "(I)V";
            jint jnivalue_alarmSeverityLevel                  = static_cast<jint>(cppValue.alarmSeverityLevel);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_alarmSeverityLevelClassName.c_str(), value_alarmSeverityLevelCtorSignature.c_str(),
                jnivalue_alarmSeverityLevel, value_alarmSeverityLevel);

            jclass smokeAlarmStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterSmokeAlarmEvent", smokeAlarmStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterSmokeAlarmEvent");
                return nullptr;
            }

            jmethodID smokeAlarmStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, smokeAlarmStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &smokeAlarmStructCtor);
            if (err != CHIP_NO_ERROR || smokeAlarmStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterSmokeAlarmEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(smokeAlarmStructClass, smokeAlarmStructCtor, value_alarmSeverityLevel);

            return value;
        }
        case Events::COAlarm::Id: {
            Events::COAlarm::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_alarmSeverityLevel;
            std::string value_alarmSeverityLevelClassName     = "java/lang/Integer";
            std::string value_alarmSeverityLevelCtorSignature = "(I)V";
            jint jnivalue_alarmSeverityLevel                  = static_cast<jint>(cppValue.alarmSeverityLevel);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_alarmSeverityLevelClassName.c_str(), value_alarmSeverityLevelCtorSignature.c_str(),
                jnivalue_alarmSeverityLevel, value_alarmSeverityLevel);

            jclass COAlarmStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterCOAlarmEvent", COAlarmStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterCOAlarmEvent");
                return nullptr;
            }

            jmethodID COAlarmStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, COAlarmStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &COAlarmStructCtor);
            if (err != CHIP_NO_ERROR || COAlarmStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterCOAlarmEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(COAlarmStructClass, COAlarmStructCtor, value_alarmSeverityLevel);

            return value;
        }
        case Events::LowBattery::Id: {
            Events::LowBattery::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_alarmSeverityLevel;
            std::string value_alarmSeverityLevelClassName     = "java/lang/Integer";
            std::string value_alarmSeverityLevelCtorSignature = "(I)V";
            jint jnivalue_alarmSeverityLevel                  = static_cast<jint>(cppValue.alarmSeverityLevel);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_alarmSeverityLevelClassName.c_str(), value_alarmSeverityLevelCtorSignature.c_str(),
                jnivalue_alarmSeverityLevel, value_alarmSeverityLevel);

            jclass lowBatteryStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterLowBatteryEvent", lowBatteryStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterLowBatteryEvent");
                return nullptr;
            }

            jmethodID lowBatteryStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, lowBatteryStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &lowBatteryStructCtor);
            if (err != CHIP_NO_ERROR || lowBatteryStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterLowBatteryEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(lowBatteryStructClass, lowBatteryStructCtor, value_alarmSeverityLevel);

            return value;
        }
        case Events::HardwareFault::Id: {
            Events::HardwareFault::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass hardwareFaultStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterHardwareFaultEvent", hardwareFaultStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterHardwareFaultEvent");
                return nullptr;
            }

            jmethodID hardwareFaultStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, hardwareFaultStructClass, "<init>", "()V",
                                                                &hardwareFaultStructCtor);
            if (err != CHIP_NO_ERROR || hardwareFaultStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterHardwareFaultEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(hardwareFaultStructClass, hardwareFaultStructCtor);

            return value;
        }
        case Events::EndOfService::Id: {
            Events::EndOfService::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass endOfServiceStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterEndOfServiceEvent", endOfServiceStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterEndOfServiceEvent");
                return nullptr;
            }

            jmethodID endOfServiceStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, endOfServiceStructClass, "<init>", "()V",
                                                                &endOfServiceStructCtor);
            if (err != CHIP_NO_ERROR || endOfServiceStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterEndOfServiceEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(endOfServiceStructClass, endOfServiceStructCtor);

            return value;
        }
        case Events::SelfTestComplete::Id: {
            Events::SelfTestComplete::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass selfTestCompleteStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterSelfTestCompleteEvent",
                selfTestCompleteStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterSelfTestCompleteEvent");
                return nullptr;
            }

            jmethodID selfTestCompleteStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, selfTestCompleteStructClass, "<init>", "()V",
                                                                &selfTestCompleteStructCtor);
            if (err != CHIP_NO_ERROR || selfTestCompleteStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterSelfTestCompleteEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(selfTestCompleteStructClass, selfTestCompleteStructCtor);

            return value;
        }
        case Events::AlarmMuted::Id: {
            Events::AlarmMuted::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass alarmMutedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterAlarmMutedEvent", alarmMutedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterAlarmMutedEvent");
                return nullptr;
            }

            jmethodID alarmMutedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, alarmMutedStructClass, "<init>", "()V", &alarmMutedStructCtor);
            if (err != CHIP_NO_ERROR || alarmMutedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterAlarmMutedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(alarmMutedStructClass, alarmMutedStructCtor);

            return value;
        }
        case Events::MuteEnded::Id: {
            Events::MuteEnded::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass muteEndedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterMuteEndedEvent", muteEndedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterMuteEndedEvent");
                return nullptr;
            }

            jmethodID muteEndedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, muteEndedStructClass, "<init>", "()V", &muteEndedStructCtor);
            if (err != CHIP_NO_ERROR || muteEndedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterMuteEndedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(muteEndedStructClass, muteEndedStructCtor);

            return value;
        }
        case Events::InterconnectSmokeAlarm::Id: {
            Events::InterconnectSmokeAlarm::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_alarmSeverityLevel;
            std::string value_alarmSeverityLevelClassName     = "java/lang/Integer";
            std::string value_alarmSeverityLevelCtorSignature = "(I)V";
            jint jnivalue_alarmSeverityLevel                  = static_cast<jint>(cppValue.alarmSeverityLevel);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_alarmSeverityLevelClassName.c_str(), value_alarmSeverityLevelCtorSignature.c_str(),
                jnivalue_alarmSeverityLevel, value_alarmSeverityLevel);

            jclass interconnectSmokeAlarmStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterInterconnectSmokeAlarmEvent",
                interconnectSmokeAlarmStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterInterconnectSmokeAlarmEvent");
                return nullptr;
            }

            jmethodID interconnectSmokeAlarmStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, interconnectSmokeAlarmStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &interconnectSmokeAlarmStructCtor);
            if (err != CHIP_NO_ERROR || interconnectSmokeAlarmStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterInterconnectSmokeAlarmEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(interconnectSmokeAlarmStructClass, interconnectSmokeAlarmStructCtor, value_alarmSeverityLevel);

            return value;
        }
        case Events::InterconnectCOAlarm::Id: {
            Events::InterconnectCOAlarm::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_alarmSeverityLevel;
            std::string value_alarmSeverityLevelClassName     = "java/lang/Integer";
            std::string value_alarmSeverityLevelCtorSignature = "(I)V";
            jint jnivalue_alarmSeverityLevel                  = static_cast<jint>(cppValue.alarmSeverityLevel);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_alarmSeverityLevelClassName.c_str(), value_alarmSeverityLevelCtorSignature.c_str(),
                jnivalue_alarmSeverityLevel, value_alarmSeverityLevel);

            jclass interconnectCOAlarmStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterInterconnectCOAlarmEvent",
                interconnectCOAlarmStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterInterconnectCOAlarmEvent");
                return nullptr;
            }

            jmethodID interconnectCOAlarmStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, interconnectCOAlarmStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &interconnectCOAlarmStructCtor);
            if (err != CHIP_NO_ERROR || interconnectCOAlarmStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterInterconnectCOAlarmEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(interconnectCOAlarmStructClass, interconnectCOAlarmStructCtor, value_alarmSeverityLevel);

            return value;
        }
        case Events::AllClear::Id: {
            Events::AllClear::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass allClearStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SmokeCoAlarmClusterAllClearEvent", allClearStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SmokeCoAlarmClusterAllClearEvent");
                return nullptr;
            }

            jmethodID allClearStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, allClearStructClass, "<init>", "()V", &allClearStructCtor);
            if (err != CHIP_NO_ERROR || allClearStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SmokeCoAlarmClusterAllClearEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(allClearStructClass, allClearStructCtor);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::DishwasherAlarm::Id: {
        using namespace app::Clusters::DishwasherAlarm;
        switch (aPath.mEventId)
        {
        case Events::Notify::Id: {
            Events::Notify::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_active;
            std::string value_activeClassName     = "java/lang/Long";
            std::string value_activeCtorSignature = "(J)V";
            jlong jnivalue_active                 = static_cast<jlong>(cppValue.active.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_activeClassName.c_str(), value_activeCtorSignature.c_str(), jnivalue_active, value_active);

            jobject value_inactive;
            std::string value_inactiveClassName     = "java/lang/Long";
            std::string value_inactiveCtorSignature = "(J)V";
            jlong jnivalue_inactive                 = static_cast<jlong>(cppValue.inactive.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_inactiveClassName.c_str(), value_inactiveCtorSignature.c_str(), jnivalue_inactive, value_inactive);

            jobject value_state;
            std::string value_stateClassName     = "java/lang/Long";
            std::string value_stateCtorSignature = "(J)V";
            jlong jnivalue_state                 = static_cast<jlong>(cppValue.state.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_stateClassName.c_str(), value_stateCtorSignature.c_str(), jnivalue_state, value_state);

            jobject value_mask;
            std::string value_maskClassName     = "java/lang/Long";
            std::string value_maskCtorSignature = "(J)V";
            jlong jnivalue_mask                 = static_cast<jlong>(cppValue.mask.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_maskClassName.c_str(), value_maskCtorSignature.c_str(), jnivalue_mask, value_mask);

            jclass notifyStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DishwasherAlarmClusterNotifyEvent", notifyStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DishwasherAlarmClusterNotifyEvent");
                return nullptr;
            }

            jmethodID notifyStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, notifyStructClass, "<init>", "(Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Long;)V",
                &notifyStructCtor);
            if (err != CHIP_NO_ERROR || notifyStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DishwasherAlarmClusterNotifyEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(notifyStructClass, notifyStructCtor, value_active, value_inactive, value_state, value_mask);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::MicrowaveOvenMode::Id: {
        using namespace app::Clusters::MicrowaveOvenMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::MicrowaveOvenControl::Id: {
        using namespace app::Clusters::MicrowaveOvenControl;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::OperationalState::Id: {
        using namespace app::Clusters::OperationalState;
        switch (aPath.mEventId)
        {
        case Events::OperationalError::Id: {
            Events::OperationalError::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_errorState;
            jobject value_errorState_errorStateID;
            std::string value_errorState_errorStateIDClassName     = "java/lang/Integer";
            std::string value_errorState_errorStateIDCtorSignature = "(I)V";
            jint jnivalue_errorState_errorStateID                  = static_cast<jint>(cppValue.errorState.errorStateID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_errorState_errorStateIDClassName.c_str(), value_errorState_errorStateIDCtorSignature.c_str(),
                jnivalue_errorState_errorStateID, value_errorState_errorStateID);
            jobject value_errorState_errorStateLabel;
            if (!cppValue.errorState.errorStateLabel.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_errorState_errorStateLabel);
            }
            else
            {
                jobject value_errorState_errorStateLabelInsideOptional;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                    cppValue.errorState.errorStateLabel.Value(), value_errorState_errorStateLabelInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_errorState_errorStateLabelInsideOptional, value_errorState_errorStateLabel);
            }
            jobject value_errorState_errorStateDetails;
            if (!cppValue.errorState.errorStateDetails.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_errorState_errorStateDetails);
            }
            else
            {
                jobject value_errorState_errorStateDetailsInsideOptional;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                    cppValue.errorState.errorStateDetails.Value(), value_errorState_errorStateDetailsInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_errorState_errorStateDetailsInsideOptional, value_errorState_errorStateDetails);
            }

            {
                jclass errorStateStructStructClass_0;
                err = chip::JniReferences::GetInstance().GetLocalClassRef(
                    env, "chip/devicecontroller/ChipStructs$OperationalStateClusterErrorStateStruct",
                    errorStateStructStructClass_0);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(Zcl, "Could not find class ChipStructs$OperationalStateClusterErrorStateStruct");
                    return nullptr;
                }

                jmethodID errorStateStructStructCtor_0;
                err = chip::JniReferences::GetInstance().FindMethod(
                    env, errorStateStructStructClass_0, "<init>", "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V",
                    &errorStateStructStructCtor_0);
                if (err != CHIP_NO_ERROR || errorStateStructStructCtor_0 == nullptr)
                {
                    ChipLogError(Zcl, "Could not find ChipStructs$OperationalStateClusterErrorStateStruct constructor");
                    return nullptr;
                }

                value_errorState =
                    env->NewObject(errorStateStructStructClass_0, errorStateStructStructCtor_0, value_errorState_errorStateID,
                                   value_errorState_errorStateLabel, value_errorState_errorStateDetails);
            }

            jclass operationalErrorStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$OperationalStateClusterOperationalErrorEvent",
                operationalErrorStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$OperationalStateClusterOperationalErrorEvent");
                return nullptr;
            }

            jmethodID operationalErrorStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, operationalErrorStructClass, "<init>",
                "(Lchip/devicecontroller/ChipStructs$OperationalStateClusterErrorStateStruct;)V", &operationalErrorStructCtor);
            if (err != CHIP_NO_ERROR || operationalErrorStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$OperationalStateClusterOperationalErrorEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(operationalErrorStructClass, operationalErrorStructCtor, value_errorState);

            return value;
        }
        case Events::OperationCompletion::Id: {
            Events::OperationCompletion::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_completionErrorCode;
            std::string value_completionErrorCodeClassName     = "java/lang/Integer";
            std::string value_completionErrorCodeCtorSignature = "(I)V";
            jint jnivalue_completionErrorCode                  = static_cast<jint>(cppValue.completionErrorCode);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_completionErrorCodeClassName.c_str(), value_completionErrorCodeCtorSignature.c_str(),
                jnivalue_completionErrorCode, value_completionErrorCode);

            jobject value_totalOperationalTime;
            if (!cppValue.totalOperationalTime.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_totalOperationalTime);
            }
            else
            {
                jobject value_totalOperationalTimeInsideOptional;
                if (cppValue.totalOperationalTime.Value().IsNull())
                {
                    value_totalOperationalTimeInsideOptional = nullptr;
                }
                else
                {
                    std::string value_totalOperationalTimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_totalOperationalTimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_totalOperationalTimeInsideOptional =
                        static_cast<jlong>(cppValue.totalOperationalTime.Value().Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_totalOperationalTimeInsideOptionalClassName.c_str(),
                        value_totalOperationalTimeInsideOptionalCtorSignature.c_str(), jnivalue_totalOperationalTimeInsideOptional,
                        value_totalOperationalTimeInsideOptional);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_totalOperationalTimeInsideOptional,
                                                                                           value_totalOperationalTime);
            }

            jobject value_pausedTime;
            if (!cppValue.pausedTime.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_pausedTime);
            }
            else
            {
                jobject value_pausedTimeInsideOptional;
                if (cppValue.pausedTime.Value().IsNull())
                {
                    value_pausedTimeInsideOptional = nullptr;
                }
                else
                {
                    std::string value_pausedTimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_pausedTimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_pausedTimeInsideOptional = static_cast<jlong>(cppValue.pausedTime.Value().Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_pausedTimeInsideOptionalClassName.c_str(), value_pausedTimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_pausedTimeInsideOptional, value_pausedTimeInsideOptional);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_pausedTimeInsideOptional,
                                                                                           value_pausedTime);
            }

            jclass operationCompletionStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$OperationalStateClusterOperationCompletionEvent",
                operationCompletionStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$OperationalStateClusterOperationCompletionEvent");
                return nullptr;
            }

            jmethodID operationCompletionStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, operationCompletionStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &operationCompletionStructCtor);
            if (err != CHIP_NO_ERROR || operationCompletionStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$OperationalStateClusterOperationCompletionEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(operationCompletionStructClass, operationCompletionStructCtor, value_completionErrorCode,
                                           value_totalOperationalTime, value_pausedTime);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::RvcOperationalState::Id: {
        using namespace app::Clusters::RvcOperationalState;
        switch (aPath.mEventId)
        {
        case Events::OperationalError::Id: {
            Events::OperationalError::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_errorState;
            jobject value_errorState_errorStateID;
            std::string value_errorState_errorStateIDClassName     = "java/lang/Integer";
            std::string value_errorState_errorStateIDCtorSignature = "(I)V";
            jint jnivalue_errorState_errorStateID                  = static_cast<jint>(cppValue.errorState.errorStateID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_errorState_errorStateIDClassName.c_str(), value_errorState_errorStateIDCtorSignature.c_str(),
                jnivalue_errorState_errorStateID, value_errorState_errorStateID);
            jobject value_errorState_errorStateLabel;
            if (!cppValue.errorState.errorStateLabel.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_errorState_errorStateLabel);
            }
            else
            {
                jobject value_errorState_errorStateLabelInsideOptional;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                    cppValue.errorState.errorStateLabel.Value(), value_errorState_errorStateLabelInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_errorState_errorStateLabelInsideOptional, value_errorState_errorStateLabel);
            }
            jobject value_errorState_errorStateDetails;
            if (!cppValue.errorState.errorStateDetails.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_errorState_errorStateDetails);
            }
            else
            {
                jobject value_errorState_errorStateDetailsInsideOptional;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                    cppValue.errorState.errorStateDetails.Value(), value_errorState_errorStateDetailsInsideOptional));
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_errorState_errorStateDetailsInsideOptional, value_errorState_errorStateDetails);
            }

            {
                jclass errorStateStructStructClass_0;
                err = chip::JniReferences::GetInstance().GetLocalClassRef(
                    env, "chip/devicecontroller/ChipStructs$RvcOperationalStateClusterErrorStateStruct",
                    errorStateStructStructClass_0);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(Zcl, "Could not find class ChipStructs$RvcOperationalStateClusterErrorStateStruct");
                    return nullptr;
                }

                jmethodID errorStateStructStructCtor_0;
                err = chip::JniReferences::GetInstance().FindMethod(
                    env, errorStateStructStructClass_0, "<init>", "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V",
                    &errorStateStructStructCtor_0);
                if (err != CHIP_NO_ERROR || errorStateStructStructCtor_0 == nullptr)
                {
                    ChipLogError(Zcl, "Could not find ChipStructs$RvcOperationalStateClusterErrorStateStruct constructor");
                    return nullptr;
                }

                value_errorState =
                    env->NewObject(errorStateStructStructClass_0, errorStateStructStructCtor_0, value_errorState_errorStateID,
                                   value_errorState_errorStateLabel, value_errorState_errorStateDetails);
            }

            jclass operationalErrorStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$RvcOperationalStateClusterOperationalErrorEvent",
                operationalErrorStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$RvcOperationalStateClusterOperationalErrorEvent");
                return nullptr;
            }

            jmethodID operationalErrorStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, operationalErrorStructClass, "<init>",
                "(Lchip/devicecontroller/ChipStructs$RvcOperationalStateClusterErrorStateStruct;)V", &operationalErrorStructCtor);
            if (err != CHIP_NO_ERROR || operationalErrorStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$RvcOperationalStateClusterOperationalErrorEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(operationalErrorStructClass, operationalErrorStructCtor, value_errorState);

            return value;
        }
        case Events::OperationCompletion::Id: {
            Events::OperationCompletion::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_completionErrorCode;
            std::string value_completionErrorCodeClassName     = "java/lang/Integer";
            std::string value_completionErrorCodeCtorSignature = "(I)V";
            jint jnivalue_completionErrorCode                  = static_cast<jint>(cppValue.completionErrorCode);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_completionErrorCodeClassName.c_str(), value_completionErrorCodeCtorSignature.c_str(),
                jnivalue_completionErrorCode, value_completionErrorCode);

            jobject value_totalOperationalTime;
            if (!cppValue.totalOperationalTime.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_totalOperationalTime);
            }
            else
            {
                jobject value_totalOperationalTimeInsideOptional;
                if (cppValue.totalOperationalTime.Value().IsNull())
                {
                    value_totalOperationalTimeInsideOptional = nullptr;
                }
                else
                {
                    std::string value_totalOperationalTimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_totalOperationalTimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_totalOperationalTimeInsideOptional =
                        static_cast<jlong>(cppValue.totalOperationalTime.Value().Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_totalOperationalTimeInsideOptionalClassName.c_str(),
                        value_totalOperationalTimeInsideOptionalCtorSignature.c_str(), jnivalue_totalOperationalTimeInsideOptional,
                        value_totalOperationalTimeInsideOptional);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_totalOperationalTimeInsideOptional,
                                                                                           value_totalOperationalTime);
            }

            jobject value_pausedTime;
            if (!cppValue.pausedTime.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_pausedTime);
            }
            else
            {
                jobject value_pausedTimeInsideOptional;
                if (cppValue.pausedTime.Value().IsNull())
                {
                    value_pausedTimeInsideOptional = nullptr;
                }
                else
                {
                    std::string value_pausedTimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_pausedTimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_pausedTimeInsideOptional = static_cast<jlong>(cppValue.pausedTime.Value().Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_pausedTimeInsideOptionalClassName.c_str(), value_pausedTimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_pausedTimeInsideOptional, value_pausedTimeInsideOptional);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_pausedTimeInsideOptional,
                                                                                           value_pausedTime);
            }

            jclass operationCompletionStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$RvcOperationalStateClusterOperationCompletionEvent",
                operationCompletionStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$RvcOperationalStateClusterOperationCompletionEvent");
                return nullptr;
            }

            jmethodID operationCompletionStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, operationCompletionStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &operationCompletionStructCtor);
            if (err != CHIP_NO_ERROR || operationCompletionStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$RvcOperationalStateClusterOperationCompletionEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(operationCompletionStructClass, operationCompletionStructCtor, value_completionErrorCode,
                                           value_totalOperationalTime, value_pausedTime);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ScenesManagement::Id: {
        using namespace app::Clusters::ScenesManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ThermostatMode::Id: {
        using namespace app::Clusters::ThermostatMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Groupcast::Id: {
        using namespace app::Clusters::Groupcast;
        switch (aPath.mEventId)
        {
        case Events::GroupcastTesting::Id: {
            Events::GroupcastTesting::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sourceIpAddress;
            if (!cppValue.sourceIpAddress.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_sourceIpAddress);
            }
            else
            {
                jobject value_sourceIpAddressInsideOptional;
                jbyteArray value_sourceIpAddressInsideOptionalByteArray =
                    env->NewByteArray(static_cast<jsize>(cppValue.sourceIpAddress.Value().size()));
                env->SetByteArrayRegion(value_sourceIpAddressInsideOptionalByteArray, 0,
                                        static_cast<jsize>(cppValue.sourceIpAddress.Value().size()),
                                        reinterpret_cast<const jbyte *>(cppValue.sourceIpAddress.Value().data()));
                value_sourceIpAddressInsideOptional = value_sourceIpAddressInsideOptionalByteArray;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_sourceIpAddressInsideOptional,
                                                                                           value_sourceIpAddress);
            }

            jobject value_destinationIpAddress;
            if (!cppValue.destinationIpAddress.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_destinationIpAddress);
            }
            else
            {
                jobject value_destinationIpAddressInsideOptional;
                jbyteArray value_destinationIpAddressInsideOptionalByteArray =
                    env->NewByteArray(static_cast<jsize>(cppValue.destinationIpAddress.Value().size()));
                env->SetByteArrayRegion(value_destinationIpAddressInsideOptionalByteArray, 0,
                                        static_cast<jsize>(cppValue.destinationIpAddress.Value().size()),
                                        reinterpret_cast<const jbyte *>(cppValue.destinationIpAddress.Value().data()));
                value_destinationIpAddressInsideOptional = value_destinationIpAddressInsideOptionalByteArray;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_destinationIpAddressInsideOptional,
                                                                                           value_destinationIpAddress);
            }

            jobject value_groupID;
            if (!cppValue.groupID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_groupID);
            }
            else
            {
                jobject value_groupIDInsideOptional;
                std::string value_groupIDInsideOptionalClassName     = "java/lang/Integer";
                std::string value_groupIDInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_groupIDInsideOptional                  = static_cast<jint>(cppValue.groupID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_groupIDInsideOptionalClassName.c_str(), value_groupIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_groupIDInsideOptional, value_groupIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_groupIDInsideOptional,
                                                                                           value_groupID);
            }

            jobject value_endpointID;
            if (!cppValue.endpointID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_endpointID);
            }
            else
            {
                jobject value_endpointIDInsideOptional;
                std::string value_endpointIDInsideOptionalClassName     = "java/lang/Integer";
                std::string value_endpointIDInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_endpointIDInsideOptional                  = static_cast<jint>(cppValue.endpointID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_endpointIDInsideOptionalClassName.c_str(), value_endpointIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_endpointIDInsideOptional, value_endpointIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_endpointIDInsideOptional,
                                                                                           value_endpointID);
            }

            jobject value_clusterID;
            if (!cppValue.clusterID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_clusterID);
            }
            else
            {
                jobject value_clusterIDInsideOptional;
                std::string value_clusterIDInsideOptionalClassName     = "java/lang/Long";
                std::string value_clusterIDInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_clusterIDInsideOptional                 = static_cast<jlong>(cppValue.clusterID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_clusterIDInsideOptionalClassName.c_str(), value_clusterIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_clusterIDInsideOptional, value_clusterIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_clusterIDInsideOptional,
                                                                                           value_clusterID);
            }

            jobject value_elementID;
            if (!cppValue.elementID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_elementID);
            }
            else
            {
                jobject value_elementIDInsideOptional;
                std::string value_elementIDInsideOptionalClassName     = "java/lang/Long";
                std::string value_elementIDInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_elementIDInsideOptional                 = static_cast<jlong>(cppValue.elementID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_elementIDInsideOptionalClassName.c_str(), value_elementIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_elementIDInsideOptional, value_elementIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_elementIDInsideOptional,
                                                                                           value_elementID);
            }

            jobject value_accessAllowed;
            if (!cppValue.accessAllowed.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_accessAllowed);
            }
            else
            {
                jobject value_accessAllowedInsideOptional;
                std::string value_accessAllowedInsideOptionalClassName     = "java/lang/Boolean";
                std::string value_accessAllowedInsideOptionalCtorSignature = "(Z)V";
                jboolean jnivalue_accessAllowedInsideOptional              = static_cast<jboolean>(cppValue.accessAllowed.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                    value_accessAllowedInsideOptionalClassName.c_str(), value_accessAllowedInsideOptionalCtorSignature.c_str(),
                    jnivalue_accessAllowedInsideOptional, value_accessAllowedInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_accessAllowedInsideOptional,
                                                                                           value_accessAllowed);
            }

            jobject value_groupcastTestResult;
            std::string value_groupcastTestResultClassName     = "java/lang/Integer";
            std::string value_groupcastTestResultCtorSignature = "(I)V";
            jint jnivalue_groupcastTestResult                  = static_cast<jint>(cppValue.groupcastTestResult);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_groupcastTestResultClassName.c_str(), value_groupcastTestResultCtorSignature.c_str(),
                jnivalue_groupcastTestResult, value_groupcastTestResult);

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass groupcastTestingStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$GroupcastClusterGroupcastTestingEvent", groupcastTestingStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$GroupcastClusterGroupcastTestingEvent");
                return nullptr;
            }

            jmethodID groupcastTestingStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, groupcastTestingStructClass, "<init>",
                "(Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/"
                "Optional;Ljava/util/Optional;Ljava/lang/Integer;Ljava/lang/Integer;)V",
                &groupcastTestingStructCtor);
            if (err != CHIP_NO_ERROR || groupcastTestingStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$GroupcastClusterGroupcastTestingEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(groupcastTestingStructClass, groupcastTestingStructCtor, value_sourceIpAddress,
                                           value_destinationIpAddress, value_groupID, value_endpointID, value_clusterID,
                                           value_elementID, value_accessAllowed, value_groupcastTestResult, value_fabricIndex);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::HepaFilterMonitoring::Id: {
        using namespace app::Clusters::HepaFilterMonitoring;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ActivatedCarbonFilterMonitoring::Id: {
        using namespace app::Clusters::ActivatedCarbonFilterMonitoring;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::WaterTankLevelMonitoring::Id: {
        using namespace app::Clusters::WaterTankLevelMonitoring;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::BooleanStateConfiguration::Id: {
        using namespace app::Clusters::BooleanStateConfiguration;
        switch (aPath.mEventId)
        {
        case Events::AlarmsStateChanged::Id: {
            Events::AlarmsStateChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_alarmsActive;
            std::string value_alarmsActiveClassName     = "java/lang/Integer";
            std::string value_alarmsActiveCtorSignature = "(I)V";
            jint jnivalue_alarmsActive                  = static_cast<jint>(cppValue.alarmsActive.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_alarmsActiveClassName.c_str(), value_alarmsActiveCtorSignature.c_str(), jnivalue_alarmsActive,
                value_alarmsActive);

            jobject value_alarmsSuppressed;
            if (!cppValue.alarmsSuppressed.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_alarmsSuppressed);
            }
            else
            {
                jobject value_alarmsSuppressedInsideOptional;
                std::string value_alarmsSuppressedInsideOptionalClassName     = "java/lang/Integer";
                std::string value_alarmsSuppressedInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_alarmsSuppressedInsideOptional = static_cast<jint>(cppValue.alarmsSuppressed.Value().Raw());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_alarmsSuppressedInsideOptionalClassName.c_str(),
                    value_alarmsSuppressedInsideOptionalCtorSignature.c_str(), jnivalue_alarmsSuppressedInsideOptional,
                    value_alarmsSuppressedInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_alarmsSuppressedInsideOptional,
                                                                                           value_alarmsSuppressed);
            }

            jclass alarmsStateChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BooleanStateConfigurationClusterAlarmsStateChangedEvent",
                alarmsStateChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BooleanStateConfigurationClusterAlarmsStateChangedEvent");
                return nullptr;
            }

            jmethodID alarmsStateChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, alarmsStateChangedStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/util/Optional;)V",
                                                                &alarmsStateChangedStructCtor);
            if (err != CHIP_NO_ERROR || alarmsStateChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$BooleanStateConfigurationClusterAlarmsStateChangedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(alarmsStateChangedStructClass, alarmsStateChangedStructCtor, value_alarmsActive,
                                           value_alarmsSuppressed);

            return value;
        }
        case Events::SensorFault::Id: {
            Events::SensorFault::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sensorFault;
            std::string value_sensorFaultClassName     = "java/lang/Integer";
            std::string value_sensorFaultCtorSignature = "(I)V";
            jint jnivalue_sensorFault                  = static_cast<jint>(cppValue.sensorFault.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_sensorFaultClassName.c_str(), value_sensorFaultCtorSignature.c_str(), jnivalue_sensorFault,
                value_sensorFault);

            jclass sensorFaultStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$BooleanStateConfigurationClusterSensorFaultEvent",
                sensorFaultStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$BooleanStateConfigurationClusterSensorFaultEvent");
                return nullptr;
            }

            jmethodID sensorFaultStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, sensorFaultStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &sensorFaultStructCtor);
            if (err != CHIP_NO_ERROR || sensorFaultStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$BooleanStateConfigurationClusterSensorFaultEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(sensorFaultStructClass, sensorFaultStructCtor, value_sensorFault);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ValveConfigurationAndControl::Id: {
        using namespace app::Clusters::ValveConfigurationAndControl;
        switch (aPath.mEventId)
        {
        case Events::ValveStateChanged::Id: {
            Events::ValveStateChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_valveState;
            std::string value_valveStateClassName     = "java/lang/Integer";
            std::string value_valveStateCtorSignature = "(I)V";
            jint jnivalue_valveState                  = static_cast<jint>(cppValue.valveState);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_valveStateClassName.c_str(), value_valveStateCtorSignature.c_str(), jnivalue_valveState, value_valveState);

            jobject value_valveLevel;
            if (!cppValue.valveLevel.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_valveLevel);
            }
            else
            {
                jobject value_valveLevelInsideOptional;
                std::string value_valveLevelInsideOptionalClassName     = "java/lang/Integer";
                std::string value_valveLevelInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_valveLevelInsideOptional                  = static_cast<jint>(cppValue.valveLevel.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_valveLevelInsideOptionalClassName.c_str(), value_valveLevelInsideOptionalCtorSignature.c_str(),
                    jnivalue_valveLevelInsideOptional, value_valveLevelInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_valveLevelInsideOptional,
                                                                                           value_valveLevel);
            }

            jclass valveStateChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ValveConfigurationAndControlClusterValveStateChangedEvent",
                valveStateChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$ValveConfigurationAndControlClusterValveStateChangedEvent");
                return nullptr;
            }

            jmethodID valveStateChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, valveStateChangedStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/util/Optional;)V",
                                                                &valveStateChangedStructCtor);
            if (err != CHIP_NO_ERROR || valveStateChangedStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$ValveConfigurationAndControlClusterValveStateChangedEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(valveStateChangedStructClass, valveStateChangedStructCtor, value_valveState, value_valveLevel);

            return value;
        }
        case Events::ValveFault::Id: {
            Events::ValveFault::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_valveFault;
            std::string value_valveFaultClassName     = "java/lang/Integer";
            std::string value_valveFaultCtorSignature = "(I)V";
            jint jnivalue_valveFault                  = static_cast<jint>(cppValue.valveFault.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_valveFaultClassName.c_str(), value_valveFaultCtorSignature.c_str(), jnivalue_valveFault, value_valveFault);

            jclass valveFaultStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ValveConfigurationAndControlClusterValveFaultEvent",
                valveFaultStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ValveConfigurationAndControlClusterValveFaultEvent");
                return nullptr;
            }

            jmethodID valveFaultStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, valveFaultStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &valveFaultStructCtor);
            if (err != CHIP_NO_ERROR || valveFaultStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ValveConfigurationAndControlClusterValveFaultEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(valveFaultStructClass, valveFaultStructCtor, value_valveFault);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ElectricalPowerMeasurement::Id: {
        using namespace app::Clusters::ElectricalPowerMeasurement;
        switch (aPath.mEventId)
        {
        case Events::MeasurementPeriodRanges::Id: {
            Events::MeasurementPeriodRanges::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_ranges;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_ranges);

            auto iter_value_ranges_0 = cppValue.ranges.begin();
            while (iter_value_ranges_0.Next())
            {
                auto & entry_0 = iter_value_ranges_0.GetValue();
                jobject newElement_0;
                jobject newElement_0_measurementType;
                std::string newElement_0_measurementTypeClassName     = "java/lang/Integer";
                std::string newElement_0_measurementTypeCtorSignature = "(I)V";
                jint jninewElement_0_measurementType                  = static_cast<jint>(entry_0.measurementType);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_measurementTypeClassName.c_str(), newElement_0_measurementTypeCtorSignature.c_str(),
                    jninewElement_0_measurementType, newElement_0_measurementType);
                jobject newElement_0_min;
                std::string newElement_0_minClassName     = "java/lang/Long";
                std::string newElement_0_minCtorSignature = "(J)V";
                jlong jninewElement_0_min                 = static_cast<jlong>(entry_0.min);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    newElement_0_minClassName.c_str(), newElement_0_minCtorSignature.c_str(), jninewElement_0_min,
                    newElement_0_min);
                jobject newElement_0_max;
                std::string newElement_0_maxClassName     = "java/lang/Long";
                std::string newElement_0_maxCtorSignature = "(J)V";
                jlong jninewElement_0_max                 = static_cast<jlong>(entry_0.max);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    newElement_0_maxClassName.c_str(), newElement_0_maxCtorSignature.c_str(), jninewElement_0_max,
                    newElement_0_max);
                jobject newElement_0_startTimestamp;
                if (!entry_0.startTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                               newElement_0_startTimestamp);
                }
                else
                {
                    jobject newElement_0_startTimestampInsideOptional;
                    std::string newElement_0_startTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string newElement_0_startTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jninewElement_0_startTimestampInsideOptional = static_cast<jlong>(entry_0.startTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_startTimestampInsideOptionalClassName.c_str(),
                        newElement_0_startTimestampInsideOptionalCtorSignature.c_str(),
                        jninewElement_0_startTimestampInsideOptional, newElement_0_startTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        newElement_0_startTimestampInsideOptional, newElement_0_startTimestamp);
                }
                jobject newElement_0_endTimestamp;
                if (!entry_0.endTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, newElement_0_endTimestamp);
                }
                else
                {
                    jobject newElement_0_endTimestampInsideOptional;
                    std::string newElement_0_endTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string newElement_0_endTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jninewElement_0_endTimestampInsideOptional = static_cast<jlong>(entry_0.endTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_endTimestampInsideOptionalClassName.c_str(),
                        newElement_0_endTimestampInsideOptionalCtorSignature.c_str(), jninewElement_0_endTimestampInsideOptional,
                        newElement_0_endTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        newElement_0_endTimestampInsideOptional, newElement_0_endTimestamp);
                }
                jobject newElement_0_minTimestamp;
                if (!entry_0.minTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, newElement_0_minTimestamp);
                }
                else
                {
                    jobject newElement_0_minTimestampInsideOptional;
                    std::string newElement_0_minTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string newElement_0_minTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jninewElement_0_minTimestampInsideOptional = static_cast<jlong>(entry_0.minTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_minTimestampInsideOptionalClassName.c_str(),
                        newElement_0_minTimestampInsideOptionalCtorSignature.c_str(), jninewElement_0_minTimestampInsideOptional,
                        newElement_0_minTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        newElement_0_minTimestampInsideOptional, newElement_0_minTimestamp);
                }
                jobject newElement_0_maxTimestamp;
                if (!entry_0.maxTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, newElement_0_maxTimestamp);
                }
                else
                {
                    jobject newElement_0_maxTimestampInsideOptional;
                    std::string newElement_0_maxTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string newElement_0_maxTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jninewElement_0_maxTimestampInsideOptional = static_cast<jlong>(entry_0.maxTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_maxTimestampInsideOptionalClassName.c_str(),
                        newElement_0_maxTimestampInsideOptionalCtorSignature.c_str(), jninewElement_0_maxTimestampInsideOptional,
                        newElement_0_maxTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        newElement_0_maxTimestampInsideOptional, newElement_0_maxTimestamp);
                }
                jobject newElement_0_startSystime;
                if (!entry_0.startSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, newElement_0_startSystime);
                }
                else
                {
                    jobject newElement_0_startSystimeInsideOptional;
                    std::string newElement_0_startSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string newElement_0_startSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jninewElement_0_startSystimeInsideOptional = static_cast<jlong>(entry_0.startSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_startSystimeInsideOptionalClassName.c_str(),
                        newElement_0_startSystimeInsideOptionalCtorSignature.c_str(), jninewElement_0_startSystimeInsideOptional,
                        newElement_0_startSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        newElement_0_startSystimeInsideOptional, newElement_0_startSystime);
                }
                jobject newElement_0_endSystime;
                if (!entry_0.endSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, newElement_0_endSystime);
                }
                else
                {
                    jobject newElement_0_endSystimeInsideOptional;
                    std::string newElement_0_endSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string newElement_0_endSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jninewElement_0_endSystimeInsideOptional                 = static_cast<jlong>(entry_0.endSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_endSystimeInsideOptionalClassName.c_str(),
                        newElement_0_endSystimeInsideOptionalCtorSignature.c_str(), jninewElement_0_endSystimeInsideOptional,
                        newElement_0_endSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        newElement_0_endSystimeInsideOptional, newElement_0_endSystime);
                }
                jobject newElement_0_minSystime;
                if (!entry_0.minSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, newElement_0_minSystime);
                }
                else
                {
                    jobject newElement_0_minSystimeInsideOptional;
                    std::string newElement_0_minSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string newElement_0_minSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jninewElement_0_minSystimeInsideOptional                 = static_cast<jlong>(entry_0.minSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_minSystimeInsideOptionalClassName.c_str(),
                        newElement_0_minSystimeInsideOptionalCtorSignature.c_str(), jninewElement_0_minSystimeInsideOptional,
                        newElement_0_minSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        newElement_0_minSystimeInsideOptional, newElement_0_minSystime);
                }
                jobject newElement_0_maxSystime;
                if (!entry_0.maxSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, newElement_0_maxSystime);
                }
                else
                {
                    jobject newElement_0_maxSystimeInsideOptional;
                    std::string newElement_0_maxSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string newElement_0_maxSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jninewElement_0_maxSystimeInsideOptional                 = static_cast<jlong>(entry_0.maxSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_maxSystimeInsideOptionalClassName.c_str(),
                        newElement_0_maxSystimeInsideOptionalCtorSignature.c_str(), jninewElement_0_maxSystimeInsideOptional,
                        newElement_0_maxSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        newElement_0_maxSystimeInsideOptional, newElement_0_maxSystime);
                }

                {
                    jclass measurementRangeStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$ElectricalPowerMeasurementClusterMeasurementRangeStruct",
                        measurementRangeStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl,
                                     "Could not find class ChipStructs$ElectricalPowerMeasurementClusterMeasurementRangeStruct");
                        return nullptr;
                    }

                    jmethodID measurementRangeStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, measurementRangeStructStructClass_1, "<init>",
                        "(Ljava/lang/Integer;Ljava/lang/Long;Ljava/lang/Long;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/"
                        "Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/"
                        "Optional;)V",
                        &measurementRangeStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || measurementRangeStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(
                            Zcl, "Could not find ChipStructs$ElectricalPowerMeasurementClusterMeasurementRangeStruct constructor");
                        return nullptr;
                    }

                    newElement_0 = env->NewObject(measurementRangeStructStructClass_1, measurementRangeStructStructCtor_1,
                                                  newElement_0_measurementType, newElement_0_min, newElement_0_max,
                                                  newElement_0_startTimestamp, newElement_0_endTimestamp, newElement_0_minTimestamp,
                                                  newElement_0_maxTimestamp, newElement_0_startSystime, newElement_0_endSystime,
                                                  newElement_0_minSystime, newElement_0_maxSystime);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_ranges, newElement_0);
            }

            jclass measurementPeriodRangesStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ElectricalPowerMeasurementClusterMeasurementPeriodRangesEvent",
                measurementPeriodRangesStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$ElectricalPowerMeasurementClusterMeasurementPeriodRangesEvent");
                return nullptr;
            }

            jmethodID measurementPeriodRangesStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, measurementPeriodRangesStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;)V", &measurementPeriodRangesStructCtor);
            if (err != CHIP_NO_ERROR || measurementPeriodRangesStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$ElectricalPowerMeasurementClusterMeasurementPeriodRangesEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(measurementPeriodRangesStructClass, measurementPeriodRangesStructCtor, value_ranges);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ElectricalEnergyMeasurement::Id: {
        using namespace app::Clusters::ElectricalEnergyMeasurement;
        switch (aPath.mEventId)
        {
        case Events::CumulativeEnergyMeasured::Id: {
            Events::CumulativeEnergyMeasured::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_energyImported;
            if (!cppValue.energyImported.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_energyImported);
            }
            else
            {
                jobject value_energyImportedInsideOptional;
                jobject value_energyImportedInsideOptional_energy;
                std::string value_energyImportedInsideOptional_energyClassName     = "java/lang/Long";
                std::string value_energyImportedInsideOptional_energyCtorSignature = "(J)V";
                jlong jnivalue_energyImportedInsideOptional_energy = static_cast<jlong>(cppValue.energyImported.Value().energy);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_energyImportedInsideOptional_energyClassName.c_str(),
                    value_energyImportedInsideOptional_energyCtorSignature.c_str(), jnivalue_energyImportedInsideOptional_energy,
                    value_energyImportedInsideOptional_energy);
                jobject value_energyImportedInsideOptional_startTimestamp;
                if (!cppValue.energyImported.Value().startTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_startTimestamp);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_startTimestampInsideOptional;
                    std::string value_energyImportedInsideOptional_startTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_startTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_startTimestampInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().startTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_startTimestampInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_startTimestampInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_startTimestampInsideOptional,
                        value_energyImportedInsideOptional_startTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_startTimestampInsideOptional,
                        value_energyImportedInsideOptional_startTimestamp);
                }
                jobject value_energyImportedInsideOptional_endTimestamp;
                if (!cppValue.energyImported.Value().endTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_endTimestamp);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_endTimestampInsideOptional;
                    std::string value_energyImportedInsideOptional_endTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_endTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_endTimestampInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().endTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_endTimestampInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_endTimestampInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_endTimestampInsideOptional,
                        value_energyImportedInsideOptional_endTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_endTimestampInsideOptional,
                        value_energyImportedInsideOptional_endTimestamp);
                }
                jobject value_energyImportedInsideOptional_startSystime;
                if (!cppValue.energyImported.Value().startSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_startSystime);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_startSystimeInsideOptional;
                    std::string value_energyImportedInsideOptional_startSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_startSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_startSystimeInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().startSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_startSystimeInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_startSystimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_startSystimeInsideOptional,
                        value_energyImportedInsideOptional_startSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_startSystimeInsideOptional,
                        value_energyImportedInsideOptional_startSystime);
                }
                jobject value_energyImportedInsideOptional_endSystime;
                if (!cppValue.energyImported.Value().endSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_endSystime);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_endSystimeInsideOptional;
                    std::string value_energyImportedInsideOptional_endSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_endSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_endSystimeInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().endSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_endSystimeInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_endSystimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_endSystimeInsideOptional,
                        value_energyImportedInsideOptional_endSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_endSystimeInsideOptional, value_energyImportedInsideOptional_endSystime);
                }
                jobject value_energyImportedInsideOptional_apparentEnergy;
                if (!cppValue.energyImported.Value().apparentEnergy.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_apparentEnergy);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_apparentEnergyInsideOptional;
                    std::string value_energyImportedInsideOptional_apparentEnergyInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_apparentEnergyInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_apparentEnergyInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().apparentEnergy.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_apparentEnergyInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_apparentEnergyInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_apparentEnergyInsideOptional,
                        value_energyImportedInsideOptional_apparentEnergyInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_apparentEnergyInsideOptional,
                        value_energyImportedInsideOptional_apparentEnergy);
                }
                jobject value_energyImportedInsideOptional_reactiveEnergy;
                if (!cppValue.energyImported.Value().reactiveEnergy.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_reactiveEnergy);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_reactiveEnergyInsideOptional;
                    std::string value_energyImportedInsideOptional_reactiveEnergyInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_reactiveEnergyInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_reactiveEnergyInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().reactiveEnergy.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_reactiveEnergyInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_reactiveEnergyInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_reactiveEnergyInsideOptional,
                        value_energyImportedInsideOptional_reactiveEnergyInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_reactiveEnergyInsideOptional,
                        value_energyImportedInsideOptional_reactiveEnergy);
                }

                {
                    jclass energyMeasurementStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct",
                        energyMeasurementStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl,
                                     "Could not find class ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct");
                        return nullptr;
                    }

                    jmethodID energyMeasurementStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, energyMeasurementStructStructClass_1, "<init>",
                        "(Ljava/lang/Long;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/"
                        "util/Optional;Ljava/util/Optional;)V",
                        &energyMeasurementStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || energyMeasurementStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(
                            Zcl,
                            "Could not find ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct constructor");
                        return nullptr;
                    }

                    value_energyImportedInsideOptional = env->NewObject(
                        energyMeasurementStructStructClass_1, energyMeasurementStructStructCtor_1,
                        value_energyImportedInsideOptional_energy, value_energyImportedInsideOptional_startTimestamp,
                        value_energyImportedInsideOptional_endTimestamp, value_energyImportedInsideOptional_startSystime,
                        value_energyImportedInsideOptional_endSystime, value_energyImportedInsideOptional_apparentEnergy,
                        value_energyImportedInsideOptional_reactiveEnergy);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_energyImportedInsideOptional,
                                                                                           value_energyImported);
            }

            jobject value_energyExported;
            if (!cppValue.energyExported.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_energyExported);
            }
            else
            {
                jobject value_energyExportedInsideOptional;
                jobject value_energyExportedInsideOptional_energy;
                std::string value_energyExportedInsideOptional_energyClassName     = "java/lang/Long";
                std::string value_energyExportedInsideOptional_energyCtorSignature = "(J)V";
                jlong jnivalue_energyExportedInsideOptional_energy = static_cast<jlong>(cppValue.energyExported.Value().energy);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_energyExportedInsideOptional_energyClassName.c_str(),
                    value_energyExportedInsideOptional_energyCtorSignature.c_str(), jnivalue_energyExportedInsideOptional_energy,
                    value_energyExportedInsideOptional_energy);
                jobject value_energyExportedInsideOptional_startTimestamp;
                if (!cppValue.energyExported.Value().startTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_startTimestamp);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_startTimestampInsideOptional;
                    std::string value_energyExportedInsideOptional_startTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_startTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_startTimestampInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().startTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_startTimestampInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_startTimestampInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_startTimestampInsideOptional,
                        value_energyExportedInsideOptional_startTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_startTimestampInsideOptional,
                        value_energyExportedInsideOptional_startTimestamp);
                }
                jobject value_energyExportedInsideOptional_endTimestamp;
                if (!cppValue.energyExported.Value().endTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_endTimestamp);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_endTimestampInsideOptional;
                    std::string value_energyExportedInsideOptional_endTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_endTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_endTimestampInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().endTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_endTimestampInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_endTimestampInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_endTimestampInsideOptional,
                        value_energyExportedInsideOptional_endTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_endTimestampInsideOptional,
                        value_energyExportedInsideOptional_endTimestamp);
                }
                jobject value_energyExportedInsideOptional_startSystime;
                if (!cppValue.energyExported.Value().startSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_startSystime);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_startSystimeInsideOptional;
                    std::string value_energyExportedInsideOptional_startSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_startSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_startSystimeInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().startSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_startSystimeInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_startSystimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_startSystimeInsideOptional,
                        value_energyExportedInsideOptional_startSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_startSystimeInsideOptional,
                        value_energyExportedInsideOptional_startSystime);
                }
                jobject value_energyExportedInsideOptional_endSystime;
                if (!cppValue.energyExported.Value().endSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_endSystime);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_endSystimeInsideOptional;
                    std::string value_energyExportedInsideOptional_endSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_endSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_endSystimeInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().endSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_endSystimeInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_endSystimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_endSystimeInsideOptional,
                        value_energyExportedInsideOptional_endSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_endSystimeInsideOptional, value_energyExportedInsideOptional_endSystime);
                }
                jobject value_energyExportedInsideOptional_apparentEnergy;
                if (!cppValue.energyExported.Value().apparentEnergy.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_apparentEnergy);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_apparentEnergyInsideOptional;
                    std::string value_energyExportedInsideOptional_apparentEnergyInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_apparentEnergyInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_apparentEnergyInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().apparentEnergy.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_apparentEnergyInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_apparentEnergyInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_apparentEnergyInsideOptional,
                        value_energyExportedInsideOptional_apparentEnergyInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_apparentEnergyInsideOptional,
                        value_energyExportedInsideOptional_apparentEnergy);
                }
                jobject value_energyExportedInsideOptional_reactiveEnergy;
                if (!cppValue.energyExported.Value().reactiveEnergy.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_reactiveEnergy);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_reactiveEnergyInsideOptional;
                    std::string value_energyExportedInsideOptional_reactiveEnergyInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_reactiveEnergyInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_reactiveEnergyInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().reactiveEnergy.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_reactiveEnergyInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_reactiveEnergyInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_reactiveEnergyInsideOptional,
                        value_energyExportedInsideOptional_reactiveEnergyInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_reactiveEnergyInsideOptional,
                        value_energyExportedInsideOptional_reactiveEnergy);
                }

                {
                    jclass energyMeasurementStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct",
                        energyMeasurementStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl,
                                     "Could not find class ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct");
                        return nullptr;
                    }

                    jmethodID energyMeasurementStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, energyMeasurementStructStructClass_1, "<init>",
                        "(Ljava/lang/Long;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/"
                        "util/Optional;Ljava/util/Optional;)V",
                        &energyMeasurementStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || energyMeasurementStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(
                            Zcl,
                            "Could not find ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct constructor");
                        return nullptr;
                    }

                    value_energyExportedInsideOptional = env->NewObject(
                        energyMeasurementStructStructClass_1, energyMeasurementStructStructCtor_1,
                        value_energyExportedInsideOptional_energy, value_energyExportedInsideOptional_startTimestamp,
                        value_energyExportedInsideOptional_endTimestamp, value_energyExportedInsideOptional_startSystime,
                        value_energyExportedInsideOptional_endSystime, value_energyExportedInsideOptional_apparentEnergy,
                        value_energyExportedInsideOptional_reactiveEnergy);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_energyExportedInsideOptional,
                                                                                           value_energyExported);
            }

            jclass cumulativeEnergyMeasuredStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ElectricalEnergyMeasurementClusterCumulativeEnergyMeasuredEvent",
                cumulativeEnergyMeasuredStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(
                    Zcl, "Could not find class ChipEventStructs$ElectricalEnergyMeasurementClusterCumulativeEnergyMeasuredEvent");
                return nullptr;
            }

            jmethodID cumulativeEnergyMeasuredStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, cumulativeEnergyMeasuredStructClass, "<init>",
                                                                "(Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &cumulativeEnergyMeasuredStructCtor);
            if (err != CHIP_NO_ERROR || cumulativeEnergyMeasuredStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$ElectricalEnergyMeasurementClusterCumulativeEnergyMeasuredEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(cumulativeEnergyMeasuredStructClass, cumulativeEnergyMeasuredStructCtor,
                                           value_energyImported, value_energyExported);

            return value;
        }
        case Events::PeriodicEnergyMeasured::Id: {
            Events::PeriodicEnergyMeasured::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_energyImported;
            if (!cppValue.energyImported.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_energyImported);
            }
            else
            {
                jobject value_energyImportedInsideOptional;
                jobject value_energyImportedInsideOptional_energy;
                std::string value_energyImportedInsideOptional_energyClassName     = "java/lang/Long";
                std::string value_energyImportedInsideOptional_energyCtorSignature = "(J)V";
                jlong jnivalue_energyImportedInsideOptional_energy = static_cast<jlong>(cppValue.energyImported.Value().energy);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_energyImportedInsideOptional_energyClassName.c_str(),
                    value_energyImportedInsideOptional_energyCtorSignature.c_str(), jnivalue_energyImportedInsideOptional_energy,
                    value_energyImportedInsideOptional_energy);
                jobject value_energyImportedInsideOptional_startTimestamp;
                if (!cppValue.energyImported.Value().startTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_startTimestamp);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_startTimestampInsideOptional;
                    std::string value_energyImportedInsideOptional_startTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_startTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_startTimestampInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().startTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_startTimestampInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_startTimestampInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_startTimestampInsideOptional,
                        value_energyImportedInsideOptional_startTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_startTimestampInsideOptional,
                        value_energyImportedInsideOptional_startTimestamp);
                }
                jobject value_energyImportedInsideOptional_endTimestamp;
                if (!cppValue.energyImported.Value().endTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_endTimestamp);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_endTimestampInsideOptional;
                    std::string value_energyImportedInsideOptional_endTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_endTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_endTimestampInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().endTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_endTimestampInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_endTimestampInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_endTimestampInsideOptional,
                        value_energyImportedInsideOptional_endTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_endTimestampInsideOptional,
                        value_energyImportedInsideOptional_endTimestamp);
                }
                jobject value_energyImportedInsideOptional_startSystime;
                if (!cppValue.energyImported.Value().startSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_startSystime);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_startSystimeInsideOptional;
                    std::string value_energyImportedInsideOptional_startSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_startSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_startSystimeInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().startSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_startSystimeInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_startSystimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_startSystimeInsideOptional,
                        value_energyImportedInsideOptional_startSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_startSystimeInsideOptional,
                        value_energyImportedInsideOptional_startSystime);
                }
                jobject value_energyImportedInsideOptional_endSystime;
                if (!cppValue.energyImported.Value().endSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_endSystime);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_endSystimeInsideOptional;
                    std::string value_energyImportedInsideOptional_endSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_endSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_endSystimeInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().endSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_endSystimeInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_endSystimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_endSystimeInsideOptional,
                        value_energyImportedInsideOptional_endSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_endSystimeInsideOptional, value_energyImportedInsideOptional_endSystime);
                }
                jobject value_energyImportedInsideOptional_apparentEnergy;
                if (!cppValue.energyImported.Value().apparentEnergy.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_apparentEnergy);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_apparentEnergyInsideOptional;
                    std::string value_energyImportedInsideOptional_apparentEnergyInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_apparentEnergyInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_apparentEnergyInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().apparentEnergy.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_apparentEnergyInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_apparentEnergyInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_apparentEnergyInsideOptional,
                        value_energyImportedInsideOptional_apparentEnergyInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_apparentEnergyInsideOptional,
                        value_energyImportedInsideOptional_apparentEnergy);
                }
                jobject value_energyImportedInsideOptional_reactiveEnergy;
                if (!cppValue.energyImported.Value().reactiveEnergy.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyImportedInsideOptional_reactiveEnergy);
                }
                else
                {
                    jobject value_energyImportedInsideOptional_reactiveEnergyInsideOptional;
                    std::string value_energyImportedInsideOptional_reactiveEnergyInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyImportedInsideOptional_reactiveEnergyInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyImportedInsideOptional_reactiveEnergyInsideOptional =
                        static_cast<jlong>(cppValue.energyImported.Value().reactiveEnergy.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyImportedInsideOptional_reactiveEnergyInsideOptionalClassName.c_str(),
                        value_energyImportedInsideOptional_reactiveEnergyInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyImportedInsideOptional_reactiveEnergyInsideOptional,
                        value_energyImportedInsideOptional_reactiveEnergyInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyImportedInsideOptional_reactiveEnergyInsideOptional,
                        value_energyImportedInsideOptional_reactiveEnergy);
                }

                {
                    jclass energyMeasurementStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct",
                        energyMeasurementStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl,
                                     "Could not find class ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct");
                        return nullptr;
                    }

                    jmethodID energyMeasurementStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, energyMeasurementStructStructClass_1, "<init>",
                        "(Ljava/lang/Long;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/"
                        "util/Optional;Ljava/util/Optional;)V",
                        &energyMeasurementStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || energyMeasurementStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(
                            Zcl,
                            "Could not find ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct constructor");
                        return nullptr;
                    }

                    value_energyImportedInsideOptional = env->NewObject(
                        energyMeasurementStructStructClass_1, energyMeasurementStructStructCtor_1,
                        value_energyImportedInsideOptional_energy, value_energyImportedInsideOptional_startTimestamp,
                        value_energyImportedInsideOptional_endTimestamp, value_energyImportedInsideOptional_startSystime,
                        value_energyImportedInsideOptional_endSystime, value_energyImportedInsideOptional_apparentEnergy,
                        value_energyImportedInsideOptional_reactiveEnergy);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_energyImportedInsideOptional,
                                                                                           value_energyImported);
            }

            jobject value_energyExported;
            if (!cppValue.energyExported.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_energyExported);
            }
            else
            {
                jobject value_energyExportedInsideOptional;
                jobject value_energyExportedInsideOptional_energy;
                std::string value_energyExportedInsideOptional_energyClassName     = "java/lang/Long";
                std::string value_energyExportedInsideOptional_energyCtorSignature = "(J)V";
                jlong jnivalue_energyExportedInsideOptional_energy = static_cast<jlong>(cppValue.energyExported.Value().energy);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_energyExportedInsideOptional_energyClassName.c_str(),
                    value_energyExportedInsideOptional_energyCtorSignature.c_str(), jnivalue_energyExportedInsideOptional_energy,
                    value_energyExportedInsideOptional_energy);
                jobject value_energyExportedInsideOptional_startTimestamp;
                if (!cppValue.energyExported.Value().startTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_startTimestamp);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_startTimestampInsideOptional;
                    std::string value_energyExportedInsideOptional_startTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_startTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_startTimestampInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().startTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_startTimestampInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_startTimestampInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_startTimestampInsideOptional,
                        value_energyExportedInsideOptional_startTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_startTimestampInsideOptional,
                        value_energyExportedInsideOptional_startTimestamp);
                }
                jobject value_energyExportedInsideOptional_endTimestamp;
                if (!cppValue.energyExported.Value().endTimestamp.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_endTimestamp);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_endTimestampInsideOptional;
                    std::string value_energyExportedInsideOptional_endTimestampInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_endTimestampInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_endTimestampInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().endTimestamp.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_endTimestampInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_endTimestampInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_endTimestampInsideOptional,
                        value_energyExportedInsideOptional_endTimestampInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_endTimestampInsideOptional,
                        value_energyExportedInsideOptional_endTimestamp);
                }
                jobject value_energyExportedInsideOptional_startSystime;
                if (!cppValue.energyExported.Value().startSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_startSystime);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_startSystimeInsideOptional;
                    std::string value_energyExportedInsideOptional_startSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_startSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_startSystimeInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().startSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_startSystimeInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_startSystimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_startSystimeInsideOptional,
                        value_energyExportedInsideOptional_startSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_startSystimeInsideOptional,
                        value_energyExportedInsideOptional_startSystime);
                }
                jobject value_energyExportedInsideOptional_endSystime;
                if (!cppValue.energyExported.Value().endSystime.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_endSystime);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_endSystimeInsideOptional;
                    std::string value_energyExportedInsideOptional_endSystimeInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_endSystimeInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_endSystimeInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().endSystime.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_endSystimeInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_endSystimeInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_endSystimeInsideOptional,
                        value_energyExportedInsideOptional_endSystimeInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_endSystimeInsideOptional, value_energyExportedInsideOptional_endSystime);
                }
                jobject value_energyExportedInsideOptional_apparentEnergy;
                if (!cppValue.energyExported.Value().apparentEnergy.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_apparentEnergy);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_apparentEnergyInsideOptional;
                    std::string value_energyExportedInsideOptional_apparentEnergyInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_apparentEnergyInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_apparentEnergyInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().apparentEnergy.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_apparentEnergyInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_apparentEnergyInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_apparentEnergyInsideOptional,
                        value_energyExportedInsideOptional_apparentEnergyInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_apparentEnergyInsideOptional,
                        value_energyExportedInsideOptional_apparentEnergy);
                }
                jobject value_energyExportedInsideOptional_reactiveEnergy;
                if (!cppValue.energyExported.Value().reactiveEnergy.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_energyExportedInsideOptional_reactiveEnergy);
                }
                else
                {
                    jobject value_energyExportedInsideOptional_reactiveEnergyInsideOptional;
                    std::string value_energyExportedInsideOptional_reactiveEnergyInsideOptionalClassName     = "java/lang/Long";
                    std::string value_energyExportedInsideOptional_reactiveEnergyInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_energyExportedInsideOptional_reactiveEnergyInsideOptional =
                        static_cast<jlong>(cppValue.energyExported.Value().reactiveEnergy.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_energyExportedInsideOptional_reactiveEnergyInsideOptionalClassName.c_str(),
                        value_energyExportedInsideOptional_reactiveEnergyInsideOptionalCtorSignature.c_str(),
                        jnivalue_energyExportedInsideOptional_reactiveEnergyInsideOptional,
                        value_energyExportedInsideOptional_reactiveEnergyInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_energyExportedInsideOptional_reactiveEnergyInsideOptional,
                        value_energyExportedInsideOptional_reactiveEnergy);
                }

                {
                    jclass energyMeasurementStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct",
                        energyMeasurementStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl,
                                     "Could not find class ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct");
                        return nullptr;
                    }

                    jmethodID energyMeasurementStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, energyMeasurementStructStructClass_1, "<init>",
                        "(Ljava/lang/Long;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/"
                        "util/Optional;Ljava/util/Optional;)V",
                        &energyMeasurementStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || energyMeasurementStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(
                            Zcl,
                            "Could not find ChipStructs$ElectricalEnergyMeasurementClusterEnergyMeasurementStruct constructor");
                        return nullptr;
                    }

                    value_energyExportedInsideOptional = env->NewObject(
                        energyMeasurementStructStructClass_1, energyMeasurementStructStructCtor_1,
                        value_energyExportedInsideOptional_energy, value_energyExportedInsideOptional_startTimestamp,
                        value_energyExportedInsideOptional_endTimestamp, value_energyExportedInsideOptional_startSystime,
                        value_energyExportedInsideOptional_endSystime, value_energyExportedInsideOptional_apparentEnergy,
                        value_energyExportedInsideOptional_reactiveEnergy);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_energyExportedInsideOptional,
                                                                                           value_energyExported);
            }

            jclass periodicEnergyMeasuredStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ElectricalEnergyMeasurementClusterPeriodicEnergyMeasuredEvent",
                periodicEnergyMeasuredStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$ElectricalEnergyMeasurementClusterPeriodicEnergyMeasuredEvent");
                return nullptr;
            }

            jmethodID periodicEnergyMeasuredStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, periodicEnergyMeasuredStructClass, "<init>",
                                                                "(Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &periodicEnergyMeasuredStructCtor);
            if (err != CHIP_NO_ERROR || periodicEnergyMeasuredStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$ElectricalEnergyMeasurementClusterPeriodicEnergyMeasuredEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(periodicEnergyMeasuredStructClass, periodicEnergyMeasuredStructCtor,
                                           value_energyImported, value_energyExported);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::WaterHeaterManagement::Id: {
        using namespace app::Clusters::WaterHeaterManagement;
        switch (aPath.mEventId)
        {
        case Events::BoostStarted::Id: {
            Events::BoostStarted::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_boostInfo;
            jobject value_boostInfo_duration;
            std::string value_boostInfo_durationClassName     = "java/lang/Long";
            std::string value_boostInfo_durationCtorSignature = "(J)V";
            jlong jnivalue_boostInfo_duration                 = static_cast<jlong>(cppValue.boostInfo.duration);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_boostInfo_durationClassName.c_str(), value_boostInfo_durationCtorSignature.c_str(),
                jnivalue_boostInfo_duration, value_boostInfo_duration);
            jobject value_boostInfo_oneShot;
            if (!cppValue.boostInfo.oneShot.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_boostInfo_oneShot);
            }
            else
            {
                jobject value_boostInfo_oneShotInsideOptional;
                std::string value_boostInfo_oneShotInsideOptionalClassName     = "java/lang/Boolean";
                std::string value_boostInfo_oneShotInsideOptionalCtorSignature = "(Z)V";
                jboolean jnivalue_boostInfo_oneShotInsideOptional = static_cast<jboolean>(cppValue.boostInfo.oneShot.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                    value_boostInfo_oneShotInsideOptionalClassName.c_str(),
                    value_boostInfo_oneShotInsideOptionalCtorSignature.c_str(), jnivalue_boostInfo_oneShotInsideOptional,
                    value_boostInfo_oneShotInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_boostInfo_oneShotInsideOptional,
                                                                                           value_boostInfo_oneShot);
            }
            jobject value_boostInfo_emergencyBoost;
            if (!cppValue.boostInfo.emergencyBoost.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_boostInfo_emergencyBoost);
            }
            else
            {
                jobject value_boostInfo_emergencyBoostInsideOptional;
                std::string value_boostInfo_emergencyBoostInsideOptionalClassName     = "java/lang/Boolean";
                std::string value_boostInfo_emergencyBoostInsideOptionalCtorSignature = "(Z)V";
                jboolean jnivalue_boostInfo_emergencyBoostInsideOptional =
                    static_cast<jboolean>(cppValue.boostInfo.emergencyBoost.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                    value_boostInfo_emergencyBoostInsideOptionalClassName.c_str(),
                    value_boostInfo_emergencyBoostInsideOptionalCtorSignature.c_str(),
                    jnivalue_boostInfo_emergencyBoostInsideOptional, value_boostInfo_emergencyBoostInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_boostInfo_emergencyBoostInsideOptional, value_boostInfo_emergencyBoost);
            }
            jobject value_boostInfo_temporarySetpoint;
            if (!cppValue.boostInfo.temporarySetpoint.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_boostInfo_temporarySetpoint);
            }
            else
            {
                jobject value_boostInfo_temporarySetpointInsideOptional;
                std::string value_boostInfo_temporarySetpointInsideOptionalClassName     = "java/lang/Integer";
                std::string value_boostInfo_temporarySetpointInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_boostInfo_temporarySetpointInsideOptional =
                    static_cast<jint>(cppValue.boostInfo.temporarySetpoint.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_boostInfo_temporarySetpointInsideOptionalClassName.c_str(),
                    value_boostInfo_temporarySetpointInsideOptionalCtorSignature.c_str(),
                    jnivalue_boostInfo_temporarySetpointInsideOptional, value_boostInfo_temporarySetpointInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_boostInfo_temporarySetpointInsideOptional, value_boostInfo_temporarySetpoint);
            }
            jobject value_boostInfo_targetPercentage;
            if (!cppValue.boostInfo.targetPercentage.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_boostInfo_targetPercentage);
            }
            else
            {
                jobject value_boostInfo_targetPercentageInsideOptional;
                std::string value_boostInfo_targetPercentageInsideOptionalClassName     = "java/lang/Integer";
                std::string value_boostInfo_targetPercentageInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_boostInfo_targetPercentageInsideOptional =
                    static_cast<jint>(cppValue.boostInfo.targetPercentage.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_boostInfo_targetPercentageInsideOptionalClassName.c_str(),
                    value_boostInfo_targetPercentageInsideOptionalCtorSignature.c_str(),
                    jnivalue_boostInfo_targetPercentageInsideOptional, value_boostInfo_targetPercentageInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_boostInfo_targetPercentageInsideOptional, value_boostInfo_targetPercentage);
            }
            jobject value_boostInfo_targetReheat;
            if (!cppValue.boostInfo.targetReheat.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_boostInfo_targetReheat);
            }
            else
            {
                jobject value_boostInfo_targetReheatInsideOptional;
                std::string value_boostInfo_targetReheatInsideOptionalClassName     = "java/lang/Integer";
                std::string value_boostInfo_targetReheatInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_boostInfo_targetReheatInsideOptional = static_cast<jint>(cppValue.boostInfo.targetReheat.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_boostInfo_targetReheatInsideOptionalClassName.c_str(),
                    value_boostInfo_targetReheatInsideOptionalCtorSignature.c_str(), jnivalue_boostInfo_targetReheatInsideOptional,
                    value_boostInfo_targetReheatInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_boostInfo_targetReheatInsideOptional, value_boostInfo_targetReheat);
            }

            {
                jclass waterHeaterBoostInfoStructStructClass_0;
                err = chip::JniReferences::GetInstance().GetLocalClassRef(
                    env, "chip/devicecontroller/ChipStructs$WaterHeaterManagementClusterWaterHeaterBoostInfoStruct",
                    waterHeaterBoostInfoStructStructClass_0);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(Zcl, "Could not find class ChipStructs$WaterHeaterManagementClusterWaterHeaterBoostInfoStruct");
                    return nullptr;
                }

                jmethodID waterHeaterBoostInfoStructStructCtor_0;
                err =
                    chip::JniReferences::GetInstance().FindMethod(env, waterHeaterBoostInfoStructStructClass_0, "<init>",
                                                                  "(Ljava/lang/Long;Ljava/util/Optional;Ljava/util/Optional;Ljava/"
                                                                  "util/Optional;Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                  &waterHeaterBoostInfoStructStructCtor_0);
                if (err != CHIP_NO_ERROR || waterHeaterBoostInfoStructStructCtor_0 == nullptr)
                {
                    ChipLogError(Zcl,
                                 "Could not find ChipStructs$WaterHeaterManagementClusterWaterHeaterBoostInfoStruct constructor");
                    return nullptr;
                }

                value_boostInfo = env->NewObject(waterHeaterBoostInfoStructStructClass_0, waterHeaterBoostInfoStructStructCtor_0,
                                                 value_boostInfo_duration, value_boostInfo_oneShot, value_boostInfo_emergencyBoost,
                                                 value_boostInfo_temporarySetpoint, value_boostInfo_targetPercentage,
                                                 value_boostInfo_targetReheat);
            }

            jclass boostStartedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$WaterHeaterManagementClusterBoostStartedEvent",
                boostStartedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$WaterHeaterManagementClusterBoostStartedEvent");
                return nullptr;
            }

            jmethodID boostStartedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, boostStartedStructClass, "<init>",
                "(Lchip/devicecontroller/ChipStructs$WaterHeaterManagementClusterWaterHeaterBoostInfoStruct;)V",
                &boostStartedStructCtor);
            if (err != CHIP_NO_ERROR || boostStartedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$WaterHeaterManagementClusterBoostStartedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(boostStartedStructClass, boostStartedStructCtor, value_boostInfo);

            return value;
        }
        case Events::BoostEnded::Id: {
            Events::BoostEnded::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass boostEndedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$WaterHeaterManagementClusterBoostEndedEvent", boostEndedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$WaterHeaterManagementClusterBoostEndedEvent");
                return nullptr;
            }

            jmethodID boostEndedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, boostEndedStructClass, "<init>", "()V", &boostEndedStructCtor);
            if (err != CHIP_NO_ERROR || boostEndedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$WaterHeaterManagementClusterBoostEndedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(boostEndedStructClass, boostEndedStructCtor);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::CommodityPrice::Id: {
        using namespace app::Clusters::CommodityPrice;
        switch (aPath.mEventId)
        {
        case Events::PriceChange::Id: {
            Events::PriceChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_currentPrice;
            if (cppValue.currentPrice.IsNull())
            {
                value_currentPrice = nullptr;
            }
            else
            {
                jobject value_currentPrice_periodStart;
                std::string value_currentPrice_periodStartClassName     = "java/lang/Long";
                std::string value_currentPrice_periodStartCtorSignature = "(J)V";
                jlong jnivalue_currentPrice_periodStart = static_cast<jlong>(cppValue.currentPrice.Value().periodStart);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_currentPrice_periodStartClassName.c_str(), value_currentPrice_periodStartCtorSignature.c_str(),
                    jnivalue_currentPrice_periodStart, value_currentPrice_periodStart);
                jobject value_currentPrice_periodEnd;
                if (cppValue.currentPrice.Value().periodEnd.IsNull())
                {
                    value_currentPrice_periodEnd = nullptr;
                }
                else
                {
                    std::string value_currentPrice_periodEndClassName     = "java/lang/Long";
                    std::string value_currentPrice_periodEndCtorSignature = "(J)V";
                    jlong jnivalue_currentPrice_periodEnd = static_cast<jlong>(cppValue.currentPrice.Value().periodEnd.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_currentPrice_periodEndClassName.c_str(), value_currentPrice_periodEndCtorSignature.c_str(),
                        jnivalue_currentPrice_periodEnd, value_currentPrice_periodEnd);
                }
                jobject value_currentPrice_price;
                if (!cppValue.currentPrice.Value().price.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_currentPrice_price);
                }
                else
                {
                    jobject value_currentPrice_priceInsideOptional;
                    std::string value_currentPrice_priceInsideOptionalClassName     = "java/lang/Long";
                    std::string value_currentPrice_priceInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_currentPrice_priceInsideOptional =
                        static_cast<jlong>(cppValue.currentPrice.Value().price.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_currentPrice_priceInsideOptionalClassName.c_str(),
                        value_currentPrice_priceInsideOptionalCtorSignature.c_str(), jnivalue_currentPrice_priceInsideOptional,
                        value_currentPrice_priceInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_currentPrice_priceInsideOptional, value_currentPrice_price);
                }
                jobject value_currentPrice_priceLevel;
                if (!cppValue.currentPrice.Value().priceLevel.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                               value_currentPrice_priceLevel);
                }
                else
                {
                    jobject value_currentPrice_priceLevelInsideOptional;
                    std::string value_currentPrice_priceLevelInsideOptionalClassName     = "java/lang/Integer";
                    std::string value_currentPrice_priceLevelInsideOptionalCtorSignature = "(I)V";
                    jint jnivalue_currentPrice_priceLevelInsideOptional =
                        static_cast<jint>(cppValue.currentPrice.Value().priceLevel.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        value_currentPrice_priceLevelInsideOptionalClassName.c_str(),
                        value_currentPrice_priceLevelInsideOptionalCtorSignature.c_str(),
                        jnivalue_currentPrice_priceLevelInsideOptional, value_currentPrice_priceLevelInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_currentPrice_priceLevelInsideOptional, value_currentPrice_priceLevel);
                }
                jobject value_currentPrice_description;
                if (!cppValue.currentPrice.Value().description.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                               value_currentPrice_description);
                }
                else
                {
                    jobject value_currentPrice_descriptionInsideOptional;
                    LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                        cppValue.currentPrice.Value().description.Value(), value_currentPrice_descriptionInsideOptional));
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_currentPrice_descriptionInsideOptional, value_currentPrice_description);
                }
                jobject value_currentPrice_components;
                if (!cppValue.currentPrice.Value().components.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                               value_currentPrice_components);
                }
                else
                {
                    jobject value_currentPrice_componentsInsideOptional;
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(
                        value_currentPrice_componentsInsideOptional);

                    auto iter_value_currentPrice_componentsInsideOptional_3 =
                        cppValue.currentPrice.Value().components.Value().begin();
                    while (iter_value_currentPrice_componentsInsideOptional_3.Next())
                    {
                        auto & entry_3 = iter_value_currentPrice_componentsInsideOptional_3.GetValue();
                        jobject newElement_3;
                        jobject newElement_3_price;
                        std::string newElement_3_priceClassName     = "java/lang/Long";
                        std::string newElement_3_priceCtorSignature = "(J)V";
                        jlong jninewElement_3_price                 = static_cast<jlong>(entry_3.price);
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                            newElement_3_priceClassName.c_str(), newElement_3_priceCtorSignature.c_str(), jninewElement_3_price,
                            newElement_3_price);
                        jobject newElement_3_source;
                        std::string newElement_3_sourceClassName     = "java/lang/Integer";
                        std::string newElement_3_sourceCtorSignature = "(I)V";
                        jint jninewElement_3_source                  = static_cast<jint>(entry_3.source);
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            newElement_3_sourceClassName.c_str(), newElement_3_sourceCtorSignature.c_str(), jninewElement_3_source,
                            newElement_3_source);
                        jobject newElement_3_description;
                        if (!entry_3.description.HasValue())
                        {
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                                       newElement_3_description);
                        }
                        else
                        {
                            jobject newElement_3_descriptionInsideOptional;
                            LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                                entry_3.description.Value(), newElement_3_descriptionInsideOptional));
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                                newElement_3_descriptionInsideOptional, newElement_3_description);
                        }
                        jobject newElement_3_tariffComponentID;
                        if (!entry_3.tariffComponentID.HasValue())
                        {
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                                nullptr, newElement_3_tariffComponentID);
                        }
                        else
                        {
                            jobject newElement_3_tariffComponentIDInsideOptional;
                            std::string newElement_3_tariffComponentIDInsideOptionalClassName     = "java/lang/Long";
                            std::string newElement_3_tariffComponentIDInsideOptionalCtorSignature = "(J)V";
                            jlong jninewElement_3_tariffComponentIDInsideOptional =
                                static_cast<jlong>(entry_3.tariffComponentID.Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                                newElement_3_tariffComponentIDInsideOptionalClassName.c_str(),
                                newElement_3_tariffComponentIDInsideOptionalCtorSignature.c_str(),
                                jninewElement_3_tariffComponentIDInsideOptional, newElement_3_tariffComponentIDInsideOptional);
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                                newElement_3_tariffComponentIDInsideOptional, newElement_3_tariffComponentID);
                        }

                        {
                            jclass commodityPriceComponentStructStructClass_4;
                            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                                env, "chip/devicecontroller/ChipStructs$CommodityPriceClusterCommodityPriceComponentStruct",
                                commodityPriceComponentStructStructClass_4);
                            if (err != CHIP_NO_ERROR)
                            {
                                ChipLogError(Zcl,
                                             "Could not find class ChipStructs$CommodityPriceClusterCommodityPriceComponentStruct");
                                return nullptr;
                            }

                            jmethodID commodityPriceComponentStructStructCtor_4;
                            err = chip::JniReferences::GetInstance().FindMethod(
                                env, commodityPriceComponentStructStructClass_4, "<init>",
                                "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V",
                                &commodityPriceComponentStructStructCtor_4);
                            if (err != CHIP_NO_ERROR || commodityPriceComponentStructStructCtor_4 == nullptr)
                            {
                                ChipLogError(
                                    Zcl,
                                    "Could not find ChipStructs$CommodityPriceClusterCommodityPriceComponentStruct constructor");
                                return nullptr;
                            }

                            newElement_3 = env->NewObject(
                                commodityPriceComponentStructStructClass_4, commodityPriceComponentStructStructCtor_4,
                                newElement_3_price, newElement_3_source, newElement_3_description, newElement_3_tariffComponentID);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(
                            value_currentPrice_componentsInsideOptional, newElement_3);
                    }
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_currentPrice_componentsInsideOptional, value_currentPrice_components);
                }

                {
                    jclass commodityPriceStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$CommodityPriceClusterCommodityPriceStruct",
                        commodityPriceStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl, "Could not find class ChipStructs$CommodityPriceClusterCommodityPriceStruct");
                        return nullptr;
                    }

                    jmethodID commodityPriceStructStructCtor_1;
                    err =
                        chip::JniReferences::GetInstance().FindMethod(env, commodityPriceStructStructClass_1, "<init>",
                                                                      "(Ljava/lang/Long;Ljava/lang/Long;Ljava/util/Optional;Ljava/"
                                                                      "util/Optional;Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                      &commodityPriceStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || commodityPriceStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(Zcl, "Could not find ChipStructs$CommodityPriceClusterCommodityPriceStruct constructor");
                        return nullptr;
                    }

                    value_currentPrice = env->NewObject(commodityPriceStructStructClass_1, commodityPriceStructStructCtor_1,
                                                        value_currentPrice_periodStart, value_currentPrice_periodEnd,
                                                        value_currentPrice_price, value_currentPrice_priceLevel,
                                                        value_currentPrice_description, value_currentPrice_components);
                }
            }

            jclass priceChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$CommodityPriceClusterPriceChangeEvent", priceChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$CommodityPriceClusterPriceChangeEvent");
                return nullptr;
            }

            jmethodID priceChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, priceChangeStructClass, "<init>",
                "(Lchip/devicecontroller/ChipStructs$CommodityPriceClusterCommodityPriceStruct;)V", &priceChangeStructCtor);
            if (err != CHIP_NO_ERROR || priceChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$CommodityPriceClusterPriceChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(priceChangeStructClass, priceChangeStructCtor, value_currentPrice);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Messages::Id: {
        using namespace app::Clusters::Messages;
        switch (aPath.mEventId)
        {
        case Events::MessageQueued::Id: {
            Events::MessageQueued::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_messageID;
            jbyteArray value_messageIDByteArray = env->NewByteArray(static_cast<jsize>(cppValue.messageID.size()));
            env->SetByteArrayRegion(value_messageIDByteArray, 0, static_cast<jsize>(cppValue.messageID.size()),
                                    reinterpret_cast<const jbyte *>(cppValue.messageID.data()));
            value_messageID = value_messageIDByteArray;

            jclass messageQueuedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$MessagesClusterMessageQueuedEvent", messageQueuedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$MessagesClusterMessageQueuedEvent");
                return nullptr;
            }

            jmethodID messageQueuedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, messageQueuedStructClass, "<init>", "([B)V",
                                                                &messageQueuedStructCtor);
            if (err != CHIP_NO_ERROR || messageQueuedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$MessagesClusterMessageQueuedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(messageQueuedStructClass, messageQueuedStructCtor, value_messageID);

            return value;
        }
        case Events::MessagePresented::Id: {
            Events::MessagePresented::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_messageID;
            jbyteArray value_messageIDByteArray = env->NewByteArray(static_cast<jsize>(cppValue.messageID.size()));
            env->SetByteArrayRegion(value_messageIDByteArray, 0, static_cast<jsize>(cppValue.messageID.size()),
                                    reinterpret_cast<const jbyte *>(cppValue.messageID.data()));
            value_messageID = value_messageIDByteArray;

            jclass messagePresentedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$MessagesClusterMessagePresentedEvent", messagePresentedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$MessagesClusterMessagePresentedEvent");
                return nullptr;
            }

            jmethodID messagePresentedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, messagePresentedStructClass, "<init>", "([B)V",
                                                                &messagePresentedStructCtor);
            if (err != CHIP_NO_ERROR || messagePresentedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$MessagesClusterMessagePresentedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(messagePresentedStructClass, messagePresentedStructCtor, value_messageID);

            return value;
        }
        case Events::MessageComplete::Id: {
            Events::MessageComplete::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_messageID;
            jbyteArray value_messageIDByteArray = env->NewByteArray(static_cast<jsize>(cppValue.messageID.size()));
            env->SetByteArrayRegion(value_messageIDByteArray, 0, static_cast<jsize>(cppValue.messageID.size()),
                                    reinterpret_cast<const jbyte *>(cppValue.messageID.data()));
            value_messageID = value_messageIDByteArray;

            jobject value_responseID;
            if (!cppValue.responseID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_responseID);
            }
            else
            {
                jobject value_responseIDInsideOptional;
                if (cppValue.responseID.Value().IsNull())
                {
                    value_responseIDInsideOptional = nullptr;
                }
                else
                {
                    std::string value_responseIDInsideOptionalClassName     = "java/lang/Long";
                    std::string value_responseIDInsideOptionalCtorSignature = "(J)V";
                    jlong jnivalue_responseIDInsideOptional = static_cast<jlong>(cppValue.responseID.Value().Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_responseIDInsideOptionalClassName.c_str(), value_responseIDInsideOptionalCtorSignature.c_str(),
                        jnivalue_responseIDInsideOptional, value_responseIDInsideOptional);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_responseIDInsideOptional,
                                                                                           value_responseID);
            }

            jobject value_reply;
            if (!cppValue.reply.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_reply);
            }
            else
            {
                jobject value_replyInsideOptional;
                if (cppValue.reply.Value().IsNull())
                {
                    value_replyInsideOptional = nullptr;
                }
                else
                {
                    LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(cppValue.reply.Value().Value(),
                                                                                         value_replyInsideOptional));
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_replyInsideOptional, value_reply);
            }

            jobject value_futureMessagesPreference;
            if (cppValue.futureMessagesPreference.IsNull())
            {
                value_futureMessagesPreference = nullptr;
            }
            else
            {
                std::string value_futureMessagesPreferenceClassName     = "java/lang/Integer";
                std::string value_futureMessagesPreferenceCtorSignature = "(I)V";
                jint jnivalue_futureMessagesPreference = static_cast<jint>(cppValue.futureMessagesPreference.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_futureMessagesPreferenceClassName.c_str(), value_futureMessagesPreferenceCtorSignature.c_str(),
                    jnivalue_futureMessagesPreference, value_futureMessagesPreference);
            }

            jclass messageCompleteStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$MessagesClusterMessageCompleteEvent", messageCompleteStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$MessagesClusterMessageCompleteEvent");
                return nullptr;
            }

            jmethodID messageCompleteStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, messageCompleteStructClass, "<init>",
                                                                "([BLjava/util/Optional;Ljava/util/Optional;Ljava/lang/Integer;)V",
                                                                &messageCompleteStructCtor);
            if (err != CHIP_NO_ERROR || messageCompleteStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$MessagesClusterMessageCompleteEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(messageCompleteStructClass, messageCompleteStructCtor, value_messageID, value_responseID,
                                           value_reply, value_futureMessagesPreference);

            return value;
        }
        case Events::MessageNotPresented::Id: {
            Events::MessageNotPresented::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_messageID;
            jbyteArray value_messageIDByteArray = env->NewByteArray(static_cast<jsize>(cppValue.messageID.size()));
            env->SetByteArrayRegion(value_messageIDByteArray, 0, static_cast<jsize>(cppValue.messageID.size()),
                                    reinterpret_cast<const jbyte *>(cppValue.messageID.data()));
            value_messageID = value_messageIDByteArray;

            jobject value_removedFromQueue;
            std::string value_removedFromQueueClassName     = "java/lang/Boolean";
            std::string value_removedFromQueueCtorSignature = "(Z)V";
            jboolean jnivalue_removedFromQueue              = static_cast<jboolean>(cppValue.removedFromQueue);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_removedFromQueueClassName.c_str(), value_removedFromQueueCtorSignature.c_str(), jnivalue_removedFromQueue,
                value_removedFromQueue);

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass messageNotPresentedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$MessagesClusterMessageNotPresentedEvent",
                messageNotPresentedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$MessagesClusterMessageNotPresentedEvent");
                return nullptr;
            }

            jmethodID messageNotPresentedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, messageNotPresentedStructClass, "<init>",
                                                                "([BLjava/lang/Boolean;Ljava/lang/Integer;)V",
                                                                &messageNotPresentedStructCtor);
            if (err != CHIP_NO_ERROR || messageNotPresentedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$MessagesClusterMessageNotPresentedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(messageNotPresentedStructClass, messageNotPresentedStructCtor, value_messageID,
                                           value_removedFromQueue, value_fabricIndex);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::DeviceEnergyManagement::Id: {
        using namespace app::Clusters::DeviceEnergyManagement;
        switch (aPath.mEventId)
        {
        case Events::PowerAdjustStart::Id: {
            Events::PowerAdjustStart::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass powerAdjustStartStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DeviceEnergyManagementClusterPowerAdjustStartEvent",
                powerAdjustStartStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DeviceEnergyManagementClusterPowerAdjustStartEvent");
                return nullptr;
            }

            jmethodID powerAdjustStartStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, powerAdjustStartStructClass, "<init>", "()V",
                                                                &powerAdjustStartStructCtor);
            if (err != CHIP_NO_ERROR || powerAdjustStartStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DeviceEnergyManagementClusterPowerAdjustStartEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(powerAdjustStartStructClass, powerAdjustStartStructCtor);

            return value;
        }
        case Events::PowerAdjustEnd::Id: {
            Events::PowerAdjustEnd::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_cause;
            std::string value_causeClassName     = "java/lang/Integer";
            std::string value_causeCtorSignature = "(I)V";
            jint jnivalue_cause                  = static_cast<jint>(cppValue.cause);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_causeClassName.c_str(), value_causeCtorSignature.c_str(), jnivalue_cause, value_cause);

            jobject value_duration;
            std::string value_durationClassName     = "java/lang/Long";
            std::string value_durationCtorSignature = "(J)V";
            jlong jnivalue_duration                 = static_cast<jlong>(cppValue.duration);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_durationClassName.c_str(), value_durationCtorSignature.c_str(), jnivalue_duration, value_duration);

            jobject value_energyUse;
            std::string value_energyUseClassName     = "java/lang/Long";
            std::string value_energyUseCtorSignature = "(J)V";
            jlong jnivalue_energyUse                 = static_cast<jlong>(cppValue.energyUse);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_energyUseClassName.c_str(), value_energyUseCtorSignature.c_str(), jnivalue_energyUse, value_energyUse);

            jclass powerAdjustEndStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DeviceEnergyManagementClusterPowerAdjustEndEvent",
                powerAdjustEndStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DeviceEnergyManagementClusterPowerAdjustEndEvent");
                return nullptr;
            }

            jmethodID powerAdjustEndStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, powerAdjustEndStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/lang/Long;Ljava/lang/Long;)V",
                                                                &powerAdjustEndStructCtor);
            if (err != CHIP_NO_ERROR || powerAdjustEndStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DeviceEnergyManagementClusterPowerAdjustEndEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(powerAdjustEndStructClass, powerAdjustEndStructCtor, value_cause, value_duration, value_energyUse);

            return value;
        }
        case Events::Paused::Id: {
            Events::Paused::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass pausedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DeviceEnergyManagementClusterPausedEvent", pausedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DeviceEnergyManagementClusterPausedEvent");
                return nullptr;
            }

            jmethodID pausedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, pausedStructClass, "<init>", "()V", &pausedStructCtor);
            if (err != CHIP_NO_ERROR || pausedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DeviceEnergyManagementClusterPausedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(pausedStructClass, pausedStructCtor);

            return value;
        }
        case Events::Resumed::Id: {
            Events::Resumed::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_cause;
            std::string value_causeClassName     = "java/lang/Integer";
            std::string value_causeCtorSignature = "(I)V";
            jint jnivalue_cause                  = static_cast<jint>(cppValue.cause);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_causeClassName.c_str(), value_causeCtorSignature.c_str(), jnivalue_cause, value_cause);

            jclass resumedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DeviceEnergyManagementClusterResumedEvent", resumedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DeviceEnergyManagementClusterResumedEvent");
                return nullptr;
            }

            jmethodID resumedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, resumedStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &resumedStructCtor);
            if (err != CHIP_NO_ERROR || resumedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DeviceEnergyManagementClusterResumedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(resumedStructClass, resumedStructCtor, value_cause);

            return value;
        }
        case Events::PowerRangeAdjustStart::Id: {
            Events::PowerRangeAdjustStart::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_adjustment;
            jobject value_adjustment_minPower;
            if (cppValue.adjustment.minPower.IsNull())
            {
                value_adjustment_minPower = nullptr;
            }
            else
            {
                std::string value_adjustment_minPowerClassName     = "java/lang/Long";
                std::string value_adjustment_minPowerCtorSignature = "(J)V";
                jlong jnivalue_adjustment_minPower                 = static_cast<jlong>(cppValue.adjustment.minPower.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_adjustment_minPowerClassName.c_str(), value_adjustment_minPowerCtorSignature.c_str(),
                    jnivalue_adjustment_minPower, value_adjustment_minPower);
            }
            jobject value_adjustment_maxPower;
            if (cppValue.adjustment.maxPower.IsNull())
            {
                value_adjustment_maxPower = nullptr;
            }
            else
            {
                std::string value_adjustment_maxPowerClassName     = "java/lang/Long";
                std::string value_adjustment_maxPowerCtorSignature = "(J)V";
                jlong jnivalue_adjustment_maxPower                 = static_cast<jlong>(cppValue.adjustment.maxPower.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_adjustment_maxPowerClassName.c_str(), value_adjustment_maxPowerCtorSignature.c_str(),
                    jnivalue_adjustment_maxPower, value_adjustment_maxPower);
            }
            jobject value_adjustment_cause;
            std::string value_adjustment_causeClassName     = "java/lang/Integer";
            std::string value_adjustment_causeCtorSignature = "(I)V";
            jint jnivalue_adjustment_cause                  = static_cast<jint>(cppValue.adjustment.cause);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_adjustment_causeClassName.c_str(), value_adjustment_causeCtorSignature.c_str(), jnivalue_adjustment_cause,
                value_adjustment_cause);
            jobject value_adjustment_endTime;
            std::string value_adjustment_endTimeClassName     = "java/lang/Long";
            std::string value_adjustment_endTimeCtorSignature = "(J)V";
            jlong jnivalue_adjustment_endTime                 = static_cast<jlong>(cppValue.adjustment.endTime);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_adjustment_endTimeClassName.c_str(), value_adjustment_endTimeCtorSignature.c_str(),
                jnivalue_adjustment_endTime, value_adjustment_endTime);

            {
                jclass powerRangeAdjustStructStructClass_0;
                err = chip::JniReferences::GetInstance().GetLocalClassRef(
                    env, "chip/devicecontroller/ChipStructs$DeviceEnergyManagementClusterPowerRangeAdjustStruct",
                    powerRangeAdjustStructStructClass_0);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(Zcl, "Could not find class ChipStructs$DeviceEnergyManagementClusterPowerRangeAdjustStruct");
                    return nullptr;
                }

                jmethodID powerRangeAdjustStructStructCtor_0;
                err = chip::JniReferences::GetInstance().FindMethod(
                    env, powerRangeAdjustStructStructClass_0, "<init>",
                    "(Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Long;)V", &powerRangeAdjustStructStructCtor_0);
                if (err != CHIP_NO_ERROR || powerRangeAdjustStructStructCtor_0 == nullptr)
                {
                    ChipLogError(Zcl, "Could not find ChipStructs$DeviceEnergyManagementClusterPowerRangeAdjustStruct constructor");
                    return nullptr;
                }

                value_adjustment = env->NewObject(powerRangeAdjustStructStructClass_0, powerRangeAdjustStructStructCtor_0,
                                                  value_adjustment_minPower, value_adjustment_maxPower, value_adjustment_cause,
                                                  value_adjustment_endTime);
            }

            jobject value_duration;
            std::string value_durationClassName     = "java/lang/Long";
            std::string value_durationCtorSignature = "(J)V";
            jlong jnivalue_duration                 = static_cast<jlong>(cppValue.duration);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_durationClassName.c_str(), value_durationCtorSignature.c_str(), jnivalue_duration, value_duration);

            jclass powerRangeAdjustStartStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DeviceEnergyManagementClusterPowerRangeAdjustStartEvent",
                powerRangeAdjustStartStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DeviceEnergyManagementClusterPowerRangeAdjustStartEvent");
                return nullptr;
            }

            jmethodID powerRangeAdjustStartStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, powerRangeAdjustStartStructClass, "<init>",
                "(Lchip/devicecontroller/ChipStructs$DeviceEnergyManagementClusterPowerRangeAdjustStruct;Ljava/lang/Long;)V",
                &powerRangeAdjustStartStructCtor);
            if (err != CHIP_NO_ERROR || powerRangeAdjustStartStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$DeviceEnergyManagementClusterPowerRangeAdjustStartEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(powerRangeAdjustStartStructClass, powerRangeAdjustStartStructCtor, value_adjustment, value_duration);

            return value;
        }
        case Events::PowerRangeAdjustEnd::Id: {
            Events::PowerRangeAdjustEnd::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_cause;
            std::string value_causeClassName     = "java/lang/Integer";
            std::string value_causeCtorSignature = "(I)V";
            jint jnivalue_cause                  = static_cast<jint>(cppValue.cause);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_causeClassName.c_str(), value_causeCtorSignature.c_str(), jnivalue_cause, value_cause);

            jobject value_duration;
            std::string value_durationClassName     = "java/lang/Long";
            std::string value_durationCtorSignature = "(J)V";
            jlong jnivalue_duration                 = static_cast<jlong>(cppValue.duration);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_durationClassName.c_str(), value_durationCtorSignature.c_str(), jnivalue_duration, value_duration);

            jobject value_energyUse;
            std::string value_energyUseClassName     = "java/lang/Long";
            std::string value_energyUseCtorSignature = "(J)V";
            jlong jnivalue_energyUse                 = static_cast<jlong>(cppValue.energyUse);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_energyUseClassName.c_str(), value_energyUseCtorSignature.c_str(), jnivalue_energyUse, value_energyUse);

            jclass powerRangeAdjustEndStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DeviceEnergyManagementClusterPowerRangeAdjustEndEvent",
                powerRangeAdjustEndStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DeviceEnergyManagementClusterPowerRangeAdjustEndEvent");
                return nullptr;
            }

            jmethodID powerRangeAdjustEndStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, powerRangeAdjustEndStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/lang/Long;Ljava/lang/Long;)V",
                                                                &powerRangeAdjustEndStructCtor);
            if (err != CHIP_NO_ERROR || powerRangeAdjustEndStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$DeviceEnergyManagementClusterPowerRangeAdjustEndEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(powerRangeAdjustEndStructClass, powerRangeAdjustEndStructCtor, value_cause,
                                           value_duration, value_energyUse);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::EnergyEvse::Id: {
        using namespace app::Clusters::EnergyEvse;
        switch (aPath.mEventId)
        {
        case Events::EVConnected::Id: {
            Events::EVConnected::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            std::string value_sessionIDClassName     = "java/lang/Long";
            std::string value_sessionIDCtorSignature = "(J)V";
            jlong jnivalue_sessionID                 = static_cast<jlong>(cppValue.sessionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);

            jclass EVConnectedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$EnergyEvseClusterEVConnectedEvent", EVConnectedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$EnergyEvseClusterEVConnectedEvent");
                return nullptr;
            }

            jmethodID EVConnectedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, EVConnectedStructClass, "<init>", "(Ljava/lang/Long;)V",
                                                                &EVConnectedStructCtor);
            if (err != CHIP_NO_ERROR || EVConnectedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$EnergyEvseClusterEVConnectedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(EVConnectedStructClass, EVConnectedStructCtor, value_sessionID);

            return value;
        }
        case Events::EVNotDetected::Id: {
            Events::EVNotDetected::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            std::string value_sessionIDClassName     = "java/lang/Long";
            std::string value_sessionIDCtorSignature = "(J)V";
            jlong jnivalue_sessionID                 = static_cast<jlong>(cppValue.sessionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);

            jobject value_state;
            std::string value_stateClassName     = "java/lang/Integer";
            std::string value_stateCtorSignature = "(I)V";
            jint jnivalue_state                  = static_cast<jint>(cppValue.state);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_stateClassName.c_str(), value_stateCtorSignature.c_str(), jnivalue_state, value_state);

            jobject value_sessionDuration;
            std::string value_sessionDurationClassName     = "java/lang/Long";
            std::string value_sessionDurationCtorSignature = "(J)V";
            jlong jnivalue_sessionDuration                 = static_cast<jlong>(cppValue.sessionDuration);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_sessionDurationClassName.c_str(), value_sessionDurationCtorSignature.c_str(), jnivalue_sessionDuration,
                value_sessionDuration);

            jobject value_sessionEnergyCharged;
            std::string value_sessionEnergyChargedClassName     = "java/lang/Long";
            std::string value_sessionEnergyChargedCtorSignature = "(J)V";
            jlong jnivalue_sessionEnergyCharged                 = static_cast<jlong>(cppValue.sessionEnergyCharged);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_sessionEnergyChargedClassName.c_str(), value_sessionEnergyChargedCtorSignature.c_str(),
                jnivalue_sessionEnergyCharged, value_sessionEnergyCharged);

            jobject value_sessionEnergyDischarged;
            if (!cppValue.sessionEnergyDischarged.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_sessionEnergyDischarged);
            }
            else
            {
                jobject value_sessionEnergyDischargedInsideOptional;
                std::string value_sessionEnergyDischargedInsideOptionalClassName     = "java/lang/Long";
                std::string value_sessionEnergyDischargedInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_sessionEnergyDischargedInsideOptional = static_cast<jlong>(cppValue.sessionEnergyDischarged.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sessionEnergyDischargedInsideOptionalClassName.c_str(),
                    value_sessionEnergyDischargedInsideOptionalCtorSignature.c_str(),
                    jnivalue_sessionEnergyDischargedInsideOptional, value_sessionEnergyDischargedInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_sessionEnergyDischargedInsideOptional, value_sessionEnergyDischarged);
            }

            jclass EVNotDetectedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$EnergyEvseClusterEVNotDetectedEvent", EVNotDetectedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$EnergyEvseClusterEVNotDetectedEvent");
                return nullptr;
            }

            jmethodID EVNotDetectedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, EVNotDetectedStructClass, "<init>",
                "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Long;Ljava/lang/Long;Ljava/util/Optional;)V",
                &EVNotDetectedStructCtor);
            if (err != CHIP_NO_ERROR || EVNotDetectedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$EnergyEvseClusterEVNotDetectedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(EVNotDetectedStructClass, EVNotDetectedStructCtor, value_sessionID, value_state,
                                           value_sessionDuration, value_sessionEnergyCharged, value_sessionEnergyDischarged);

            return value;
        }
        case Events::EnergyTransferStarted::Id: {
            Events::EnergyTransferStarted::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            std::string value_sessionIDClassName     = "java/lang/Long";
            std::string value_sessionIDCtorSignature = "(J)V";
            jlong jnivalue_sessionID                 = static_cast<jlong>(cppValue.sessionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);

            jobject value_state;
            std::string value_stateClassName     = "java/lang/Integer";
            std::string value_stateCtorSignature = "(I)V";
            jint jnivalue_state                  = static_cast<jint>(cppValue.state);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_stateClassName.c_str(), value_stateCtorSignature.c_str(), jnivalue_state, value_state);

            jobject value_maximumCurrent;
            std::string value_maximumCurrentClassName     = "java/lang/Long";
            std::string value_maximumCurrentCtorSignature = "(J)V";
            jlong jnivalue_maximumCurrent                 = static_cast<jlong>(cppValue.maximumCurrent);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_maximumCurrentClassName.c_str(), value_maximumCurrentCtorSignature.c_str(), jnivalue_maximumCurrent,
                value_maximumCurrent);

            jobject value_maximumDischargeCurrent;
            if (!cppValue.maximumDischargeCurrent.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_maximumDischargeCurrent);
            }
            else
            {
                jobject value_maximumDischargeCurrentInsideOptional;
                std::string value_maximumDischargeCurrentInsideOptionalClassName     = "java/lang/Long";
                std::string value_maximumDischargeCurrentInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_maximumDischargeCurrentInsideOptional = static_cast<jlong>(cppValue.maximumDischargeCurrent.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_maximumDischargeCurrentInsideOptionalClassName.c_str(),
                    value_maximumDischargeCurrentInsideOptionalCtorSignature.c_str(),
                    jnivalue_maximumDischargeCurrentInsideOptional, value_maximumDischargeCurrentInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_maximumDischargeCurrentInsideOptional, value_maximumDischargeCurrent);
            }

            jclass energyTransferStartedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$EnergyEvseClusterEnergyTransferStartedEvent",
                energyTransferStartedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$EnergyEvseClusterEnergyTransferStartedEvent");
                return nullptr;
            }

            jmethodID energyTransferStartedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, energyTransferStartedStructClass, "<init>",
                "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Long;Ljava/util/Optional;)V", &energyTransferStartedStructCtor);
            if (err != CHIP_NO_ERROR || energyTransferStartedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$EnergyEvseClusterEnergyTransferStartedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(energyTransferStartedStructClass, energyTransferStartedStructCtor, value_sessionID,
                                           value_state, value_maximumCurrent, value_maximumDischargeCurrent);

            return value;
        }
        case Events::EnergyTransferStopped::Id: {
            Events::EnergyTransferStopped::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            std::string value_sessionIDClassName     = "java/lang/Long";
            std::string value_sessionIDCtorSignature = "(J)V";
            jlong jnivalue_sessionID                 = static_cast<jlong>(cppValue.sessionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);

            jobject value_state;
            std::string value_stateClassName     = "java/lang/Integer";
            std::string value_stateCtorSignature = "(I)V";
            jint jnivalue_state                  = static_cast<jint>(cppValue.state);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_stateClassName.c_str(), value_stateCtorSignature.c_str(), jnivalue_state, value_state);

            jobject value_reason;
            std::string value_reasonClassName     = "java/lang/Integer";
            std::string value_reasonCtorSignature = "(I)V";
            jint jnivalue_reason                  = static_cast<jint>(cppValue.reason);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_reasonClassName.c_str(), value_reasonCtorSignature.c_str(), jnivalue_reason, value_reason);

            jobject value_energyTransferred;
            std::string value_energyTransferredClassName     = "java/lang/Long";
            std::string value_energyTransferredCtorSignature = "(J)V";
            jlong jnivalue_energyTransferred                 = static_cast<jlong>(cppValue.energyTransferred);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_energyTransferredClassName.c_str(), value_energyTransferredCtorSignature.c_str(), jnivalue_energyTransferred,
                value_energyTransferred);

            jobject value_energyDischarged;
            if (!cppValue.energyDischarged.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_energyDischarged);
            }
            else
            {
                jobject value_energyDischargedInsideOptional;
                std::string value_energyDischargedInsideOptionalClassName     = "java/lang/Long";
                std::string value_energyDischargedInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_energyDischargedInsideOptional = static_cast<jlong>(cppValue.energyDischarged.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_energyDischargedInsideOptionalClassName.c_str(),
                    value_energyDischargedInsideOptionalCtorSignature.c_str(), jnivalue_energyDischargedInsideOptional,
                    value_energyDischargedInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_energyDischargedInsideOptional,
                                                                                           value_energyDischarged);
            }

            jclass energyTransferStoppedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$EnergyEvseClusterEnergyTransferStoppedEvent",
                energyTransferStoppedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$EnergyEvseClusterEnergyTransferStoppedEvent");
                return nullptr;
            }

            jmethodID energyTransferStoppedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, energyTransferStoppedStructClass, "<init>",
                "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Long;Ljava/util/Optional;)V",
                &energyTransferStoppedStructCtor);
            if (err != CHIP_NO_ERROR || energyTransferStoppedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$EnergyEvseClusterEnergyTransferStoppedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(energyTransferStoppedStructClass, energyTransferStoppedStructCtor, value_sessionID,
                                           value_state, value_reason, value_energyTransferred, value_energyDischarged);

            return value;
        }
        case Events::Fault::Id: {
            Events::Fault::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            if (cppValue.sessionID.IsNull())
            {
                value_sessionID = nullptr;
            }
            else
            {
                std::string value_sessionIDClassName     = "java/lang/Long";
                std::string value_sessionIDCtorSignature = "(J)V";
                jlong jnivalue_sessionID                 = static_cast<jlong>(cppValue.sessionID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);
            }

            jobject value_state;
            std::string value_stateClassName     = "java/lang/Integer";
            std::string value_stateCtorSignature = "(I)V";
            jint jnivalue_state                  = static_cast<jint>(cppValue.state);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_stateClassName.c_str(), value_stateCtorSignature.c_str(), jnivalue_state, value_state);

            jobject value_faultStatePreviousState;
            std::string value_faultStatePreviousStateClassName     = "java/lang/Integer";
            std::string value_faultStatePreviousStateCtorSignature = "(I)V";
            jint jnivalue_faultStatePreviousState                  = static_cast<jint>(cppValue.faultStatePreviousState);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_faultStatePreviousStateClassName.c_str(), value_faultStatePreviousStateCtorSignature.c_str(),
                jnivalue_faultStatePreviousState, value_faultStatePreviousState);

            jobject value_faultStateCurrentState;
            std::string value_faultStateCurrentStateClassName     = "java/lang/Integer";
            std::string value_faultStateCurrentStateCtorSignature = "(I)V";
            jint jnivalue_faultStateCurrentState                  = static_cast<jint>(cppValue.faultStateCurrentState);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_faultStateCurrentStateClassName.c_str(), value_faultStateCurrentStateCtorSignature.c_str(),
                jnivalue_faultStateCurrentState, value_faultStateCurrentState);

            jclass faultStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$EnergyEvseClusterFaultEvent", faultStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$EnergyEvseClusterFaultEvent");
                return nullptr;
            }

            jmethodID faultStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, faultStructClass, "<init>", "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;)V",
                &faultStructCtor);
            if (err != CHIP_NO_ERROR || faultStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$EnergyEvseClusterFaultEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(faultStructClass, faultStructCtor, value_sessionID, value_state,
                                           value_faultStatePreviousState, value_faultStateCurrentState);

            return value;
        }
        case Events::Rfid::Id: {
            Events::Rfid::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_uid;
            jbyteArray value_uidByteArray = env->NewByteArray(static_cast<jsize>(cppValue.uid.size()));
            env->SetByteArrayRegion(value_uidByteArray, 0, static_cast<jsize>(cppValue.uid.size()),
                                    reinterpret_cast<const jbyte *>(cppValue.uid.data()));
            value_uid = value_uidByteArray;

            jclass rfidStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$EnergyEvseClusterRfidEvent", rfidStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$EnergyEvseClusterRfidEvent");
                return nullptr;
            }

            jmethodID rfidStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, rfidStructClass, "<init>", "([B)V", &rfidStructCtor);
            if (err != CHIP_NO_ERROR || rfidStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$EnergyEvseClusterRfidEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(rfidStructClass, rfidStructCtor, value_uid);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::EnergyPreference::Id: {
        using namespace app::Clusters::EnergyPreference;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::PowerTopology::Id: {
        using namespace app::Clusters::PowerTopology;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::EnergyEvseMode::Id: {
        using namespace app::Clusters::EnergyEvseMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::WaterHeaterMode::Id: {
        using namespace app::Clusters::WaterHeaterMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::DeviceEnergyManagementMode::Id: {
        using namespace app::Clusters::DeviceEnergyManagementMode;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ElectricalGridConditions::Id: {
        using namespace app::Clusters::ElectricalGridConditions;
        switch (aPath.mEventId)
        {
        case Events::CurrentConditionsChanged::Id: {
            Events::CurrentConditionsChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_currentConditions;
            if (cppValue.currentConditions.IsNull())
            {
                value_currentConditions = nullptr;
            }
            else
            {
                jobject value_currentConditions_periodStart;
                std::string value_currentConditions_periodStartClassName     = "java/lang/Long";
                std::string value_currentConditions_periodStartCtorSignature = "(J)V";
                jlong jnivalue_currentConditions_periodStart = static_cast<jlong>(cppValue.currentConditions.Value().periodStart);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_currentConditions_periodStartClassName.c_str(), value_currentConditions_periodStartCtorSignature.c_str(),
                    jnivalue_currentConditions_periodStart, value_currentConditions_periodStart);
                jobject value_currentConditions_periodEnd;
                if (cppValue.currentConditions.Value().periodEnd.IsNull())
                {
                    value_currentConditions_periodEnd = nullptr;
                }
                else
                {
                    std::string value_currentConditions_periodEndClassName     = "java/lang/Long";
                    std::string value_currentConditions_periodEndCtorSignature = "(J)V";
                    jlong jnivalue_currentConditions_periodEnd =
                        static_cast<jlong>(cppValue.currentConditions.Value().periodEnd.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        value_currentConditions_periodEndClassName.c_str(), value_currentConditions_periodEndCtorSignature.c_str(),
                        jnivalue_currentConditions_periodEnd, value_currentConditions_periodEnd);
                }
                jobject value_currentConditions_gridCarbonIntensity;
                std::string value_currentConditions_gridCarbonIntensityClassName     = "java/lang/Integer";
                std::string value_currentConditions_gridCarbonIntensityCtorSignature = "(I)V";
                jint jnivalue_currentConditions_gridCarbonIntensity =
                    static_cast<jint>(cppValue.currentConditions.Value().gridCarbonIntensity);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_currentConditions_gridCarbonIntensityClassName.c_str(),
                    value_currentConditions_gridCarbonIntensityCtorSignature.c_str(),
                    jnivalue_currentConditions_gridCarbonIntensity, value_currentConditions_gridCarbonIntensity);
                jobject value_currentConditions_gridCarbonLevel;
                std::string value_currentConditions_gridCarbonLevelClassName     = "java/lang/Integer";
                std::string value_currentConditions_gridCarbonLevelCtorSignature = "(I)V";
                jint jnivalue_currentConditions_gridCarbonLevel =
                    static_cast<jint>(cppValue.currentConditions.Value().gridCarbonLevel);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_currentConditions_gridCarbonLevelClassName.c_str(),
                    value_currentConditions_gridCarbonLevelCtorSignature.c_str(), jnivalue_currentConditions_gridCarbonLevel,
                    value_currentConditions_gridCarbonLevel);
                jobject value_currentConditions_localCarbonIntensity;
                std::string value_currentConditions_localCarbonIntensityClassName     = "java/lang/Integer";
                std::string value_currentConditions_localCarbonIntensityCtorSignature = "(I)V";
                jint jnivalue_currentConditions_localCarbonIntensity =
                    static_cast<jint>(cppValue.currentConditions.Value().localCarbonIntensity);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_currentConditions_localCarbonIntensityClassName.c_str(),
                    value_currentConditions_localCarbonIntensityCtorSignature.c_str(),
                    jnivalue_currentConditions_localCarbonIntensity, value_currentConditions_localCarbonIntensity);
                jobject value_currentConditions_localCarbonLevel;
                std::string value_currentConditions_localCarbonLevelClassName     = "java/lang/Integer";
                std::string value_currentConditions_localCarbonLevelCtorSignature = "(I)V";
                jint jnivalue_currentConditions_localCarbonLevel =
                    static_cast<jint>(cppValue.currentConditions.Value().localCarbonLevel);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_currentConditions_localCarbonLevelClassName.c_str(),
                    value_currentConditions_localCarbonLevelCtorSignature.c_str(), jnivalue_currentConditions_localCarbonLevel,
                    value_currentConditions_localCarbonLevel);

                {
                    jclass electricalGridConditionsStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$ElectricalGridConditionsClusterElectricalGridConditionsStruct",
                        electricalGridConditionsStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(
                            Zcl, "Could not find class ChipStructs$ElectricalGridConditionsClusterElectricalGridConditionsStruct");
                        return nullptr;
                    }

                    jmethodID electricalGridConditionsStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(env, electricalGridConditionsStructStructClass_1, "<init>",
                                                                        "(Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Integer;Ljava/"
                                                                        "lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;)V",
                                                                        &electricalGridConditionsStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || electricalGridConditionsStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(
                            Zcl,
                            "Could not find ChipStructs$ElectricalGridConditionsClusterElectricalGridConditionsStruct constructor");
                        return nullptr;
                    }

                    value_currentConditions =
                        env->NewObject(electricalGridConditionsStructStructClass_1, electricalGridConditionsStructStructCtor_1,
                                       value_currentConditions_periodStart, value_currentConditions_periodEnd,
                                       value_currentConditions_gridCarbonIntensity, value_currentConditions_gridCarbonLevel,
                                       value_currentConditions_localCarbonIntensity, value_currentConditions_localCarbonLevel);
                }
            }

            jclass currentConditionsChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ElectricalGridConditionsClusterCurrentConditionsChangedEvent",
                currentConditionsChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$ElectricalGridConditionsClusterCurrentConditionsChangedEvent");
                return nullptr;
            }

            jmethodID currentConditionsChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, currentConditionsChangedStructClass, "<init>",
                "(Lchip/devicecontroller/ChipStructs$ElectricalGridConditionsClusterElectricalGridConditionsStruct;)V",
                &currentConditionsChangedStructCtor);
            if (err != CHIP_NO_ERROR || currentConditionsChangedStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$ElectricalGridConditionsClusterCurrentConditionsChangedEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(currentConditionsChangedStructClass, currentConditionsChangedStructCtor, value_currentConditions);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ElectricalAlarm::Id: {
        using namespace app::Clusters::ElectricalAlarm;
        switch (aPath.mEventId)
        {
        case Events::Notify::Id: {
            Events::Notify::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_active;
            std::string value_activeClassName     = "java/lang/Long";
            std::string value_activeCtorSignature = "(J)V";
            jlong jnivalue_active                 = static_cast<jlong>(cppValue.active.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_activeClassName.c_str(), value_activeCtorSignature.c_str(), jnivalue_active, value_active);

            jobject value_inactive;
            std::string value_inactiveClassName     = "java/lang/Long";
            std::string value_inactiveCtorSignature = "(J)V";
            jlong jnivalue_inactive                 = static_cast<jlong>(cppValue.inactive.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_inactiveClassName.c_str(), value_inactiveCtorSignature.c_str(), jnivalue_inactive, value_inactive);

            jobject value_state;
            std::string value_stateClassName     = "java/lang/Long";
            std::string value_stateCtorSignature = "(J)V";
            jlong jnivalue_state                 = static_cast<jlong>(cppValue.state.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_stateClassName.c_str(), value_stateCtorSignature.c_str(), jnivalue_state, value_state);

            jobject value_mask;
            std::string value_maskClassName     = "java/lang/Long";
            std::string value_maskCtorSignature = "(J)V";
            jlong jnivalue_mask                 = static_cast<jlong>(cppValue.mask.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_maskClassName.c_str(), value_maskCtorSignature.c_str(), jnivalue_mask, value_mask);

            jclass notifyStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ElectricalAlarmClusterNotifyEvent", notifyStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ElectricalAlarmClusterNotifyEvent");
                return nullptr;
            }

            jmethodID notifyStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, notifyStructClass, "<init>", "(Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Long;)V",
                &notifyStructCtor);
            if (err != CHIP_NO_ERROR || notifyStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ElectricalAlarmClusterNotifyEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(notifyStructClass, notifyStructCtor, value_active, value_inactive, value_state, value_mask);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ElectricalDistribution::Id: {
        using namespace app::Clusters::ElectricalDistribution;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ElectricalProtectionAlarm::Id: {
        using namespace app::Clusters::ElectricalProtectionAlarm;
        switch (aPath.mEventId)
        {
        case Events::Notify::Id: {
            Events::Notify::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_active;
            std::string value_activeClassName     = "java/lang/Long";
            std::string value_activeCtorSignature = "(J)V";
            jlong jnivalue_active                 = static_cast<jlong>(cppValue.active.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_activeClassName.c_str(), value_activeCtorSignature.c_str(), jnivalue_active, value_active);

            jobject value_inactive;
            std::string value_inactiveClassName     = "java/lang/Long";
            std::string value_inactiveCtorSignature = "(J)V";
            jlong jnivalue_inactive                 = static_cast<jlong>(cppValue.inactive.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_inactiveClassName.c_str(), value_inactiveCtorSignature.c_str(), jnivalue_inactive, value_inactive);

            jobject value_state;
            std::string value_stateClassName     = "java/lang/Long";
            std::string value_stateCtorSignature = "(J)V";
            jlong jnivalue_state                 = static_cast<jlong>(cppValue.state.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_stateClassName.c_str(), value_stateCtorSignature.c_str(), jnivalue_state, value_state);

            jobject value_mask;
            std::string value_maskClassName     = "java/lang/Long";
            std::string value_maskCtorSignature = "(J)V";
            jlong jnivalue_mask                 = static_cast<jlong>(cppValue.mask.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_maskClassName.c_str(), value_maskCtorSignature.c_str(), jnivalue_mask, value_mask);

            jclass notifyStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ElectricalProtectionAlarmClusterNotifyEvent", notifyStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ElectricalProtectionAlarmClusterNotifyEvent");
                return nullptr;
            }

            jmethodID notifyStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, notifyStructClass, "<init>", "(Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Long;)V",
                &notifyStructCtor);
            if (err != CHIP_NO_ERROR || notifyStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ElectricalProtectionAlarmClusterNotifyEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(notifyStructClass, notifyStructCtor, value_active, value_inactive, value_state, value_mask);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::DoorLock::Id: {
        using namespace app::Clusters::DoorLock;
        switch (aPath.mEventId)
        {
        case Events::DoorLockAlarm::Id: {
            Events::DoorLockAlarm::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_alarmCode;
            std::string value_alarmCodeClassName     = "java/lang/Integer";
            std::string value_alarmCodeCtorSignature = "(I)V";
            jint jnivalue_alarmCode                  = static_cast<jint>(cppValue.alarmCode);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_alarmCodeClassName.c_str(), value_alarmCodeCtorSignature.c_str(), jnivalue_alarmCode, value_alarmCode);

            jclass doorLockAlarmStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DoorLockClusterDoorLockAlarmEvent", doorLockAlarmStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DoorLockClusterDoorLockAlarmEvent");
                return nullptr;
            }

            jmethodID doorLockAlarmStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, doorLockAlarmStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &doorLockAlarmStructCtor);
            if (err != CHIP_NO_ERROR || doorLockAlarmStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DoorLockClusterDoorLockAlarmEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(doorLockAlarmStructClass, doorLockAlarmStructCtor, value_alarmCode);

            return value;
        }
        case Events::DoorStateChange::Id: {
            Events::DoorStateChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_doorState;
            std::string value_doorStateClassName     = "java/lang/Integer";
            std::string value_doorStateCtorSignature = "(I)V";
            jint jnivalue_doorState                  = static_cast<jint>(cppValue.doorState);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_doorStateClassName.c_str(), value_doorStateCtorSignature.c_str(), jnivalue_doorState, value_doorState);

            jclass doorStateChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DoorLockClusterDoorStateChangeEvent", doorStateChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DoorLockClusterDoorStateChangeEvent");
                return nullptr;
            }

            jmethodID doorStateChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, doorStateChangeStructClass, "<init>", "(Ljava/lang/Integer;)V",
                                                                &doorStateChangeStructCtor);
            if (err != CHIP_NO_ERROR || doorStateChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DoorLockClusterDoorStateChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(doorStateChangeStructClass, doorStateChangeStructCtor, value_doorState);

            return value;
        }
        case Events::LockOperation::Id: {
            Events::LockOperation::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_lockOperationType;
            std::string value_lockOperationTypeClassName     = "java/lang/Integer";
            std::string value_lockOperationTypeCtorSignature = "(I)V";
            jint jnivalue_lockOperationType                  = static_cast<jint>(cppValue.lockOperationType);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_lockOperationTypeClassName.c_str(), value_lockOperationTypeCtorSignature.c_str(), jnivalue_lockOperationType,
                value_lockOperationType);

            jobject value_operationSource;
            std::string value_operationSourceClassName     = "java/lang/Integer";
            std::string value_operationSourceCtorSignature = "(I)V";
            jint jnivalue_operationSource                  = static_cast<jint>(cppValue.operationSource);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_operationSourceClassName.c_str(), value_operationSourceCtorSignature.c_str(), jnivalue_operationSource,
                value_operationSource);

            jobject value_userIndex;
            if (cppValue.userIndex.IsNull())
            {
                value_userIndex = nullptr;
            }
            else
            {
                std::string value_userIndexClassName     = "java/lang/Integer";
                std::string value_userIndexCtorSignature = "(I)V";
                jint jnivalue_userIndex                  = static_cast<jint>(cppValue.userIndex.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_userIndexClassName.c_str(), value_userIndexCtorSignature.c_str(), jnivalue_userIndex, value_userIndex);
            }

            jobject value_fabricIndex;
            if (cppValue.fabricIndex.IsNull())
            {
                value_fabricIndex = nullptr;
            }
            else
            {
                std::string value_fabricIndexClassName     = "java/lang/Integer";
                std::string value_fabricIndexCtorSignature = "(I)V";
                jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                    value_fabricIndex);
            }

            jobject value_sourceNode;
            if (cppValue.sourceNode.IsNull())
            {
                value_sourceNode = nullptr;
            }
            else
            {
                std::string value_sourceNodeClassName     = "java/lang/Long";
                std::string value_sourceNodeCtorSignature = "(J)V";
                jlong jnivalue_sourceNode                 = static_cast<jlong>(cppValue.sourceNode.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sourceNodeClassName.c_str(), value_sourceNodeCtorSignature.c_str(), jnivalue_sourceNode,
                    value_sourceNode);
            }

            jobject value_credentials;
            if (!cppValue.credentials.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_credentials);
            }
            else
            {
                jobject value_credentialsInsideOptional;
                if (cppValue.credentials.Value().IsNull())
                {
                    value_credentialsInsideOptional = nullptr;
                }
                else
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_credentialsInsideOptional);

                    auto iter_value_credentialsInsideOptional_2 = cppValue.credentials.Value().Value().begin();
                    while (iter_value_credentialsInsideOptional_2.Next())
                    {
                        auto & entry_2 = iter_value_credentialsInsideOptional_2.GetValue();
                        jobject newElement_2;
                        jobject newElement_2_credentialType;
                        std::string newElement_2_credentialTypeClassName     = "java/lang/Integer";
                        std::string newElement_2_credentialTypeCtorSignature = "(I)V";
                        jint jninewElement_2_credentialType                  = static_cast<jint>(entry_2.credentialType);
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            newElement_2_credentialTypeClassName.c_str(), newElement_2_credentialTypeCtorSignature.c_str(),
                            jninewElement_2_credentialType, newElement_2_credentialType);
                        jobject newElement_2_credentialIndex;
                        std::string newElement_2_credentialIndexClassName     = "java/lang/Integer";
                        std::string newElement_2_credentialIndexCtorSignature = "(I)V";
                        jint jninewElement_2_credentialIndex                  = static_cast<jint>(entry_2.credentialIndex);
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            newElement_2_credentialIndexClassName.c_str(), newElement_2_credentialIndexCtorSignature.c_str(),
                            jninewElement_2_credentialIndex, newElement_2_credentialIndex);

                        {
                            jclass credentialStructStructClass_3;
                            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                                env, "chip/devicecontroller/ChipStructs$DoorLockClusterCredentialStruct",
                                credentialStructStructClass_3);
                            if (err != CHIP_NO_ERROR)
                            {
                                ChipLogError(Zcl, "Could not find class ChipStructs$DoorLockClusterCredentialStruct");
                                return nullptr;
                            }

                            jmethodID credentialStructStructCtor_3;
                            err = chip::JniReferences::GetInstance().FindMethod(env, credentialStructStructClass_3, "<init>",
                                                                                "(Ljava/lang/Integer;Ljava/lang/Integer;)V",
                                                                                &credentialStructStructCtor_3);
                            if (err != CHIP_NO_ERROR || credentialStructStructCtor_3 == nullptr)
                            {
                                ChipLogError(Zcl, "Could not find ChipStructs$DoorLockClusterCredentialStruct constructor");
                                return nullptr;
                            }

                            newElement_2 = env->NewObject(credentialStructStructClass_3, credentialStructStructCtor_3,
                                                          newElement_2_credentialType, newElement_2_credentialIndex);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_credentialsInsideOptional,
                                                                                              newElement_2);
                    }
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_credentialsInsideOptional,
                                                                                           value_credentials);
            }

            jclass lockOperationStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DoorLockClusterLockOperationEvent", lockOperationStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DoorLockClusterLockOperationEvent");
                return nullptr;
            }

            jmethodID lockOperationStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, lockOperationStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/"
                                                                "lang/Integer;Ljava/lang/Long;Ljava/util/Optional;)V",
                                                                &lockOperationStructCtor);
            if (err != CHIP_NO_ERROR || lockOperationStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DoorLockClusterLockOperationEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(lockOperationStructClass, lockOperationStructCtor, value_lockOperationType, value_operationSource,
                               value_userIndex, value_fabricIndex, value_sourceNode, value_credentials);

            return value;
        }
        case Events::LockOperationError::Id: {
            Events::LockOperationError::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_lockOperationType;
            std::string value_lockOperationTypeClassName     = "java/lang/Integer";
            std::string value_lockOperationTypeCtorSignature = "(I)V";
            jint jnivalue_lockOperationType                  = static_cast<jint>(cppValue.lockOperationType);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_lockOperationTypeClassName.c_str(), value_lockOperationTypeCtorSignature.c_str(), jnivalue_lockOperationType,
                value_lockOperationType);

            jobject value_operationSource;
            std::string value_operationSourceClassName     = "java/lang/Integer";
            std::string value_operationSourceCtorSignature = "(I)V";
            jint jnivalue_operationSource                  = static_cast<jint>(cppValue.operationSource);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_operationSourceClassName.c_str(), value_operationSourceCtorSignature.c_str(), jnivalue_operationSource,
                value_operationSource);

            jobject value_operationError;
            std::string value_operationErrorClassName     = "java/lang/Integer";
            std::string value_operationErrorCtorSignature = "(I)V";
            jint jnivalue_operationError                  = static_cast<jint>(cppValue.operationError);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_operationErrorClassName.c_str(), value_operationErrorCtorSignature.c_str(), jnivalue_operationError,
                value_operationError);

            jobject value_userIndex;
            if (cppValue.userIndex.IsNull())
            {
                value_userIndex = nullptr;
            }
            else
            {
                std::string value_userIndexClassName     = "java/lang/Integer";
                std::string value_userIndexCtorSignature = "(I)V";
                jint jnivalue_userIndex                  = static_cast<jint>(cppValue.userIndex.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_userIndexClassName.c_str(), value_userIndexCtorSignature.c_str(), jnivalue_userIndex, value_userIndex);
            }

            jobject value_fabricIndex;
            if (cppValue.fabricIndex.IsNull())
            {
                value_fabricIndex = nullptr;
            }
            else
            {
                std::string value_fabricIndexClassName     = "java/lang/Integer";
                std::string value_fabricIndexCtorSignature = "(I)V";
                jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                    value_fabricIndex);
            }

            jobject value_sourceNode;
            if (cppValue.sourceNode.IsNull())
            {
                value_sourceNode = nullptr;
            }
            else
            {
                std::string value_sourceNodeClassName     = "java/lang/Long";
                std::string value_sourceNodeCtorSignature = "(J)V";
                jlong jnivalue_sourceNode                 = static_cast<jlong>(cppValue.sourceNode.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sourceNodeClassName.c_str(), value_sourceNodeCtorSignature.c_str(), jnivalue_sourceNode,
                    value_sourceNode);
            }

            jobject value_credentials;
            if (!cppValue.credentials.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_credentials);
            }
            else
            {
                jobject value_credentialsInsideOptional;
                if (cppValue.credentials.Value().IsNull())
                {
                    value_credentialsInsideOptional = nullptr;
                }
                else
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_credentialsInsideOptional);

                    auto iter_value_credentialsInsideOptional_2 = cppValue.credentials.Value().Value().begin();
                    while (iter_value_credentialsInsideOptional_2.Next())
                    {
                        auto & entry_2 = iter_value_credentialsInsideOptional_2.GetValue();
                        jobject newElement_2;
                        jobject newElement_2_credentialType;
                        std::string newElement_2_credentialTypeClassName     = "java/lang/Integer";
                        std::string newElement_2_credentialTypeCtorSignature = "(I)V";
                        jint jninewElement_2_credentialType                  = static_cast<jint>(entry_2.credentialType);
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            newElement_2_credentialTypeClassName.c_str(), newElement_2_credentialTypeCtorSignature.c_str(),
                            jninewElement_2_credentialType, newElement_2_credentialType);
                        jobject newElement_2_credentialIndex;
                        std::string newElement_2_credentialIndexClassName     = "java/lang/Integer";
                        std::string newElement_2_credentialIndexCtorSignature = "(I)V";
                        jint jninewElement_2_credentialIndex                  = static_cast<jint>(entry_2.credentialIndex);
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            newElement_2_credentialIndexClassName.c_str(), newElement_2_credentialIndexCtorSignature.c_str(),
                            jninewElement_2_credentialIndex, newElement_2_credentialIndex);

                        {
                            jclass credentialStructStructClass_3;
                            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                                env, "chip/devicecontroller/ChipStructs$DoorLockClusterCredentialStruct",
                                credentialStructStructClass_3);
                            if (err != CHIP_NO_ERROR)
                            {
                                ChipLogError(Zcl, "Could not find class ChipStructs$DoorLockClusterCredentialStruct");
                                return nullptr;
                            }

                            jmethodID credentialStructStructCtor_3;
                            err = chip::JniReferences::GetInstance().FindMethod(env, credentialStructStructClass_3, "<init>",
                                                                                "(Ljava/lang/Integer;Ljava/lang/Integer;)V",
                                                                                &credentialStructStructCtor_3);
                            if (err != CHIP_NO_ERROR || credentialStructStructCtor_3 == nullptr)
                            {
                                ChipLogError(Zcl, "Could not find ChipStructs$DoorLockClusterCredentialStruct constructor");
                                return nullptr;
                            }

                            newElement_2 = env->NewObject(credentialStructStructClass_3, credentialStructStructCtor_3,
                                                          newElement_2_credentialType, newElement_2_credentialIndex);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_credentialsInsideOptional,
                                                                                              newElement_2);
                    }
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_credentialsInsideOptional,
                                                                                           value_credentials);
            }

            jclass lockOperationErrorStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DoorLockClusterLockOperationErrorEvent",
                lockOperationErrorStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DoorLockClusterLockOperationErrorEvent");
                return nullptr;
            }

            jmethodID lockOperationErrorStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, lockOperationErrorStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/"
                "Long;Ljava/util/Optional;)V",
                &lockOperationErrorStructCtor);
            if (err != CHIP_NO_ERROR || lockOperationErrorStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DoorLockClusterLockOperationErrorEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(lockOperationErrorStructClass, lockOperationErrorStructCtor, value_lockOperationType,
                                           value_operationSource, value_operationError, value_userIndex, value_fabricIndex,
                                           value_sourceNode, value_credentials);

            return value;
        }
        case Events::LockUserChange::Id: {
            Events::LockUserChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_lockDataType;
            std::string value_lockDataTypeClassName     = "java/lang/Integer";
            std::string value_lockDataTypeCtorSignature = "(I)V";
            jint jnivalue_lockDataType                  = static_cast<jint>(cppValue.lockDataType);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_lockDataTypeClassName.c_str(), value_lockDataTypeCtorSignature.c_str(), jnivalue_lockDataType,
                value_lockDataType);

            jobject value_dataOperationType;
            std::string value_dataOperationTypeClassName     = "java/lang/Integer";
            std::string value_dataOperationTypeCtorSignature = "(I)V";
            jint jnivalue_dataOperationType                  = static_cast<jint>(cppValue.dataOperationType);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_dataOperationTypeClassName.c_str(), value_dataOperationTypeCtorSignature.c_str(), jnivalue_dataOperationType,
                value_dataOperationType);

            jobject value_operationSource;
            std::string value_operationSourceClassName     = "java/lang/Integer";
            std::string value_operationSourceCtorSignature = "(I)V";
            jint jnivalue_operationSource                  = static_cast<jint>(cppValue.operationSource);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_operationSourceClassName.c_str(), value_operationSourceCtorSignature.c_str(), jnivalue_operationSource,
                value_operationSource);

            jobject value_userIndex;
            if (cppValue.userIndex.IsNull())
            {
                value_userIndex = nullptr;
            }
            else
            {
                std::string value_userIndexClassName     = "java/lang/Integer";
                std::string value_userIndexCtorSignature = "(I)V";
                jint jnivalue_userIndex                  = static_cast<jint>(cppValue.userIndex.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_userIndexClassName.c_str(), value_userIndexCtorSignature.c_str(), jnivalue_userIndex, value_userIndex);
            }

            jobject value_fabricIndex;
            if (cppValue.fabricIndex.IsNull())
            {
                value_fabricIndex = nullptr;
            }
            else
            {
                std::string value_fabricIndexClassName     = "java/lang/Integer";
                std::string value_fabricIndexCtorSignature = "(I)V";
                jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                    value_fabricIndex);
            }

            jobject value_sourceNode;
            if (cppValue.sourceNode.IsNull())
            {
                value_sourceNode = nullptr;
            }
            else
            {
                std::string value_sourceNodeClassName     = "java/lang/Long";
                std::string value_sourceNodeCtorSignature = "(J)V";
                jlong jnivalue_sourceNode                 = static_cast<jlong>(cppValue.sourceNode.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sourceNodeClassName.c_str(), value_sourceNodeCtorSignature.c_str(), jnivalue_sourceNode,
                    value_sourceNode);
            }

            jobject value_dataIndex;
            if (cppValue.dataIndex.IsNull())
            {
                value_dataIndex = nullptr;
            }
            else
            {
                std::string value_dataIndexClassName     = "java/lang/Integer";
                std::string value_dataIndexCtorSignature = "(I)V";
                jint jnivalue_dataIndex                  = static_cast<jint>(cppValue.dataIndex.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_dataIndexClassName.c_str(), value_dataIndexCtorSignature.c_str(), jnivalue_dataIndex, value_dataIndex);
            }

            jclass lockUserChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$DoorLockClusterLockUserChangeEvent", lockUserChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$DoorLockClusterLockUserChangeEvent");
                return nullptr;
            }

            jmethodID lockUserChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, lockUserChangeStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/"
                "Long;Ljava/lang/Integer;)V",
                &lockUserChangeStructCtor);
            if (err != CHIP_NO_ERROR || lockUserChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$DoorLockClusterLockUserChangeEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(lockUserChangeStructClass, lockUserChangeStructCtor, value_lockDataType, value_dataOperationType,
                               value_operationSource, value_userIndex, value_fabricIndex, value_sourceNode, value_dataIndex);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::WindowCovering::Id: {
        using namespace app::Clusters::WindowCovering;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ClosureControl::Id: {
        using namespace app::Clusters::ClosureControl;
        switch (aPath.mEventId)
        {
        case Events::OperationalError::Id: {
            Events::OperationalError::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_errorState;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_errorState);

            auto iter_value_errorState_0 = cppValue.errorState.begin();
            while (iter_value_errorState_0.Next())
            {
                auto & entry_0 = iter_value_errorState_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_errorState, newElement_0);
            }

            jclass operationalErrorStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ClosureControlClusterOperationalErrorEvent",
                operationalErrorStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ClosureControlClusterOperationalErrorEvent");
                return nullptr;
            }

            jmethodID operationalErrorStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, operationalErrorStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;)V", &operationalErrorStructCtor);
            if (err != CHIP_NO_ERROR || operationalErrorStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ClosureControlClusterOperationalErrorEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(operationalErrorStructClass, operationalErrorStructCtor, value_errorState);

            return value;
        }
        case Events::MovementCompleted::Id: {
            Events::MovementCompleted::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass movementCompletedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ClosureControlClusterMovementCompletedEvent",
                movementCompletedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ClosureControlClusterMovementCompletedEvent");
                return nullptr;
            }

            jmethodID movementCompletedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, movementCompletedStructClass, "<init>", "()V",
                                                                &movementCompletedStructCtor);
            if (err != CHIP_NO_ERROR || movementCompletedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ClosureControlClusterMovementCompletedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(movementCompletedStructClass, movementCompletedStructCtor);

            return value;
        }
        case Events::EngageStateChanged::Id: {
            Events::EngageStateChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_engageValue;
            std::string value_engageValueClassName     = "java/lang/Boolean";
            std::string value_engageValueCtorSignature = "(Z)V";
            jboolean jnivalue_engageValue              = static_cast<jboolean>(cppValue.engageValue);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_engageValueClassName.c_str(), value_engageValueCtorSignature.c_str(), jnivalue_engageValue,
                value_engageValue);

            jclass engageStateChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ClosureControlClusterEngageStateChangedEvent",
                engageStateChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ClosureControlClusterEngageStateChangedEvent");
                return nullptr;
            }

            jmethodID engageStateChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, engageStateChangedStructClass, "<init>",
                                                                "(Ljava/lang/Boolean;)V", &engageStateChangedStructCtor);
            if (err != CHIP_NO_ERROR || engageStateChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ClosureControlClusterEngageStateChangedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(engageStateChangedStructClass, engageStateChangedStructCtor, value_engageValue);

            return value;
        }
        case Events::SecureStateChanged::Id: {
            Events::SecureStateChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_secureValue;
            std::string value_secureValueClassName     = "java/lang/Boolean";
            std::string value_secureValueCtorSignature = "(Z)V";
            jboolean jnivalue_secureValue              = static_cast<jboolean>(cppValue.secureValue);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_secureValueClassName.c_str(), value_secureValueCtorSignature.c_str(), jnivalue_secureValue,
                value_secureValue);

            jclass secureStateChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ClosureControlClusterSecureStateChangedEvent",
                secureStateChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ClosureControlClusterSecureStateChangedEvent");
                return nullptr;
            }

            jmethodID secureStateChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, secureStateChangedStructClass, "<init>",
                                                                "(Ljava/lang/Boolean;)V", &secureStateChangedStructCtor);
            if (err != CHIP_NO_ERROR || secureStateChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ClosureControlClusterSecureStateChangedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(secureStateChangedStructClass, secureStateChangedStructCtor, value_secureValue);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ClosureDimension::Id: {
        using namespace app::Clusters::ClosureDimension;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ServiceArea::Id: {
        using namespace app::Clusters::ServiceArea;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::PumpConfigurationAndControl::Id: {
        using namespace app::Clusters::PumpConfigurationAndControl;
        switch (aPath.mEventId)
        {
        case Events::SupplyVoltageLow::Id: {
            Events::SupplyVoltageLow::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass supplyVoltageLowStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterSupplyVoltageLowEvent",
                supplyVoltageLowStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterSupplyVoltageLowEvent");
                return nullptr;
            }

            jmethodID supplyVoltageLowStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, supplyVoltageLowStructClass, "<init>", "()V",
                                                                &supplyVoltageLowStructCtor);
            if (err != CHIP_NO_ERROR || supplyVoltageLowStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$PumpConfigurationAndControlClusterSupplyVoltageLowEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(supplyVoltageLowStructClass, supplyVoltageLowStructCtor);

            return value;
        }
        case Events::SupplyVoltageHigh::Id: {
            Events::SupplyVoltageHigh::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass supplyVoltageHighStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterSupplyVoltageHighEvent",
                supplyVoltageHighStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterSupplyVoltageHighEvent");
                return nullptr;
            }

            jmethodID supplyVoltageHighStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, supplyVoltageHighStructClass, "<init>", "()V",
                                                                &supplyVoltageHighStructCtor);
            if (err != CHIP_NO_ERROR || supplyVoltageHighStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$PumpConfigurationAndControlClusterSupplyVoltageHighEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(supplyVoltageHighStructClass, supplyVoltageHighStructCtor);

            return value;
        }
        case Events::PowerMissingPhase::Id: {
            Events::PowerMissingPhase::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass powerMissingPhaseStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterPowerMissingPhaseEvent",
                powerMissingPhaseStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterPowerMissingPhaseEvent");
                return nullptr;
            }

            jmethodID powerMissingPhaseStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, powerMissingPhaseStructClass, "<init>", "()V",
                                                                &powerMissingPhaseStructCtor);
            if (err != CHIP_NO_ERROR || powerMissingPhaseStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$PumpConfigurationAndControlClusterPowerMissingPhaseEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(powerMissingPhaseStructClass, powerMissingPhaseStructCtor);

            return value;
        }
        case Events::SystemPressureLow::Id: {
            Events::SystemPressureLow::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass systemPressureLowStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterSystemPressureLowEvent",
                systemPressureLowStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterSystemPressureLowEvent");
                return nullptr;
            }

            jmethodID systemPressureLowStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, systemPressureLowStructClass, "<init>", "()V",
                                                                &systemPressureLowStructCtor);
            if (err != CHIP_NO_ERROR || systemPressureLowStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$PumpConfigurationAndControlClusterSystemPressureLowEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(systemPressureLowStructClass, systemPressureLowStructCtor);

            return value;
        }
        case Events::SystemPressureHigh::Id: {
            Events::SystemPressureHigh::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass systemPressureHighStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterSystemPressureHighEvent",
                systemPressureHighStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterSystemPressureHighEvent");
                return nullptr;
            }

            jmethodID systemPressureHighStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, systemPressureHighStructClass, "<init>", "()V",
                                                                &systemPressureHighStructCtor);
            if (err != CHIP_NO_ERROR || systemPressureHighStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$PumpConfigurationAndControlClusterSystemPressureHighEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(systemPressureHighStructClass, systemPressureHighStructCtor);

            return value;
        }
        case Events::DryRunning::Id: {
            Events::DryRunning::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass dryRunningStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterDryRunningEvent",
                dryRunningStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterDryRunningEvent");
                return nullptr;
            }

            jmethodID dryRunningStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, dryRunningStructClass, "<init>", "()V", &dryRunningStructCtor);
            if (err != CHIP_NO_ERROR || dryRunningStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$PumpConfigurationAndControlClusterDryRunningEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(dryRunningStructClass, dryRunningStructCtor);

            return value;
        }
        case Events::MotorTemperatureHigh::Id: {
            Events::MotorTemperatureHigh::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass motorTemperatureHighStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterMotorTemperatureHighEvent",
                motorTemperatureHighStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterMotorTemperatureHighEvent");
                return nullptr;
            }

            jmethodID motorTemperatureHighStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, motorTemperatureHighStructClass, "<init>", "()V",
                                                                &motorTemperatureHighStructCtor);
            if (err != CHIP_NO_ERROR || motorTemperatureHighStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$PumpConfigurationAndControlClusterMotorTemperatureHighEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(motorTemperatureHighStructClass, motorTemperatureHighStructCtor);

            return value;
        }
        case Events::PumpMotorFatalFailure::Id: {
            Events::PumpMotorFatalFailure::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass pumpMotorFatalFailureStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterPumpMotorFatalFailureEvent",
                pumpMotorFatalFailureStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterPumpMotorFatalFailureEvent");
                return nullptr;
            }

            jmethodID pumpMotorFatalFailureStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, pumpMotorFatalFailureStructClass, "<init>", "()V",
                                                                &pumpMotorFatalFailureStructCtor);
            if (err != CHIP_NO_ERROR || pumpMotorFatalFailureStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$PumpConfigurationAndControlClusterPumpMotorFatalFailureEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(pumpMotorFatalFailureStructClass, pumpMotorFatalFailureStructCtor);

            return value;
        }
        case Events::ElectronicTemperatureHigh::Id: {
            Events::ElectronicTemperatureHigh::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass electronicTemperatureHighStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterElectronicTemperatureHighEvent",
                electronicTemperatureHighStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(
                    Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterElectronicTemperatureHighEvent");
                return nullptr;
            }

            jmethodID electronicTemperatureHighStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, electronicTemperatureHighStructClass, "<init>", "()V",
                                                                &electronicTemperatureHighStructCtor);
            if (err != CHIP_NO_ERROR || electronicTemperatureHighStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$PumpConfigurationAndControlClusterElectronicTemperatureHighEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(electronicTemperatureHighStructClass, electronicTemperatureHighStructCtor);

            return value;
        }
        case Events::PumpBlocked::Id: {
            Events::PumpBlocked::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass pumpBlockedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterPumpBlockedEvent",
                pumpBlockedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterPumpBlockedEvent");
                return nullptr;
            }

            jmethodID pumpBlockedStructCtor;
            err =
                chip::JniReferences::GetInstance().FindMethod(env, pumpBlockedStructClass, "<init>", "()V", &pumpBlockedStructCtor);
            if (err != CHIP_NO_ERROR || pumpBlockedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$PumpConfigurationAndControlClusterPumpBlockedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(pumpBlockedStructClass, pumpBlockedStructCtor);

            return value;
        }
        case Events::SensorFailure::Id: {
            Events::SensorFailure::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass sensorFailureStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterSensorFailureEvent",
                sensorFailureStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterSensorFailureEvent");
                return nullptr;
            }

            jmethodID sensorFailureStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, sensorFailureStructClass, "<init>", "()V",
                                                                &sensorFailureStructCtor);
            if (err != CHIP_NO_ERROR || sensorFailureStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$PumpConfigurationAndControlClusterSensorFailureEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(sensorFailureStructClass, sensorFailureStructCtor);

            return value;
        }
        case Events::ElectronicNonFatalFailure::Id: {
            Events::ElectronicNonFatalFailure::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass electronicNonFatalFailureStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterElectronicNonFatalFailureEvent",
                electronicNonFatalFailureStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(
                    Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterElectronicNonFatalFailureEvent");
                return nullptr;
            }

            jmethodID electronicNonFatalFailureStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, electronicNonFatalFailureStructClass, "<init>", "()V",
                                                                &electronicNonFatalFailureStructCtor);
            if (err != CHIP_NO_ERROR || electronicNonFatalFailureStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$PumpConfigurationAndControlClusterElectronicNonFatalFailureEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(electronicNonFatalFailureStructClass, electronicNonFatalFailureStructCtor);

            return value;
        }
        case Events::ElectronicFatalFailure::Id: {
            Events::ElectronicFatalFailure::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass electronicFatalFailureStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterElectronicFatalFailureEvent",
                electronicFatalFailureStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterElectronicFatalFailureEvent");
                return nullptr;
            }

            jmethodID electronicFatalFailureStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, electronicFatalFailureStructClass, "<init>", "()V",
                                                                &electronicFatalFailureStructCtor);
            if (err != CHIP_NO_ERROR || electronicFatalFailureStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$PumpConfigurationAndControlClusterElectronicFatalFailureEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(electronicFatalFailureStructClass, electronicFatalFailureStructCtor);

            return value;
        }
        case Events::GeneralFault::Id: {
            Events::GeneralFault::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass generalFaultStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterGeneralFaultEvent",
                generalFaultStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterGeneralFaultEvent");
                return nullptr;
            }

            jmethodID generalFaultStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, generalFaultStructClass, "<init>", "()V",
                                                                &generalFaultStructCtor);
            if (err != CHIP_NO_ERROR || generalFaultStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$PumpConfigurationAndControlClusterGeneralFaultEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(generalFaultStructClass, generalFaultStructCtor);

            return value;
        }
        case Events::Leakage::Id: {
            Events::Leakage::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass leakageStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterLeakageEvent", leakageStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterLeakageEvent");
                return nullptr;
            }

            jmethodID leakageStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, leakageStructClass, "<init>", "()V", &leakageStructCtor);
            if (err != CHIP_NO_ERROR || leakageStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$PumpConfigurationAndControlClusterLeakageEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(leakageStructClass, leakageStructCtor);

            return value;
        }
        case Events::AirDetection::Id: {
            Events::AirDetection::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass airDetectionStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterAirDetectionEvent",
                airDetectionStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterAirDetectionEvent");
                return nullptr;
            }

            jmethodID airDetectionStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, airDetectionStructClass, "<init>", "()V",
                                                                &airDetectionStructCtor);
            if (err != CHIP_NO_ERROR || airDetectionStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$PumpConfigurationAndControlClusterAirDetectionEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(airDetectionStructClass, airDetectionStructCtor);

            return value;
        }
        case Events::TurbineOperation::Id: {
            Events::TurbineOperation::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass turbineOperationStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PumpConfigurationAndControlClusterTurbineOperationEvent",
                turbineOperationStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PumpConfigurationAndControlClusterTurbineOperationEvent");
                return nullptr;
            }

            jmethodID turbineOperationStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, turbineOperationStructClass, "<init>", "()V",
                                                                &turbineOperationStructCtor);
            if (err != CHIP_NO_ERROR || turbineOperationStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$PumpConfigurationAndControlClusterTurbineOperationEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(turbineOperationStructClass, turbineOperationStructCtor);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Thermostat::Id: {
        using namespace app::Clusters::Thermostat;
        switch (aPath.mEventId)
        {
        case Events::SystemModeChange::Id: {
            Events::SystemModeChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousSystemMode;
            if (!cppValue.previousSystemMode.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_previousSystemMode);
            }
            else
            {
                jobject value_previousSystemModeInsideOptional;
                std::string value_previousSystemModeInsideOptionalClassName     = "java/lang/Integer";
                std::string value_previousSystemModeInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_previousSystemModeInsideOptional = static_cast<jint>(cppValue.previousSystemMode.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_previousSystemModeInsideOptionalClassName.c_str(),
                    value_previousSystemModeInsideOptionalCtorSignature.c_str(), jnivalue_previousSystemModeInsideOptional,
                    value_previousSystemModeInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_previousSystemModeInsideOptional,
                                                                                           value_previousSystemMode);
            }

            jobject value_currentSystemMode;
            std::string value_currentSystemModeClassName     = "java/lang/Integer";
            std::string value_currentSystemModeCtorSignature = "(I)V";
            jint jnivalue_currentSystemMode                  = static_cast<jint>(cppValue.currentSystemMode);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_currentSystemModeClassName.c_str(), value_currentSystemModeCtorSignature.c_str(), jnivalue_currentSystemMode,
                value_currentSystemMode);

            jclass systemModeChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThermostatClusterSystemModeChangeEvent", systemModeChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThermostatClusterSystemModeChangeEvent");
                return nullptr;
            }

            jmethodID systemModeChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, systemModeChangeStructClass, "<init>",
                                                                "(Ljava/util/Optional;Ljava/lang/Integer;)V",
                                                                &systemModeChangeStructCtor);
            if (err != CHIP_NO_ERROR || systemModeChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ThermostatClusterSystemModeChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(systemModeChangeStructClass, systemModeChangeStructCtor, value_previousSystemMode,
                                           value_currentSystemMode);

            return value;
        }
        case Events::LocalTemperatureChange::Id: {
            Events::LocalTemperatureChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_currentLocalTemperature;
            if (cppValue.currentLocalTemperature.IsNull())
            {
                value_currentLocalTemperature = nullptr;
            }
            else
            {
                std::string value_currentLocalTemperatureClassName     = "java/lang/Integer";
                std::string value_currentLocalTemperatureCtorSignature = "(I)V";
                jint jnivalue_currentLocalTemperature = static_cast<jint>(cppValue.currentLocalTemperature.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_currentLocalTemperatureClassName.c_str(), value_currentLocalTemperatureCtorSignature.c_str(),
                    jnivalue_currentLocalTemperature, value_currentLocalTemperature);
            }

            jclass localTemperatureChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThermostatClusterLocalTemperatureChangeEvent",
                localTemperatureChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThermostatClusterLocalTemperatureChangeEvent");
                return nullptr;
            }

            jmethodID localTemperatureChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, localTemperatureChangeStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &localTemperatureChangeStructCtor);
            if (err != CHIP_NO_ERROR || localTemperatureChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ThermostatClusterLocalTemperatureChangeEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(localTemperatureChangeStructClass, localTemperatureChangeStructCtor, value_currentLocalTemperature);

            return value;
        }
        case Events::OccupancyChange::Id: {
            Events::OccupancyChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousOccupancy;
            if (!cppValue.previousOccupancy.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_previousOccupancy);
            }
            else
            {
                jobject value_previousOccupancyInsideOptional;
                std::string value_previousOccupancyInsideOptionalClassName     = "java/lang/Integer";
                std::string value_previousOccupancyInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_previousOccupancyInsideOptional = static_cast<jint>(cppValue.previousOccupancy.Value().Raw());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_previousOccupancyInsideOptionalClassName.c_str(),
                    value_previousOccupancyInsideOptionalCtorSignature.c_str(), jnivalue_previousOccupancyInsideOptional,
                    value_previousOccupancyInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_previousOccupancyInsideOptional,
                                                                                           value_previousOccupancy);
            }

            jobject value_currentOccupancy;
            std::string value_currentOccupancyClassName     = "java/lang/Integer";
            std::string value_currentOccupancyCtorSignature = "(I)V";
            jint jnivalue_currentOccupancy                  = static_cast<jint>(cppValue.currentOccupancy.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_currentOccupancyClassName.c_str(), value_currentOccupancyCtorSignature.c_str(), jnivalue_currentOccupancy,
                value_currentOccupancy);

            jclass occupancyChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThermostatClusterOccupancyChangeEvent", occupancyChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThermostatClusterOccupancyChangeEvent");
                return nullptr;
            }

            jmethodID occupancyChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, occupancyChangeStructClass, "<init>",
                                                                "(Ljava/util/Optional;Ljava/lang/Integer;)V",
                                                                &occupancyChangeStructCtor);
            if (err != CHIP_NO_ERROR || occupancyChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ThermostatClusterOccupancyChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(occupancyChangeStructClass, occupancyChangeStructCtor, value_previousOccupancy,
                                           value_currentOccupancy);

            return value;
        }
        case Events::SetpointChange::Id: {
            Events::SetpointChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_systemMode;
            std::string value_systemModeClassName     = "java/lang/Integer";
            std::string value_systemModeCtorSignature = "(I)V";
            jint jnivalue_systemMode                  = static_cast<jint>(cppValue.systemMode);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_systemModeClassName.c_str(), value_systemModeCtorSignature.c_str(), jnivalue_systemMode, value_systemMode);

            jobject value_occupancy;
            if (!cppValue.occupancy.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_occupancy);
            }
            else
            {
                jobject value_occupancyInsideOptional;
                std::string value_occupancyInsideOptionalClassName     = "java/lang/Integer";
                std::string value_occupancyInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_occupancyInsideOptional                  = static_cast<jint>(cppValue.occupancy.Value().Raw());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_occupancyInsideOptionalClassName.c_str(), value_occupancyInsideOptionalCtorSignature.c_str(),
                    jnivalue_occupancyInsideOptional, value_occupancyInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_occupancyInsideOptional,
                                                                                           value_occupancy);
            }

            jobject value_previousSetpoint;
            if (!cppValue.previousSetpoint.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_previousSetpoint);
            }
            else
            {
                jobject value_previousSetpointInsideOptional;
                std::string value_previousSetpointInsideOptionalClassName     = "java/lang/Integer";
                std::string value_previousSetpointInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_previousSetpointInsideOptional = static_cast<jint>(cppValue.previousSetpoint.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_previousSetpointInsideOptionalClassName.c_str(),
                    value_previousSetpointInsideOptionalCtorSignature.c_str(), jnivalue_previousSetpointInsideOptional,
                    value_previousSetpointInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_previousSetpointInsideOptional,
                                                                                           value_previousSetpoint);
            }

            jobject value_currentSetpoint;
            std::string value_currentSetpointClassName     = "java/lang/Integer";
            std::string value_currentSetpointCtorSignature = "(I)V";
            jint jnivalue_currentSetpoint                  = static_cast<jint>(cppValue.currentSetpoint);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_currentSetpointClassName.c_str(), value_currentSetpointCtorSignature.c_str(), jnivalue_currentSetpoint,
                value_currentSetpoint);

            jclass setpointChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThermostatClusterSetpointChangeEvent", setpointChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThermostatClusterSetpointChangeEvent");
                return nullptr;
            }

            jmethodID setpointChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, setpointChangeStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;Ljava/lang/Integer;)V", &setpointChangeStructCtor);
            if (err != CHIP_NO_ERROR || setpointChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ThermostatClusterSetpointChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(setpointChangeStructClass, setpointChangeStructCtor, value_systemMode, value_occupancy,
                                           value_previousSetpoint, value_currentSetpoint);

            return value;
        }
        case Events::RunningStateChange::Id: {
            Events::RunningStateChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousRunningState;
            if (!cppValue.previousRunningState.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_previousRunningState);
            }
            else
            {
                jobject value_previousRunningStateInsideOptional;
                std::string value_previousRunningStateInsideOptionalClassName     = "java/lang/Integer";
                std::string value_previousRunningStateInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_previousRunningStateInsideOptional = static_cast<jint>(cppValue.previousRunningState.Value().Raw());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_previousRunningStateInsideOptionalClassName.c_str(),
                    value_previousRunningStateInsideOptionalCtorSignature.c_str(), jnivalue_previousRunningStateInsideOptional,
                    value_previousRunningStateInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_previousRunningStateInsideOptional,
                                                                                           value_previousRunningState);
            }

            jobject value_currentRunningState;
            std::string value_currentRunningStateClassName     = "java/lang/Integer";
            std::string value_currentRunningStateCtorSignature = "(I)V";
            jint jnivalue_currentRunningState                  = static_cast<jint>(cppValue.currentRunningState.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_currentRunningStateClassName.c_str(), value_currentRunningStateCtorSignature.c_str(),
                jnivalue_currentRunningState, value_currentRunningState);

            jclass runningStateChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThermostatClusterRunningStateChangeEvent",
                runningStateChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThermostatClusterRunningStateChangeEvent");
                return nullptr;
            }

            jmethodID runningStateChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, runningStateChangeStructClass, "<init>",
                                                                "(Ljava/util/Optional;Ljava/lang/Integer;)V",
                                                                &runningStateChangeStructCtor);
            if (err != CHIP_NO_ERROR || runningStateChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ThermostatClusterRunningStateChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(runningStateChangeStructClass, runningStateChangeStructCtor, value_previousRunningState,
                                           value_currentRunningState);

            return value;
        }
        case Events::RunningModeChange::Id: {
            Events::RunningModeChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousRunningMode;
            if (!cppValue.previousRunningMode.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_previousRunningMode);
            }
            else
            {
                jobject value_previousRunningModeInsideOptional;
                std::string value_previousRunningModeInsideOptionalClassName     = "java/lang/Integer";
                std::string value_previousRunningModeInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_previousRunningModeInsideOptional = static_cast<jint>(cppValue.previousRunningMode.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_previousRunningModeInsideOptionalClassName.c_str(),
                    value_previousRunningModeInsideOptionalCtorSignature.c_str(), jnivalue_previousRunningModeInsideOptional,
                    value_previousRunningModeInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_previousRunningModeInsideOptional,
                                                                                           value_previousRunningMode);
            }

            jobject value_currentRunningMode;
            std::string value_currentRunningModeClassName     = "java/lang/Integer";
            std::string value_currentRunningModeCtorSignature = "(I)V";
            jint jnivalue_currentRunningMode                  = static_cast<jint>(cppValue.currentRunningMode);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_currentRunningModeClassName.c_str(), value_currentRunningModeCtorSignature.c_str(),
                jnivalue_currentRunningMode, value_currentRunningMode);

            jclass runningModeChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThermostatClusterRunningModeChangeEvent",
                runningModeChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThermostatClusterRunningModeChangeEvent");
                return nullptr;
            }

            jmethodID runningModeChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, runningModeChangeStructClass, "<init>",
                                                                "(Ljava/util/Optional;Ljava/lang/Integer;)V",
                                                                &runningModeChangeStructCtor);
            if (err != CHIP_NO_ERROR || runningModeChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ThermostatClusterRunningModeChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(runningModeChangeStructClass, runningModeChangeStructCtor, value_previousRunningMode,
                                           value_currentRunningMode);

            return value;
        }
        case Events::ActiveScheduleChange::Id: {
            Events::ActiveScheduleChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousScheduleHandle;
            if (!cppValue.previousScheduleHandle.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_previousScheduleHandle);
            }
            else
            {
                jobject value_previousScheduleHandleInsideOptional;
                if (cppValue.previousScheduleHandle.Value().IsNull())
                {
                    value_previousScheduleHandleInsideOptional = nullptr;
                }
                else
                {
                    jbyteArray value_previousScheduleHandleInsideOptionalByteArray =
                        env->NewByteArray(static_cast<jsize>(cppValue.previousScheduleHandle.Value().Value().size()));
                    env->SetByteArrayRegion(
                        value_previousScheduleHandleInsideOptionalByteArray, 0,
                        static_cast<jsize>(cppValue.previousScheduleHandle.Value().Value().size()),
                        reinterpret_cast<const jbyte *>(cppValue.previousScheduleHandle.Value().Value().data()));
                    value_previousScheduleHandleInsideOptional = value_previousScheduleHandleInsideOptionalByteArray;
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_previousScheduleHandleInsideOptional, value_previousScheduleHandle);
            }

            jobject value_currentScheduleHandle;
            if (cppValue.currentScheduleHandle.IsNull())
            {
                value_currentScheduleHandle = nullptr;
            }
            else
            {
                jbyteArray value_currentScheduleHandleByteArray =
                    env->NewByteArray(static_cast<jsize>(cppValue.currentScheduleHandle.Value().size()));
                env->SetByteArrayRegion(value_currentScheduleHandleByteArray, 0,
                                        static_cast<jsize>(cppValue.currentScheduleHandle.Value().size()),
                                        reinterpret_cast<const jbyte *>(cppValue.currentScheduleHandle.Value().data()));
                value_currentScheduleHandle = value_currentScheduleHandleByteArray;
            }

            jclass activeScheduleChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThermostatClusterActiveScheduleChangeEvent",
                activeScheduleChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThermostatClusterActiveScheduleChangeEvent");
                return nullptr;
            }

            jmethodID activeScheduleChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, activeScheduleChangeStructClass, "<init>",
                                                                "(Ljava/util/Optional;[B)V", &activeScheduleChangeStructCtor);
            if (err != CHIP_NO_ERROR || activeScheduleChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ThermostatClusterActiveScheduleChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(activeScheduleChangeStructClass, activeScheduleChangeStructCtor,
                                           value_previousScheduleHandle, value_currentScheduleHandle);

            return value;
        }
        case Events::ActivePresetChange::Id: {
            Events::ActivePresetChange::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_previousPresetHandle;
            if (!cppValue.previousPresetHandle.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_previousPresetHandle);
            }
            else
            {
                jobject value_previousPresetHandleInsideOptional;
                if (cppValue.previousPresetHandle.Value().IsNull())
                {
                    value_previousPresetHandleInsideOptional = nullptr;
                }
                else
                {
                    jbyteArray value_previousPresetHandleInsideOptionalByteArray =
                        env->NewByteArray(static_cast<jsize>(cppValue.previousPresetHandle.Value().Value().size()));
                    env->SetByteArrayRegion(value_previousPresetHandleInsideOptionalByteArray, 0,
                                            static_cast<jsize>(cppValue.previousPresetHandle.Value().Value().size()),
                                            reinterpret_cast<const jbyte *>(cppValue.previousPresetHandle.Value().Value().data()));
                    value_previousPresetHandleInsideOptional = value_previousPresetHandleInsideOptionalByteArray;
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_previousPresetHandleInsideOptional,
                                                                                           value_previousPresetHandle);
            }

            jobject value_currentPresetHandle;
            if (cppValue.currentPresetHandle.IsNull())
            {
                value_currentPresetHandle = nullptr;
            }
            else
            {
                jbyteArray value_currentPresetHandleByteArray =
                    env->NewByteArray(static_cast<jsize>(cppValue.currentPresetHandle.Value().size()));
                env->SetByteArrayRegion(value_currentPresetHandleByteArray, 0,
                                        static_cast<jsize>(cppValue.currentPresetHandle.Value().size()),
                                        reinterpret_cast<const jbyte *>(cppValue.currentPresetHandle.Value().data()));
                value_currentPresetHandle = value_currentPresetHandleByteArray;
            }

            jclass activePresetChangeStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ThermostatClusterActivePresetChangeEvent",
                activePresetChangeStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ThermostatClusterActivePresetChangeEvent");
                return nullptr;
            }

            jmethodID activePresetChangeStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, activePresetChangeStructClass, "<init>",
                                                                "(Ljava/util/Optional;[B)V", &activePresetChangeStructCtor);
            if (err != CHIP_NO_ERROR || activePresetChangeStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ThermostatClusterActivePresetChangeEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(activePresetChangeStructClass, activePresetChangeStructCtor, value_previousPresetHandle,
                                           value_currentPresetHandle);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::FanControl::Id: {
        using namespace app::Clusters::FanControl;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ThermostatUserInterfaceConfiguration::Id: {
        using namespace app::Clusters::ThermostatUserInterfaceConfiguration;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Humidistat::Id: {
        using namespace app::Clusters::Humidistat;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ColorControl::Id: {
        using namespace app::Clusters::ColorControl;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::BallastConfiguration::Id: {
        using namespace app::Clusters::BallastConfiguration;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::DynamicLighting::Id: {
        using namespace app::Clusters::DynamicLighting;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::IlluminanceMeasurement::Id: {
        using namespace app::Clusters::IlluminanceMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TemperatureMeasurement::Id: {
        using namespace app::Clusters::TemperatureMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::PressureMeasurement::Id: {
        using namespace app::Clusters::PressureMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::FlowMeasurement::Id: {
        using namespace app::Clusters::FlowMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::RelativeHumidityMeasurement::Id: {
        using namespace app::Clusters::RelativeHumidityMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::OccupancySensing::Id: {
        using namespace app::Clusters::OccupancySensing;
        switch (aPath.mEventId)
        {
        case Events::OccupancyChanged::Id: {
            Events::OccupancyChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_occupancy;
            std::string value_occupancyClassName     = "java/lang/Integer";
            std::string value_occupancyCtorSignature = "(I)V";
            jint jnivalue_occupancy                  = static_cast<jint>(cppValue.occupancy.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_occupancyClassName.c_str(), value_occupancyCtorSignature.c_str(), jnivalue_occupancy, value_occupancy);

            jclass occupancyChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$OccupancySensingClusterOccupancyChangedEvent",
                occupancyChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$OccupancySensingClusterOccupancyChangedEvent");
                return nullptr;
            }

            jmethodID occupancyChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, occupancyChangedStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &occupancyChangedStructCtor);
            if (err != CHIP_NO_ERROR || occupancyChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$OccupancySensingClusterOccupancyChangedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(occupancyChangedStructClass, occupancyChangedStructCtor, value_occupancy);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::CarbonMonoxideConcentrationMeasurement::Id: {
        using namespace app::Clusters::CarbonMonoxideConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::CarbonDioxideConcentrationMeasurement::Id: {
        using namespace app::Clusters::CarbonDioxideConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::NitrogenDioxideConcentrationMeasurement::Id: {
        using namespace app::Clusters::NitrogenDioxideConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::OzoneConcentrationMeasurement::Id: {
        using namespace app::Clusters::OzoneConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Pm25ConcentrationMeasurement::Id: {
        using namespace app::Clusters::Pm25ConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::FormaldehydeConcentrationMeasurement::Id: {
        using namespace app::Clusters::FormaldehydeConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Pm1ConcentrationMeasurement::Id: {
        using namespace app::Clusters::Pm1ConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Pm10ConcentrationMeasurement::Id: {
        using namespace app::Clusters::Pm10ConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TotalVolatileOrganicCompoundsConcentrationMeasurement::Id: {
        using namespace app::Clusters::TotalVolatileOrganicCompoundsConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::RadonConcentrationMeasurement::Id: {
        using namespace app::Clusters::RadonConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::SoilMeasurement::Id: {
        using namespace app::Clusters::SoilMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::AmbientContextSensing::Id: {
        using namespace app::Clusters::AmbientContextSensing;
        switch (aPath.mEventId)
        {
        case Events::AmbientContextDetectStarted::Id: {
            Events::AmbientContextDetectStarted::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_ambientContextDetected;
            if (!cppValue.ambientContextDetected.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_ambientContextDetected);
            }
            else
            {
                jobject value_ambientContextDetectedInsideOptional;
                jobject value_ambientContextDetectedInsideOptional_ambientContextSensed;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(
                    value_ambientContextDetectedInsideOptional_ambientContextSensed);

                auto iter_value_ambientContextDetectedInsideOptional_ambientContextSensed_2 =
                    cppValue.ambientContextDetected.Value().ambientContextSensed.begin();
                while (iter_value_ambientContextDetectedInsideOptional_ambientContextSensed_2.Next())
                {
                    auto & entry_2 = iter_value_ambientContextDetectedInsideOptional_ambientContextSensed_2.GetValue();
                    jobject newElement_2;
                    jobject newElement_2_mfgCode;
                    if (entry_2.mfgCode.IsNull())
                    {
                        newElement_2_mfgCode = nullptr;
                    }
                    else
                    {
                        std::string newElement_2_mfgCodeClassName     = "java/lang/Integer";
                        std::string newElement_2_mfgCodeCtorSignature = "(I)V";
                        jint jninewElement_2_mfgCode                  = static_cast<jint>(entry_2.mfgCode.Value());
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            newElement_2_mfgCodeClassName.c_str(), newElement_2_mfgCodeCtorSignature.c_str(),
                            jninewElement_2_mfgCode, newElement_2_mfgCode);
                    }
                    jobject newElement_2_namespaceID;
                    std::string newElement_2_namespaceIDClassName     = "java/lang/Integer";
                    std::string newElement_2_namespaceIDCtorSignature = "(I)V";
                    jint jninewElement_2_namespaceID                  = static_cast<jint>(entry_2.namespaceID);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_2_namespaceIDClassName.c_str(), newElement_2_namespaceIDCtorSignature.c_str(),
                        jninewElement_2_namespaceID, newElement_2_namespaceID);
                    jobject newElement_2_tag;
                    std::string newElement_2_tagClassName     = "java/lang/Integer";
                    std::string newElement_2_tagCtorSignature = "(I)V";
                    jint jninewElement_2_tag                  = static_cast<jint>(entry_2.tag);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_2_tagClassName.c_str(), newElement_2_tagCtorSignature.c_str(), jninewElement_2_tag,
                        newElement_2_tag);
                    jobject newElement_2_label;
                    if (!entry_2.label.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, newElement_2_label);
                    }
                    else
                    {
                        jobject newElement_2_labelInsideOptional;
                        if (entry_2.label.Value().IsNull())
                        {
                            newElement_2_labelInsideOptional = nullptr;
                        }
                        else
                        {
                            LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(entry_2.label.Value().Value(),
                                                                                                 newElement_2_labelInsideOptional));
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(newElement_2_labelInsideOptional,
                                                                                                   newElement_2_label);
                    }

                    {
                        jclass semanticTagStructStructClass_3;
                        err = chip::JniReferences::GetInstance().GetLocalClassRef(
                            env, "chip/devicecontroller/ChipStructs$AmbientContextSensingClusterSemanticTagStruct",
                            semanticTagStructStructClass_3);
                        if (err != CHIP_NO_ERROR)
                        {
                            ChipLogError(Zcl, "Could not find class ChipStructs$AmbientContextSensingClusterSemanticTagStruct");
                            return nullptr;
                        }

                        jmethodID semanticTagStructStructCtor_3;
                        err = chip::JniReferences::GetInstance().FindMethod(
                            env, semanticTagStructStructClass_3, "<init>",
                            "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/util/Optional;)V",
                            &semanticTagStructStructCtor_3);
                        if (err != CHIP_NO_ERROR || semanticTagStructStructCtor_3 == nullptr)
                        {
                            ChipLogError(Zcl,
                                         "Could not find ChipStructs$AmbientContextSensingClusterSemanticTagStruct constructor");
                            return nullptr;
                        }

                        newElement_2 =
                            env->NewObject(semanticTagStructStructClass_3, semanticTagStructStructCtor_3, newElement_2_mfgCode,
                                           newElement_2_namespaceID, newElement_2_tag, newElement_2_label);
                    }
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(
                        value_ambientContextDetectedInsideOptional_ambientContextSensed, newElement_2);
                }
                jobject value_ambientContextDetectedInsideOptional_detectionConfidence;
                if (!cppValue.ambientContextDetected.Value().detectionConfidence.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        nullptr, value_ambientContextDetectedInsideOptional_detectionConfidence);
                }
                else
                {
                    jobject value_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptional;
                    if (cppValue.ambientContextDetected.Value().detectionConfidence.Value().IsNull())
                    {
                        value_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptional = nullptr;
                    }
                    else
                    {
                        std::string value_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptionalClassName =
                            "java/lang/Integer";
                        std::string value_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptionalCtorSignature =
                            "(I)V";
                        jint jnivalue_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptional =
                            static_cast<jint>(cppValue.ambientContextDetected.Value().detectionConfidence.Value().Value());
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            value_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptionalClassName.c_str(),
                            value_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptionalCtorSignature.c_str(),
                            jnivalue_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptional,
                            value_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptional);
                    }
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                        value_ambientContextDetectedInsideOptional_detectionConfidenceInsideOptional,
                        value_ambientContextDetectedInsideOptional_detectionConfidence);
                }

                {
                    jclass ambientContextTypeStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$AmbientContextSensingClusterAmbientContextTypeStruct",
                        ambientContextTypeStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl, "Could not find class ChipStructs$AmbientContextSensingClusterAmbientContextTypeStruct");
                        return nullptr;
                    }

                    jmethodID ambientContextTypeStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(env, ambientContextTypeStructStructClass_1, "<init>",
                                                                        "(Ljava/util/ArrayList;Ljava/util/Optional;)V",
                                                                        &ambientContextTypeStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || ambientContextTypeStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(Zcl,
                                     "Could not find ChipStructs$AmbientContextSensingClusterAmbientContextTypeStruct constructor");
                        return nullptr;
                    }

                    value_ambientContextDetectedInsideOptional =
                        env->NewObject(ambientContextTypeStructStructClass_1, ambientContextTypeStructStructCtor_1,
                                       value_ambientContextDetectedInsideOptional_ambientContextSensed,
                                       value_ambientContextDetectedInsideOptional_detectionConfidence);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_ambientContextDetectedInsideOptional, value_ambientContextDetected);
            }

            jobject value_objectCountThresholdReached;
            if (!cppValue.objectCountThresholdReached.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_objectCountThresholdReached);
            }
            else
            {
                jobject value_objectCountThresholdReachedInsideOptional;
                std::string value_objectCountThresholdReachedInsideOptionalClassName     = "java/lang/Boolean";
                std::string value_objectCountThresholdReachedInsideOptionalCtorSignature = "(Z)V";
                jboolean jnivalue_objectCountThresholdReachedInsideOptional =
                    static_cast<jboolean>(cppValue.objectCountThresholdReached.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                    value_objectCountThresholdReachedInsideOptionalClassName.c_str(),
                    value_objectCountThresholdReachedInsideOptionalCtorSignature.c_str(),
                    jnivalue_objectCountThresholdReachedInsideOptional, value_objectCountThresholdReachedInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_objectCountThresholdReachedInsideOptional, value_objectCountThresholdReached);
            }

            jobject value_objectCount;
            if (!cppValue.objectCount.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_objectCount);
            }
            else
            {
                jobject value_objectCountInsideOptional;
                std::string value_objectCountInsideOptionalClassName     = "java/lang/Integer";
                std::string value_objectCountInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_objectCountInsideOptional                  = static_cast<jint>(cppValue.objectCount.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_objectCountInsideOptionalClassName.c_str(), value_objectCountInsideOptionalCtorSignature.c_str(),
                    jnivalue_objectCountInsideOptional, value_objectCountInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_objectCountInsideOptional,
                                                                                           value_objectCount);
            }

            jclass ambientContextDetectStartedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AmbientContextSensingClusterAmbientContextDetectStartedEvent",
                ambientContextDetectStartedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$AmbientContextSensingClusterAmbientContextDetectStartedEvent");
                return nullptr;
            }

            jmethodID ambientContextDetectStartedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, ambientContextDetectStartedStructClass, "<init>",
                                                                "(Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &ambientContextDetectStartedStructCtor);
            if (err != CHIP_NO_ERROR || ambientContextDetectStartedStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$AmbientContextSensingClusterAmbientContextDetectStartedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(ambientContextDetectStartedStructClass, ambientContextDetectStartedStructCtor,
                                           value_ambientContextDetected, value_objectCountThresholdReached, value_objectCount);

            return value;
        }
        case Events::AmbientContextDetectEnded::Id: {
            Events::AmbientContextDetectEnded::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_eventStartTimePos;
            if (!cppValue.eventStartTimePos.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_eventStartTimePos);
            }
            else
            {
                jobject value_eventStartTimePosInsideOptional;
                std::string value_eventStartTimePosInsideOptionalClassName     = "java/lang/Long";
                std::string value_eventStartTimePosInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_eventStartTimePosInsideOptional = static_cast<jlong>(cppValue.eventStartTimePos.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_eventStartTimePosInsideOptionalClassName.c_str(),
                    value_eventStartTimePosInsideOptionalCtorSignature.c_str(), jnivalue_eventStartTimePosInsideOptional,
                    value_eventStartTimePosInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_eventStartTimePosInsideOptional,
                                                                                           value_eventStartTimePos);
            }

            jobject value_eventStartTimeSys;
            if (!cppValue.eventStartTimeSys.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_eventStartTimeSys);
            }
            else
            {
                jobject value_eventStartTimeSysInsideOptional;
                std::string value_eventStartTimeSysInsideOptionalClassName     = "java/lang/Long";
                std::string value_eventStartTimeSysInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_eventStartTimeSysInsideOptional = static_cast<jlong>(cppValue.eventStartTimeSys.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_eventStartTimeSysInsideOptionalClassName.c_str(),
                    value_eventStartTimeSysInsideOptionalCtorSignature.c_str(), jnivalue_eventStartTimeSysInsideOptional,
                    value_eventStartTimeSysInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_eventStartTimeSysInsideOptional,
                                                                                           value_eventStartTimeSys);
            }

            jclass ambientContextDetectEndedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AmbientContextSensingClusterAmbientContextDetectEndedEvent",
                ambientContextDetectEndedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$AmbientContextSensingClusterAmbientContextDetectEndedEvent");
                return nullptr;
            }

            jmethodID ambientContextDetectEndedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, ambientContextDetectEndedStructClass, "<init>",
                                                                "(Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &ambientContextDetectEndedStructCtor);
            if (err != CHIP_NO_ERROR || ambientContextDetectEndedStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$AmbientContextSensingClusterAmbientContextDetectEndedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(ambientContextDetectEndedStructClass, ambientContextDetectEndedStructCtor,
                                           value_eventStartTimePos, value_eventStartTimeSys);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::AmbientSensingUnion::Id: {
        using namespace app::Clusters::AmbientSensingUnion;
        switch (aPath.mEventId)
        {
        case Events::UnionContributorAdded::Id: {
            Events::UnionContributorAdded::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_addedContributor;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_addedContributor);

            auto iter_value_addedContributor_0 = cppValue.addedContributor.begin();
            while (iter_value_addedContributor_0.Next())
            {
                auto & entry_0 = iter_value_addedContributor_0.GetValue();
                jobject newElement_0;
                jobject newElement_0_contributorNodeID;
                if (entry_0.contributorNodeID.IsNull())
                {
                    newElement_0_contributorNodeID = nullptr;
                }
                else
                {
                    std::string newElement_0_contributorNodeIDClassName     = "java/lang/Long";
                    std::string newElement_0_contributorNodeIDCtorSignature = "(J)V";
                    jlong jninewElement_0_contributorNodeID                 = static_cast<jlong>(entry_0.contributorNodeID.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_contributorNodeIDClassName.c_str(), newElement_0_contributorNodeIDCtorSignature.c_str(),
                        jninewElement_0_contributorNodeID, newElement_0_contributorNodeID);
                }
                jobject newElement_0_contributorEndpointID;
                if (entry_0.contributorEndpointID.IsNull())
                {
                    newElement_0_contributorEndpointID = nullptr;
                }
                else
                {
                    std::string newElement_0_contributorEndpointIDClassName     = "java/lang/Integer";
                    std::string newElement_0_contributorEndpointIDCtorSignature = "(I)V";
                    jint jninewElement_0_contributorEndpointID = static_cast<jint>(entry_0.contributorEndpointID.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_0_contributorEndpointIDClassName.c_str(),
                        newElement_0_contributorEndpointIDCtorSignature.c_str(), jninewElement_0_contributorEndpointID,
                        newElement_0_contributorEndpointID);
                }
                jobject newElement_0_contributorName;
                if (entry_0.contributorName.IsNull())
                {
                    newElement_0_contributorName = nullptr;
                }
                else
                {
                    LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(entry_0.contributorName.Value(),
                                                                                         newElement_0_contributorName));
                }
                jobject newElement_0_contributorStatus;
                std::string newElement_0_contributorStatusClassName     = "java/lang/Integer";
                std::string newElement_0_contributorStatusCtorSignature = "(I)V";
                jint jninewElement_0_contributorStatus                  = static_cast<jint>(entry_0.contributorStatus);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_contributorStatusClassName.c_str(), newElement_0_contributorStatusCtorSignature.c_str(),
                    jninewElement_0_contributorStatus, newElement_0_contributorStatus);
                jobject newElement_0_fabricIndex;
                std::string newElement_0_fabricIndexClassName     = "java/lang/Integer";
                std::string newElement_0_fabricIndexCtorSignature = "(I)V";
                jint jninewElement_0_fabricIndex                  = static_cast<jint>(entry_0.fabricIndex);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_fabricIndexClassName.c_str(), newElement_0_fabricIndexCtorSignature.c_str(),
                    jninewElement_0_fabricIndex, newElement_0_fabricIndex);

                {
                    jclass unionContributorStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$AmbientSensingUnionClusterUnionContributorStruct",
                        unionContributorStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl, "Could not find class ChipStructs$AmbientSensingUnionClusterUnionContributorStruct");
                        return nullptr;
                    }

                    jmethodID unionContributorStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, unionContributorStructStructClass_1, "<init>",
                        "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/String;Ljava/lang/Integer;Ljava/lang/Integer;)V",
                        &unionContributorStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || unionContributorStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(Zcl,
                                     "Could not find ChipStructs$AmbientSensingUnionClusterUnionContributorStruct constructor");
                        return nullptr;
                    }

                    newElement_0 =
                        env->NewObject(unionContributorStructStructClass_1, unionContributorStructStructCtor_1,
                                       newElement_0_contributorNodeID, newElement_0_contributorEndpointID,
                                       newElement_0_contributorName, newElement_0_contributorStatus, newElement_0_fabricIndex);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_addedContributor, newElement_0);
            }

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass unionContributorAddedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AmbientSensingUnionClusterUnionContributorAddedEvent",
                unionContributorAddedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AmbientSensingUnionClusterUnionContributorAddedEvent");
                return nullptr;
            }

            jmethodID unionContributorAddedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, unionContributorAddedStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/lang/Integer;)V",
                                                                &unionContributorAddedStructCtor);
            if (err != CHIP_NO_ERROR || unionContributorAddedStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$AmbientSensingUnionClusterUnionContributorAddedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(unionContributorAddedStructClass, unionContributorAddedStructCtor,
                                           value_addedContributor, value_fabricIndex);

            return value;
        }
        case Events::UnionContributorRemoved::Id: {
            Events::UnionContributorRemoved::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_removedContributor;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_removedContributor);

            auto iter_value_removedContributor_0 = cppValue.removedContributor.begin();
            while (iter_value_removedContributor_0.Next())
            {
                auto & entry_0 = iter_value_removedContributor_0.GetValue();
                jobject newElement_0;
                jobject newElement_0_contributorNodeID;
                if (entry_0.contributorNodeID.IsNull())
                {
                    newElement_0_contributorNodeID = nullptr;
                }
                else
                {
                    std::string newElement_0_contributorNodeIDClassName     = "java/lang/Long";
                    std::string newElement_0_contributorNodeIDCtorSignature = "(J)V";
                    jlong jninewElement_0_contributorNodeID                 = static_cast<jlong>(entry_0.contributorNodeID.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_contributorNodeIDClassName.c_str(), newElement_0_contributorNodeIDCtorSignature.c_str(),
                        jninewElement_0_contributorNodeID, newElement_0_contributorNodeID);
                }
                jobject newElement_0_contributorEndpointID;
                if (entry_0.contributorEndpointID.IsNull())
                {
                    newElement_0_contributorEndpointID = nullptr;
                }
                else
                {
                    std::string newElement_0_contributorEndpointIDClassName     = "java/lang/Integer";
                    std::string newElement_0_contributorEndpointIDCtorSignature = "(I)V";
                    jint jninewElement_0_contributorEndpointID = static_cast<jint>(entry_0.contributorEndpointID.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_0_contributorEndpointIDClassName.c_str(),
                        newElement_0_contributorEndpointIDCtorSignature.c_str(), jninewElement_0_contributorEndpointID,
                        newElement_0_contributorEndpointID);
                }
                jobject newElement_0_contributorName;
                if (entry_0.contributorName.IsNull())
                {
                    newElement_0_contributorName = nullptr;
                }
                else
                {
                    LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(entry_0.contributorName.Value(),
                                                                                         newElement_0_contributorName));
                }
                jobject newElement_0_contributorStatus;
                std::string newElement_0_contributorStatusClassName     = "java/lang/Integer";
                std::string newElement_0_contributorStatusCtorSignature = "(I)V";
                jint jninewElement_0_contributorStatus                  = static_cast<jint>(entry_0.contributorStatus);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_contributorStatusClassName.c_str(), newElement_0_contributorStatusCtorSignature.c_str(),
                    jninewElement_0_contributorStatus, newElement_0_contributorStatus);
                jobject newElement_0_fabricIndex;
                std::string newElement_0_fabricIndexClassName     = "java/lang/Integer";
                std::string newElement_0_fabricIndexCtorSignature = "(I)V";
                jint jninewElement_0_fabricIndex                  = static_cast<jint>(entry_0.fabricIndex);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_fabricIndexClassName.c_str(), newElement_0_fabricIndexCtorSignature.c_str(),
                    jninewElement_0_fabricIndex, newElement_0_fabricIndex);

                {
                    jclass unionContributorStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$AmbientSensingUnionClusterUnionContributorStruct",
                        unionContributorStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl, "Could not find class ChipStructs$AmbientSensingUnionClusterUnionContributorStruct");
                        return nullptr;
                    }

                    jmethodID unionContributorStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, unionContributorStructStructClass_1, "<init>",
                        "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/String;Ljava/lang/Integer;Ljava/lang/Integer;)V",
                        &unionContributorStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || unionContributorStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(Zcl,
                                     "Could not find ChipStructs$AmbientSensingUnionClusterUnionContributorStruct constructor");
                        return nullptr;
                    }

                    newElement_0 =
                        env->NewObject(unionContributorStructStructClass_1, unionContributorStructStructCtor_1,
                                       newElement_0_contributorNodeID, newElement_0_contributorEndpointID,
                                       newElement_0_contributorName, newElement_0_contributorStatus, newElement_0_fabricIndex);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_removedContributor, newElement_0);
            }

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass unionContributorRemovedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AmbientSensingUnionClusterUnionContributorRemovedEvent",
                unionContributorRemovedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AmbientSensingUnionClusterUnionContributorRemovedEvent");
                return nullptr;
            }

            jmethodID unionContributorRemovedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, unionContributorRemovedStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/lang/Integer;)V",
                                                                &unionContributorRemovedStructCtor);
            if (err != CHIP_NO_ERROR || unionContributorRemovedStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$AmbientSensingUnionClusterUnionContributorRemovedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(unionContributorRemovedStructClass, unionContributorRemovedStructCtor,
                                           value_removedContributor, value_fabricIndex);

            return value;
        }
        case Events::UnionContributorStatusChanged::Id: {
            Events::UnionContributorStatusChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_contributorStatusChange;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_contributorStatusChange);

            auto iter_value_contributorStatusChange_0 = cppValue.contributorStatusChange.begin();
            while (iter_value_contributorStatusChange_0.Next())
            {
                auto & entry_0 = iter_value_contributorStatusChange_0.GetValue();
                jobject newElement_0;
                jobject newElement_0_contributorNodeID;
                if (entry_0.contributorNodeID.IsNull())
                {
                    newElement_0_contributorNodeID = nullptr;
                }
                else
                {
                    std::string newElement_0_contributorNodeIDClassName     = "java/lang/Long";
                    std::string newElement_0_contributorNodeIDCtorSignature = "(J)V";
                    jlong jninewElement_0_contributorNodeID                 = static_cast<jlong>(entry_0.contributorNodeID.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_0_contributorNodeIDClassName.c_str(), newElement_0_contributorNodeIDCtorSignature.c_str(),
                        jninewElement_0_contributorNodeID, newElement_0_contributorNodeID);
                }
                jobject newElement_0_contributorEndpointID;
                if (entry_0.contributorEndpointID.IsNull())
                {
                    newElement_0_contributorEndpointID = nullptr;
                }
                else
                {
                    std::string newElement_0_contributorEndpointIDClassName     = "java/lang/Integer";
                    std::string newElement_0_contributorEndpointIDCtorSignature = "(I)V";
                    jint jninewElement_0_contributorEndpointID = static_cast<jint>(entry_0.contributorEndpointID.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_0_contributorEndpointIDClassName.c_str(),
                        newElement_0_contributorEndpointIDCtorSignature.c_str(), jninewElement_0_contributorEndpointID,
                        newElement_0_contributorEndpointID);
                }
                jobject newElement_0_contributorName;
                if (entry_0.contributorName.IsNull())
                {
                    newElement_0_contributorName = nullptr;
                }
                else
                {
                    LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(entry_0.contributorName.Value(),
                                                                                         newElement_0_contributorName));
                }
                jobject newElement_0_previousContributorStatus;
                std::string newElement_0_previousContributorStatusClassName     = "java/lang/Integer";
                std::string newElement_0_previousContributorStatusCtorSignature = "(I)V";
                jint jninewElement_0_previousContributorStatus = static_cast<jint>(entry_0.previousContributorStatus);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_previousContributorStatusClassName.c_str(),
                    newElement_0_previousContributorStatusCtorSignature.c_str(), jninewElement_0_previousContributorStatus,
                    newElement_0_previousContributorStatus);
                jobject newElement_0_currentContributorStatus;
                std::string newElement_0_currentContributorStatusClassName     = "java/lang/Integer";
                std::string newElement_0_currentContributorStatusCtorSignature = "(I)V";
                jint jninewElement_0_currentContributorStatus = static_cast<jint>(entry_0.currentContributorStatus);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_currentContributorStatusClassName.c_str(),
                    newElement_0_currentContributorStatusCtorSignature.c_str(), jninewElement_0_currentContributorStatus,
                    newElement_0_currentContributorStatus);
                jobject newElement_0_fabricIndex;
                std::string newElement_0_fabricIndexClassName     = "java/lang/Integer";
                std::string newElement_0_fabricIndexCtorSignature = "(I)V";
                jint jninewElement_0_fabricIndex                  = static_cast<jint>(entry_0.fabricIndex);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_fabricIndexClassName.c_str(), newElement_0_fabricIndexCtorSignature.c_str(),
                    jninewElement_0_fabricIndex, newElement_0_fabricIndex);

                {
                    jclass contributorStatusChangeStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$AmbientSensingUnionClusterContributorStatusChangeStruct",
                        contributorStatusChangeStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl,
                                     "Could not find class ChipStructs$AmbientSensingUnionClusterContributorStatusChangeStruct");
                        return nullptr;
                    }

                    jmethodID contributorStatusChangeStructStructCtor_1;
                    err =
                        chip::JniReferences::GetInstance().FindMethod(env, contributorStatusChangeStructStructClass_1, "<init>",
                                                                      "(Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/String;Ljava/"
                                                                      "lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;)V",
                                                                      &contributorStatusChangeStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || contributorStatusChangeStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(
                            Zcl, "Could not find ChipStructs$AmbientSensingUnionClusterContributorStatusChangeStruct constructor");
                        return nullptr;
                    }

                    newElement_0 = env->NewObject(
                        contributorStatusChangeStructStructClass_1, contributorStatusChangeStructStructCtor_1,
                        newElement_0_contributorNodeID, newElement_0_contributorEndpointID, newElement_0_contributorName,
                        newElement_0_previousContributorStatus, newElement_0_currentContributorStatus, newElement_0_fabricIndex);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_contributorStatusChange, newElement_0);
            }

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass unionContributorStatusChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AmbientSensingUnionClusterUnionContributorStatusChangedEvent",
                unionContributorStatusChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$AmbientSensingUnionClusterUnionContributorStatusChangedEvent");
                return nullptr;
            }

            jmethodID unionContributorStatusChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, unionContributorStatusChangedStructClass, "<init>",
                                                                "(Ljava/util/ArrayList;Ljava/lang/Integer;)V",
                                                                &unionContributorStatusChangedStructCtor);
            if (err != CHIP_NO_ERROR || unionContributorStatusChangedStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl,
                    "Could not find ChipEventStructs$AmbientSensingUnionClusterUnionContributorStatusChangedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(unionContributorStatusChangedStructClass, unionContributorStatusChangedStructCtor,
                                           value_contributorStatusChange, value_fabricIndex);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ProximityRanging::Id: {
        using namespace app::Clusters::ProximityRanging;
        switch (aPath.mEventId)
        {
        case Events::RangingResult::Id: {
            Events::RangingResult::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            std::string value_sessionIDClassName     = "java/lang/Integer";
            std::string value_sessionIDCtorSignature = "(I)V";
            jint jnivalue_sessionID                  = static_cast<jint>(cppValue.sessionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);

            jobject value_rangingResultData;
            jobject value_rangingResultData_wiFiDevIK;
            if (!cppValue.rangingResultData.wiFiDevIK.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_rangingResultData_wiFiDevIK);
            }
            else
            {
                jobject value_rangingResultData_wiFiDevIKInsideOptional;
                jbyteArray value_rangingResultData_wiFiDevIKInsideOptionalByteArray =
                    env->NewByteArray(static_cast<jsize>(cppValue.rangingResultData.wiFiDevIK.Value().size()));
                env->SetByteArrayRegion(value_rangingResultData_wiFiDevIKInsideOptionalByteArray, 0,
                                        static_cast<jsize>(cppValue.rangingResultData.wiFiDevIK.Value().size()),
                                        reinterpret_cast<const jbyte *>(cppValue.rangingResultData.wiFiDevIK.Value().data()));
                value_rangingResultData_wiFiDevIKInsideOptional = value_rangingResultData_wiFiDevIKInsideOptionalByteArray;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_wiFiDevIKInsideOptional, value_rangingResultData_wiFiDevIK);
            }
            jobject value_rangingResultData_BLEDeviceID;
            if (!cppValue.rangingResultData.BLEDeviceID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_rangingResultData_BLEDeviceID);
            }
            else
            {
                jobject value_rangingResultData_BLEDeviceIDInsideOptional;
                std::string value_rangingResultData_BLEDeviceIDInsideOptionalClassName     = "java/lang/Long";
                std::string value_rangingResultData_BLEDeviceIDInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_rangingResultData_BLEDeviceIDInsideOptional =
                    static_cast<jlong>(cppValue.rangingResultData.BLEDeviceID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_rangingResultData_BLEDeviceIDInsideOptionalClassName.c_str(),
                    value_rangingResultData_BLEDeviceIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_rangingResultData_BLEDeviceIDInsideOptional, value_rangingResultData_BLEDeviceIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_BLEDeviceIDInsideOptional, value_rangingResultData_BLEDeviceID);
            }
            jobject value_rangingResultData_BLTDevIK;
            if (!cppValue.rangingResultData.BLTDevIK.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_rangingResultData_BLTDevIK);
            }
            else
            {
                jobject value_rangingResultData_BLTDevIKInsideOptional;
                jbyteArray value_rangingResultData_BLTDevIKInsideOptionalByteArray =
                    env->NewByteArray(static_cast<jsize>(cppValue.rangingResultData.BLTDevIK.Value().size()));
                env->SetByteArrayRegion(value_rangingResultData_BLTDevIKInsideOptionalByteArray, 0,
                                        static_cast<jsize>(cppValue.rangingResultData.BLTDevIK.Value().size()),
                                        reinterpret_cast<const jbyte *>(cppValue.rangingResultData.BLTDevIK.Value().data()));
                value_rangingResultData_BLTDevIKInsideOptional = value_rangingResultData_BLTDevIKInsideOptionalByteArray;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_BLTDevIKInsideOptional, value_rangingResultData_BLTDevIK);
            }
            jobject value_rangingResultData_timeOfMeasurement;
            if (!cppValue.rangingResultData.timeOfMeasurement.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    nullptr, value_rangingResultData_timeOfMeasurement);
            }
            else
            {
                jobject value_rangingResultData_timeOfMeasurementInsideOptional;
                std::string value_rangingResultData_timeOfMeasurementInsideOptionalClassName     = "java/lang/Long";
                std::string value_rangingResultData_timeOfMeasurementInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_rangingResultData_timeOfMeasurementInsideOptional =
                    static_cast<jlong>(cppValue.rangingResultData.timeOfMeasurement.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_rangingResultData_timeOfMeasurementInsideOptionalClassName.c_str(),
                    value_rangingResultData_timeOfMeasurementInsideOptionalCtorSignature.c_str(),
                    jnivalue_rangingResultData_timeOfMeasurementInsideOptional,
                    value_rangingResultData_timeOfMeasurementInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_timeOfMeasurementInsideOptional, value_rangingResultData_timeOfMeasurement);
            }
            jobject value_rangingResultData_timeOfMeasurementOffset;
            if (!cppValue.rangingResultData.timeOfMeasurementOffset.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    nullptr, value_rangingResultData_timeOfMeasurementOffset);
            }
            else
            {
                jobject value_rangingResultData_timeOfMeasurementOffsetInsideOptional;
                std::string value_rangingResultData_timeOfMeasurementOffsetInsideOptionalClassName     = "java/lang/Long";
                std::string value_rangingResultData_timeOfMeasurementOffsetInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_rangingResultData_timeOfMeasurementOffsetInsideOptional =
                    static_cast<jlong>(cppValue.rangingResultData.timeOfMeasurementOffset.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_rangingResultData_timeOfMeasurementOffsetInsideOptionalClassName.c_str(),
                    value_rangingResultData_timeOfMeasurementOffsetInsideOptionalCtorSignature.c_str(),
                    jnivalue_rangingResultData_timeOfMeasurementOffsetInsideOptional,
                    value_rangingResultData_timeOfMeasurementOffsetInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_timeOfMeasurementOffsetInsideOptional, value_rangingResultData_timeOfMeasurementOffset);
            }
            jobject value_rangingResultData_distance;
            if (cppValue.rangingResultData.distance.IsNull())
            {
                value_rangingResultData_distance = nullptr;
            }
            else
            {
                std::string value_rangingResultData_distanceClassName     = "java/lang/Integer";
                std::string value_rangingResultData_distanceCtorSignature = "(I)V";
                jint jnivalue_rangingResultData_distance = static_cast<jint>(cppValue.rangingResultData.distance.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_rangingResultData_distanceClassName.c_str(), value_rangingResultData_distanceCtorSignature.c_str(),
                    jnivalue_rangingResultData_distance, value_rangingResultData_distance);
            }
            jobject value_rangingResultData_errorMargin;
            if (!cppValue.rangingResultData.errorMargin.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_rangingResultData_errorMargin);
            }
            else
            {
                jobject value_rangingResultData_errorMarginInsideOptional;
                std::string value_rangingResultData_errorMarginInsideOptionalClassName     = "java/lang/Integer";
                std::string value_rangingResultData_errorMarginInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_rangingResultData_errorMarginInsideOptional =
                    static_cast<jint>(cppValue.rangingResultData.errorMargin.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_rangingResultData_errorMarginInsideOptionalClassName.c_str(),
                    value_rangingResultData_errorMarginInsideOptionalCtorSignature.c_str(),
                    jnivalue_rangingResultData_errorMarginInsideOptional, value_rangingResultData_errorMarginInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_errorMarginInsideOptional, value_rangingResultData_errorMargin);
            }
            jobject value_rangingResultData_rdr;
            if (!cppValue.rangingResultData.rdr.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_rangingResultData_rdr);
            }
            else
            {
                jobject value_rangingResultData_rdrInsideOptional;
                jobject value_rangingResultData_rdrInsideOptional_azimuth;
                std::string value_rangingResultData_rdrInsideOptional_azimuthClassName     = "java/lang/Integer";
                std::string value_rangingResultData_rdrInsideOptional_azimuthCtorSignature = "(I)V";
                jint jnivalue_rangingResultData_rdrInsideOptional_azimuth =
                    static_cast<jint>(cppValue.rangingResultData.rdr.Value().azimuth);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_rangingResultData_rdrInsideOptional_azimuthClassName.c_str(),
                    value_rangingResultData_rdrInsideOptional_azimuthCtorSignature.c_str(),
                    jnivalue_rangingResultData_rdrInsideOptional_azimuth, value_rangingResultData_rdrInsideOptional_azimuth);
                jobject value_rangingResultData_rdrInsideOptional_elevation;
                std::string value_rangingResultData_rdrInsideOptional_elevationClassName     = "java/lang/Integer";
                std::string value_rangingResultData_rdrInsideOptional_elevationCtorSignature = "(I)V";
                jint jnivalue_rangingResultData_rdrInsideOptional_elevation =
                    static_cast<jint>(cppValue.rangingResultData.rdr.Value().elevation);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_rangingResultData_rdrInsideOptional_elevationClassName.c_str(),
                    value_rangingResultData_rdrInsideOptional_elevationCtorSignature.c_str(),
                    jnivalue_rangingResultData_rdrInsideOptional_elevation, value_rangingResultData_rdrInsideOptional_elevation);
                jobject value_rangingResultData_rdrInsideOptional_azimuthAccuracy;
                std::string value_rangingResultData_rdrInsideOptional_azimuthAccuracyClassName     = "java/lang/Integer";
                std::string value_rangingResultData_rdrInsideOptional_azimuthAccuracyCtorSignature = "(I)V";
                jint jnivalue_rangingResultData_rdrInsideOptional_azimuthAccuracy =
                    static_cast<jint>(cppValue.rangingResultData.rdr.Value().azimuthAccuracy);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_rangingResultData_rdrInsideOptional_azimuthAccuracyClassName.c_str(),
                    value_rangingResultData_rdrInsideOptional_azimuthAccuracyCtorSignature.c_str(),
                    jnivalue_rangingResultData_rdrInsideOptional_azimuthAccuracy,
                    value_rangingResultData_rdrInsideOptional_azimuthAccuracy);
                jobject value_rangingResultData_rdrInsideOptional_elevationAccuracy;
                std::string value_rangingResultData_rdrInsideOptional_elevationAccuracyClassName     = "java/lang/Integer";
                std::string value_rangingResultData_rdrInsideOptional_elevationAccuracyCtorSignature = "(I)V";
                jint jnivalue_rangingResultData_rdrInsideOptional_elevationAccuracy =
                    static_cast<jint>(cppValue.rangingResultData.rdr.Value().elevationAccuracy);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_rangingResultData_rdrInsideOptional_elevationAccuracyClassName.c_str(),
                    value_rangingResultData_rdrInsideOptional_elevationAccuracyCtorSignature.c_str(),
                    jnivalue_rangingResultData_rdrInsideOptional_elevationAccuracy,
                    value_rangingResultData_rdrInsideOptional_elevationAccuracy);
                jobject value_rangingResultData_rdrInsideOptional_reference;
                std::string value_rangingResultData_rdrInsideOptional_referenceClassName     = "java/lang/Integer";
                std::string value_rangingResultData_rdrInsideOptional_referenceCtorSignature = "(I)V";
                jint jnivalue_rangingResultData_rdrInsideOptional_reference =
                    static_cast<jint>(cppValue.rangingResultData.rdr.Value().reference);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_rangingResultData_rdrInsideOptional_referenceClassName.c_str(),
                    value_rangingResultData_rdrInsideOptional_referenceCtorSignature.c_str(),
                    jnivalue_rangingResultData_rdrInsideOptional_reference, value_rangingResultData_rdrInsideOptional_reference);

                {
                    jclass RDRStructStructClass_2;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$ProximityRangingClusterRDRStruct", RDRStructStructClass_2);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl, "Could not find class ChipStructs$ProximityRangingClusterRDRStruct");
                        return nullptr;
                    }

                    jmethodID RDRStructStructCtor_2;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, RDRStructStructClass_2, "<init>",
                        "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;)V",
                        &RDRStructStructCtor_2);
                    if (err != CHIP_NO_ERROR || RDRStructStructCtor_2 == nullptr)
                    {
                        ChipLogError(Zcl, "Could not find ChipStructs$ProximityRangingClusterRDRStruct constructor");
                        return nullptr;
                    }

                    value_rangingResultData_rdrInsideOptional = env->NewObject(
                        RDRStructStructClass_2, RDRStructStructCtor_2, value_rangingResultData_rdrInsideOptional_azimuth,
                        value_rangingResultData_rdrInsideOptional_elevation,
                        value_rangingResultData_rdrInsideOptional_azimuthAccuracy,
                        value_rangingResultData_rdrInsideOptional_elevationAccuracy,
                        value_rangingResultData_rdrInsideOptional_reference);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_rdrInsideOptional, value_rangingResultData_rdr);
            }
            jobject value_rangingResultData_detectedAttackLevel;
            if (!cppValue.rangingResultData.detectedAttackLevel.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    nullptr, value_rangingResultData_detectedAttackLevel);
            }
            else
            {
                jobject value_rangingResultData_detectedAttackLevelInsideOptional;
                std::string value_rangingResultData_detectedAttackLevelInsideOptionalClassName     = "java/lang/Integer";
                std::string value_rangingResultData_detectedAttackLevelInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_rangingResultData_detectedAttackLevelInsideOptional =
                    static_cast<jint>(cppValue.rangingResultData.detectedAttackLevel.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_rangingResultData_detectedAttackLevelInsideOptionalClassName.c_str(),
                    value_rangingResultData_detectedAttackLevelInsideOptionalCtorSignature.c_str(),
                    jnivalue_rangingResultData_detectedAttackLevelInsideOptional,
                    value_rangingResultData_detectedAttackLevelInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_detectedAttackLevelInsideOptional, value_rangingResultData_detectedAttackLevel);
            }
            jobject value_rangingResultData_rssi;
            if (!cppValue.rangingResultData.rssi.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_rangingResultData_rssi);
            }
            else
            {
                jobject value_rangingResultData_rssiInsideOptional;
                if (cppValue.rangingResultData.rssi.Value().IsNull())
                {
                    value_rangingResultData_rssiInsideOptional = nullptr;
                }
                else
                {
                    std::string value_rangingResultData_rssiInsideOptionalClassName     = "java/lang/Integer";
                    std::string value_rangingResultData_rssiInsideOptionalCtorSignature = "(I)V";
                    jint jnivalue_rangingResultData_rssiInsideOptional =
                        static_cast<jint>(cppValue.rangingResultData.rssi.Value().Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        value_rangingResultData_rssiInsideOptionalClassName.c_str(),
                        value_rangingResultData_rssiInsideOptionalCtorSignature.c_str(),
                        jnivalue_rangingResultData_rssiInsideOptional, value_rangingResultData_rssiInsideOptional);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_rssiInsideOptional, value_rangingResultData_rssi);
            }
            jobject value_rangingResultData_txPower;
            if (!cppValue.rangingResultData.txPower.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_rangingResultData_txPower);
            }
            else
            {
                jobject value_rangingResultData_txPowerInsideOptional;
                if (cppValue.rangingResultData.txPower.Value().IsNull())
                {
                    value_rangingResultData_txPowerInsideOptional = nullptr;
                }
                else
                {
                    std::string value_rangingResultData_txPowerInsideOptionalClassName     = "java/lang/Integer";
                    std::string value_rangingResultData_txPowerInsideOptionalCtorSignature = "(I)V";
                    jint jnivalue_rangingResultData_txPowerInsideOptional =
                        static_cast<jint>(cppValue.rangingResultData.txPower.Value().Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        value_rangingResultData_txPowerInsideOptionalClassName.c_str(),
                        value_rangingResultData_txPowerInsideOptionalCtorSignature.c_str(),
                        jnivalue_rangingResultData_txPowerInsideOptional, value_rangingResultData_txPowerInsideOptional);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_rangingResultData_txPowerInsideOptional, value_rangingResultData_txPower);
            }

            {
                jclass rangingMeasurementDataStructStructClass_0;
                err = chip::JniReferences::GetInstance().GetLocalClassRef(
                    env, "chip/devicecontroller/ChipStructs$ProximityRangingClusterRangingMeasurementDataStruct",
                    rangingMeasurementDataStructStructClass_0);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(Zcl, "Could not find class ChipStructs$ProximityRangingClusterRangingMeasurementDataStruct");
                    return nullptr;
                }

                jmethodID rangingMeasurementDataStructStructCtor_0;
                err = chip::JniReferences::GetInstance().FindMethod(
                    env, rangingMeasurementDataStructStructClass_0, "<init>",
                    "(Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/"
                    "lang/Integer;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/"
                    "Optional;)V",
                    &rangingMeasurementDataStructStructCtor_0);
                if (err != CHIP_NO_ERROR || rangingMeasurementDataStructStructCtor_0 == nullptr)
                {
                    ChipLogError(Zcl, "Could not find ChipStructs$ProximityRangingClusterRangingMeasurementDataStruct constructor");
                    return nullptr;
                }

                value_rangingResultData = env->NewObject(
                    rangingMeasurementDataStructStructClass_0, rangingMeasurementDataStructStructCtor_0,
                    value_rangingResultData_wiFiDevIK, value_rangingResultData_BLEDeviceID, value_rangingResultData_BLTDevIK,
                    value_rangingResultData_timeOfMeasurement, value_rangingResultData_timeOfMeasurementOffset,
                    value_rangingResultData_distance, value_rangingResultData_errorMargin, value_rangingResultData_rdr,
                    value_rangingResultData_detectedAttackLevel, value_rangingResultData_rssi, value_rangingResultData_txPower);
            }

            jclass rangingResultStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ProximityRangingClusterRangingResultEvent", rangingResultStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ProximityRangingClusterRangingResultEvent");
                return nullptr;
            }

            jmethodID rangingResultStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, rangingResultStructClass, "<init>",
                "(Ljava/lang/Integer;Lchip/devicecontroller/ChipStructs$ProximityRangingClusterRangingMeasurementDataStruct;)V",
                &rangingResultStructCtor);
            if (err != CHIP_NO_ERROR || rangingResultStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ProximityRangingClusterRangingResultEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(rangingResultStructClass, rangingResultStructCtor, value_sessionID, value_rangingResultData);

            return value;
        }
        case Events::RangingSessionStatus::Id: {
            Events::RangingSessionStatus::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            std::string value_sessionIDClassName     = "java/lang/Integer";
            std::string value_sessionIDCtorSignature = "(I)V";
            jint jnivalue_sessionID                  = static_cast<jint>(cppValue.sessionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);

            jobject value_status;
            std::string value_statusClassName     = "java/lang/Integer";
            std::string value_statusCtorSignature = "(I)V";
            jint jnivalue_status                  = static_cast<jint>(cppValue.status);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_statusClassName.c_str(), value_statusCtorSignature.c_str(), jnivalue_status, value_status);

            jclass rangingSessionStatusStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ProximityRangingClusterRangingSessionStatusEvent",
                rangingSessionStatusStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ProximityRangingClusterRangingSessionStatusEvent");
                return nullptr;
            }

            jmethodID rangingSessionStatusStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, rangingSessionStatusStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/lang/Integer;)V",
                                                                &rangingSessionStatusStructCtor);
            if (err != CHIP_NO_ERROR || rangingSessionStatusStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ProximityRangingClusterRangingSessionStatusEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(rangingSessionStatusStructClass, rangingSessionStatusStructCtor, value_sessionID, value_status);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::SmokeConcentrationMeasurement::Id: {
        using namespace app::Clusters::SmokeConcentrationMeasurement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::NetworkIdentityManagement::Id: {
        using namespace app::Clusters::NetworkIdentityManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::WiFiNetworkManagement::Id: {
        using namespace app::Clusters::WiFiNetworkManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ThreadBorderRouterManagement::Id: {
        using namespace app::Clusters::ThreadBorderRouterManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ThreadNetworkDirectory::Id: {
        using namespace app::Clusters::ThreadNetworkDirectory;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ThreadBorderRouterDiagnostics::Id: {
        using namespace app::Clusters::ThreadBorderRouterDiagnostics;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::CommissioningProxy::Id: {
        using namespace app::Clusters::CommissioningProxy;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::WakeOnLan::Id: {
        using namespace app::Clusters::WakeOnLan;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Channel::Id: {
        using namespace app::Clusters::Channel;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TargetNavigator::Id: {
        using namespace app::Clusters::TargetNavigator;
        switch (aPath.mEventId)
        {
        case Events::TargetUpdated::Id: {
            Events::TargetUpdated::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_targetList;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_targetList);

            auto iter_value_targetList_0 = cppValue.targetList.begin();
            while (iter_value_targetList_0.Next())
            {
                auto & entry_0 = iter_value_targetList_0.GetValue();
                jobject newElement_0;
                jobject newElement_0_identifier;
                std::string newElement_0_identifierClassName     = "java/lang/Integer";
                std::string newElement_0_identifierCtorSignature = "(I)V";
                jint jninewElement_0_identifier                  = static_cast<jint>(entry_0.identifier);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_identifierClassName.c_str(), newElement_0_identifierCtorSignature.c_str(),
                    jninewElement_0_identifier, newElement_0_identifier);
                jobject newElement_0_name;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(entry_0.name, newElement_0_name));

                {
                    jclass targetInfoStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$TargetNavigatorClusterTargetInfoStruct",
                        targetInfoStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl, "Could not find class ChipStructs$TargetNavigatorClusterTargetInfoStruct");
                        return nullptr;
                    }

                    jmethodID targetInfoStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(env, targetInfoStructStructClass_1, "<init>",
                                                                        "(Ljava/lang/Integer;Ljava/lang/String;)V",
                                                                        &targetInfoStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || targetInfoStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(Zcl, "Could not find ChipStructs$TargetNavigatorClusterTargetInfoStruct constructor");
                        return nullptr;
                    }

                    newElement_0 = env->NewObject(targetInfoStructStructClass_1, targetInfoStructStructCtor_1,
                                                  newElement_0_identifier, newElement_0_name);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_targetList, newElement_0);
            }

            jobject value_currentTarget;
            std::string value_currentTargetClassName     = "java/lang/Integer";
            std::string value_currentTargetCtorSignature = "(I)V";
            jint jnivalue_currentTarget                  = static_cast<jint>(cppValue.currentTarget);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_currentTargetClassName.c_str(), value_currentTargetCtorSignature.c_str(), jnivalue_currentTarget,
                value_currentTarget);

            jobject value_data;
            jbyteArray value_dataByteArray = env->NewByteArray(static_cast<jsize>(cppValue.data.size()));
            env->SetByteArrayRegion(value_dataByteArray, 0, static_cast<jsize>(cppValue.data.size()),
                                    reinterpret_cast<const jbyte *>(cppValue.data.data()));
            value_data = value_dataByteArray;

            jclass targetUpdatedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$TargetNavigatorClusterTargetUpdatedEvent", targetUpdatedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$TargetNavigatorClusterTargetUpdatedEvent");
                return nullptr;
            }

            jmethodID targetUpdatedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, targetUpdatedStructClass, "<init>", "(Ljava/util/ArrayList;Ljava/lang/Integer;[B)V", &targetUpdatedStructCtor);
            if (err != CHIP_NO_ERROR || targetUpdatedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$TargetNavigatorClusterTargetUpdatedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(targetUpdatedStructClass, targetUpdatedStructCtor, value_targetList, value_currentTarget,
                                           value_data);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::MediaPlayback::Id: {
        using namespace app::Clusters::MediaPlayback;
        switch (aPath.mEventId)
        {
        case Events::StateChanged::Id: {
            Events::StateChanged::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_currentState;
            std::string value_currentStateClassName     = "java/lang/Integer";
            std::string value_currentStateCtorSignature = "(I)V";
            jint jnivalue_currentState                  = static_cast<jint>(cppValue.currentState);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_currentStateClassName.c_str(), value_currentStateCtorSignature.c_str(), jnivalue_currentState,
                value_currentState);

            jobject value_startTime;
            std::string value_startTimeClassName     = "java/lang/Long";
            std::string value_startTimeCtorSignature = "(J)V";
            jlong jnivalue_startTime                 = static_cast<jlong>(cppValue.startTime);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_startTimeClassName.c_str(), value_startTimeCtorSignature.c_str(), jnivalue_startTime, value_startTime);

            jobject value_duration;
            std::string value_durationClassName     = "java/lang/Long";
            std::string value_durationCtorSignature = "(J)V";
            jlong jnivalue_duration                 = static_cast<jlong>(cppValue.duration);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_durationClassName.c_str(), value_durationCtorSignature.c_str(), jnivalue_duration, value_duration);

            jobject value_sampledPosition;
            jobject value_sampledPosition_updatedAt;
            std::string value_sampledPosition_updatedAtClassName     = "java/lang/Long";
            std::string value_sampledPosition_updatedAtCtorSignature = "(J)V";
            jlong jnivalue_sampledPosition_updatedAt                 = static_cast<jlong>(cppValue.sampledPosition.updatedAt);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_sampledPosition_updatedAtClassName.c_str(), value_sampledPosition_updatedAtCtorSignature.c_str(),
                jnivalue_sampledPosition_updatedAt, value_sampledPosition_updatedAt);
            jobject value_sampledPosition_position;
            if (cppValue.sampledPosition.position.IsNull())
            {
                value_sampledPosition_position = nullptr;
            }
            else
            {
                std::string value_sampledPosition_positionClassName     = "java/lang/Long";
                std::string value_sampledPosition_positionCtorSignature = "(J)V";
                jlong jnivalue_sampledPosition_position = static_cast<jlong>(cppValue.sampledPosition.position.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sampledPosition_positionClassName.c_str(), value_sampledPosition_positionCtorSignature.c_str(),
                    jnivalue_sampledPosition_position, value_sampledPosition_position);
            }

            {
                jclass playbackPositionStructStructClass_0;
                err = chip::JniReferences::GetInstance().GetLocalClassRef(
                    env, "chip/devicecontroller/ChipStructs$MediaPlaybackClusterPlaybackPositionStruct",
                    playbackPositionStructStructClass_0);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(Zcl, "Could not find class ChipStructs$MediaPlaybackClusterPlaybackPositionStruct");
                    return nullptr;
                }

                jmethodID playbackPositionStructStructCtor_0;
                err = chip::JniReferences::GetInstance().FindMethod(env, playbackPositionStructStructClass_0, "<init>",
                                                                    "(Ljava/lang/Long;Ljava/lang/Long;)V",
                                                                    &playbackPositionStructStructCtor_0);
                if (err != CHIP_NO_ERROR || playbackPositionStructStructCtor_0 == nullptr)
                {
                    ChipLogError(Zcl, "Could not find ChipStructs$MediaPlaybackClusterPlaybackPositionStruct constructor");
                    return nullptr;
                }

                value_sampledPosition = env->NewObject(playbackPositionStructStructClass_0, playbackPositionStructStructCtor_0,
                                                       value_sampledPosition_updatedAt, value_sampledPosition_position);
            }

            jobject value_playbackSpeed;
            std::string value_playbackSpeedClassName     = "java/lang/Float";
            std::string value_playbackSpeedCtorSignature = "(F)V";
            jfloat jnivalue_playbackSpeed                = static_cast<jfloat>(cppValue.playbackSpeed);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jfloat>(
                value_playbackSpeedClassName.c_str(), value_playbackSpeedCtorSignature.c_str(), jnivalue_playbackSpeed,
                value_playbackSpeed);

            jobject value_seekRangeEnd;
            std::string value_seekRangeEndClassName     = "java/lang/Long";
            std::string value_seekRangeEndCtorSignature = "(J)V";
            jlong jnivalue_seekRangeEnd                 = static_cast<jlong>(cppValue.seekRangeEnd);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_seekRangeEndClassName.c_str(), value_seekRangeEndCtorSignature.c_str(), jnivalue_seekRangeEnd,
                value_seekRangeEnd);

            jobject value_seekRangeStart;
            std::string value_seekRangeStartClassName     = "java/lang/Long";
            std::string value_seekRangeStartCtorSignature = "(J)V";
            jlong jnivalue_seekRangeStart                 = static_cast<jlong>(cppValue.seekRangeStart);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_seekRangeStartClassName.c_str(), value_seekRangeStartCtorSignature.c_str(), jnivalue_seekRangeStart,
                value_seekRangeStart);

            jobject value_data;
            if (!cppValue.data.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_data);
            }
            else
            {
                jobject value_dataInsideOptional;
                jbyteArray value_dataInsideOptionalByteArray = env->NewByteArray(static_cast<jsize>(cppValue.data.Value().size()));
                env->SetByteArrayRegion(value_dataInsideOptionalByteArray, 0, static_cast<jsize>(cppValue.data.Value().size()),
                                        reinterpret_cast<const jbyte *>(cppValue.data.Value().data()));
                value_dataInsideOptional = value_dataInsideOptionalByteArray;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_dataInsideOptional, value_data);
            }

            jobject value_audioAdvanceUnmuted;
            std::string value_audioAdvanceUnmutedClassName     = "java/lang/Boolean";
            std::string value_audioAdvanceUnmutedCtorSignature = "(Z)V";
            jboolean jnivalue_audioAdvanceUnmuted              = static_cast<jboolean>(cppValue.audioAdvanceUnmuted);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_audioAdvanceUnmutedClassName.c_str(), value_audioAdvanceUnmutedCtorSignature.c_str(),
                jnivalue_audioAdvanceUnmuted, value_audioAdvanceUnmuted);

            jclass stateChangedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$MediaPlaybackClusterStateChangedEvent", stateChangedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$MediaPlaybackClusterStateChangedEvent");
                return nullptr;
            }

            jmethodID stateChangedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, stateChangedStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/lang/Long;Ljava/lang/Long;Lchip/devicecontroller/"
                "ChipStructs$MediaPlaybackClusterPlaybackPositionStruct;Ljava/lang/Float;Ljava/lang/Long;Ljava/lang/Long;Ljava/"
                "util/Optional;Ljava/lang/Boolean;)V",
                &stateChangedStructCtor);
            if (err != CHIP_NO_ERROR || stateChangedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$MediaPlaybackClusterStateChangedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(stateChangedStructClass, stateChangedStructCtor, value_currentState, value_startTime,
                                           value_duration, value_sampledPosition, value_playbackSpeed, value_seekRangeEnd,
                                           value_seekRangeStart, value_data, value_audioAdvanceUnmuted);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::MediaInput::Id: {
        using namespace app::Clusters::MediaInput;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::LowPower::Id: {
        using namespace app::Clusters::LowPower;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::KeypadInput::Id: {
        using namespace app::Clusters::KeypadInput;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ContentLauncher::Id: {
        using namespace app::Clusters::ContentLauncher;
        switch (aPath.mEventId)
        {
        case Events::ContentReplication::Id: {
            Events::ContentReplication::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_status;
            std::string value_statusClassName     = "java/lang/Integer";
            std::string value_statusCtorSignature = "(I)V";
            jint jnivalue_status                  = static_cast<jint>(cppValue.status);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_statusClassName.c_str(), value_statusCtorSignature.c_str(), jnivalue_status, value_status);

            jclass contentReplicationStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ContentLauncherClusterContentReplicationEvent",
                contentReplicationStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ContentLauncherClusterContentReplicationEvent");
                return nullptr;
            }

            jmethodID contentReplicationStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, contentReplicationStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &contentReplicationStructCtor);
            if (err != CHIP_NO_ERROR || contentReplicationStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ContentLauncherClusterContentReplicationEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(contentReplicationStructClass, contentReplicationStructCtor, value_status);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::AudioOutput::Id: {
        using namespace app::Clusters::AudioOutput;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ApplicationLauncher::Id: {
        using namespace app::Clusters::ApplicationLauncher;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ApplicationBasic::Id: {
        using namespace app::Clusters::ApplicationBasic;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::AccountLogin::Id: {
        using namespace app::Clusters::AccountLogin;
        switch (aPath.mEventId)
        {
        case Events::LoggedOut::Id: {
            Events::LoggedOut::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_node;
            if (!cppValue.node.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_node);
            }
            else
            {
                jobject value_nodeInsideOptional;
                std::string value_nodeInsideOptionalClassName     = "java/lang/Long";
                std::string value_nodeInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_nodeInsideOptional                 = static_cast<jlong>(cppValue.node.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_nodeInsideOptionalClassName.c_str(), value_nodeInsideOptionalCtorSignature.c_str(),
                    jnivalue_nodeInsideOptional, value_nodeInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_nodeInsideOptional, value_node);
            }

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass loggedOutStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AccountLoginClusterLoggedOutEvent", loggedOutStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AccountLoginClusterLoggedOutEvent");
                return nullptr;
            }

            jmethodID loggedOutStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, loggedOutStructClass, "<init>",
                                                                "(Ljava/util/Optional;Ljava/lang/Integer;)V", &loggedOutStructCtor);
            if (err != CHIP_NO_ERROR || loggedOutStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$AccountLoginClusterLoggedOutEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(loggedOutStructClass, loggedOutStructCtor, value_node, value_fabricIndex);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ContentControl::Id: {
        using namespace app::Clusters::ContentControl;
        switch (aPath.mEventId)
        {
        case Events::RemainingScreenTimeExpired::Id: {
            Events::RemainingScreenTimeExpired::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass remainingScreenTimeExpiredStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ContentControlClusterRemainingScreenTimeExpiredEvent",
                remainingScreenTimeExpiredStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ContentControlClusterRemainingScreenTimeExpiredEvent");
                return nullptr;
            }

            jmethodID remainingScreenTimeExpiredStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, remainingScreenTimeExpiredStructClass, "<init>", "()V",
                                                                &remainingScreenTimeExpiredStructCtor);
            if (err != CHIP_NO_ERROR || remainingScreenTimeExpiredStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$ContentControlClusterRemainingScreenTimeExpiredEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(remainingScreenTimeExpiredStructClass, remainingScreenTimeExpiredStructCtor);

            return value;
        }
        case Events::EnteringBlockContentTimeWindow::Id: {
            Events::EnteringBlockContentTimeWindow::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jclass enteringBlockContentTimeWindowStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ContentControlClusterEnteringBlockContentTimeWindowEvent",
                enteringBlockContentTimeWindowStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ContentControlClusterEnteringBlockContentTimeWindowEvent");
                return nullptr;
            }

            jmethodID enteringBlockContentTimeWindowStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, enteringBlockContentTimeWindowStructClass, "<init>", "()V",
                                                                &enteringBlockContentTimeWindowStructCtor);
            if (err != CHIP_NO_ERROR || enteringBlockContentTimeWindowStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$ContentControlClusterEnteringBlockContentTimeWindowEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(enteringBlockContentTimeWindowStructClass, enteringBlockContentTimeWindowStructCtor);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ContentAppObserver::Id: {
        using namespace app::Clusters::ContentAppObserver;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::MediaFileManagement::Id: {
        using namespace app::Clusters::MediaFileManagement;
        switch (aPath.mEventId)
        {
        case Events::SharedFilesAdded::Id: {
            Events::SharedFilesAdded::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_requestID;
            std::string value_requestIDClassName     = "java/lang/Integer";
            std::string value_requestIDCtorSignature = "(I)V";
            jint jnivalue_requestID                  = static_cast<jint>(cppValue.requestID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_requestIDClassName.c_str(), value_requestIDCtorSignature.c_str(), jnivalue_requestID, value_requestID);

            jobject value_responseID;
            std::string value_responseIDClassName     = "java/lang/Integer";
            std::string value_responseIDCtorSignature = "(I)V";
            jint jnivalue_responseID                  = static_cast<jint>(cppValue.responseID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_responseIDClassName.c_str(), value_responseIDCtorSignature.c_str(), jnivalue_responseID, value_responseID);

            jclass sharedFilesAddedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$MediaFileManagementClusterSharedFilesAddedEvent",
                sharedFilesAddedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$MediaFileManagementClusterSharedFilesAddedEvent");
                return nullptr;
            }

            jmethodID sharedFilesAddedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, sharedFilesAddedStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/lang/Integer;)V",
                                                                &sharedFilesAddedStructCtor);
            if (err != CHIP_NO_ERROR || sharedFilesAddedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$MediaFileManagementClusterSharedFilesAddedEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(sharedFilesAddedStructClass, sharedFilesAddedStructCtor, value_requestID, value_responseID);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::AudioControl::Id: {
        using namespace app::Clusters::AudioControl;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::ZoneManagement::Id: {
        using namespace app::Clusters::ZoneManagement;
        switch (aPath.mEventId)
        {
        case Events::ZoneTriggered::Id: {
            Events::ZoneTriggered::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_zone;
            std::string value_zoneClassName     = "java/lang/Integer";
            std::string value_zoneCtorSignature = "(I)V";
            jint jnivalue_zone                  = static_cast<jint>(cppValue.zone);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_zoneClassName.c_str(), value_zoneCtorSignature.c_str(), jnivalue_zone, value_zone);

            jobject value_reason;
            std::string value_reasonClassName     = "java/lang/Integer";
            std::string value_reasonCtorSignature = "(I)V";
            jint jnivalue_reason                  = static_cast<jint>(cppValue.reason);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_reasonClassName.c_str(), value_reasonCtorSignature.c_str(), jnivalue_reason, value_reason);

            jobject value_nodeID;
            if (!cppValue.nodeID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_nodeID);
            }
            else
            {
                jobject value_nodeIDInsideOptional;
                std::string value_nodeIDInsideOptionalClassName     = "java/lang/Long";
                std::string value_nodeIDInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_nodeIDInsideOptional                 = static_cast<jlong>(cppValue.nodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_nodeIDInsideOptionalClassName.c_str(), value_nodeIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_nodeIDInsideOptional, value_nodeIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_nodeIDInsideOptional,
                                                                                           value_nodeID);
            }

            jobject value_endpointID;
            if (!cppValue.endpointID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_endpointID);
            }
            else
            {
                jobject value_endpointIDInsideOptional;
                std::string value_endpointIDInsideOptionalClassName     = "java/lang/Integer";
                std::string value_endpointIDInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_endpointIDInsideOptional                  = static_cast<jint>(cppValue.endpointID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_endpointIDInsideOptionalClassName.c_str(), value_endpointIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_endpointIDInsideOptional, value_endpointIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_endpointIDInsideOptional,
                                                                                           value_endpointID);
            }

            jclass zoneTriggeredStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ZoneManagementClusterZoneTriggeredEvent", zoneTriggeredStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ZoneManagementClusterZoneTriggeredEvent");
                return nullptr;
            }

            jmethodID zoneTriggeredStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, zoneTriggeredStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V", &zoneTriggeredStructCtor);
            if (err != CHIP_NO_ERROR || zoneTriggeredStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ZoneManagementClusterZoneTriggeredEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(zoneTriggeredStructClass, zoneTriggeredStructCtor, value_zone, value_reason,
                                           value_nodeID, value_endpointID);

            return value;
        }
        case Events::ZoneStopped::Id: {
            Events::ZoneStopped::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_zone;
            std::string value_zoneClassName     = "java/lang/Integer";
            std::string value_zoneCtorSignature = "(I)V";
            jint jnivalue_zone                  = static_cast<jint>(cppValue.zone);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_zoneClassName.c_str(), value_zoneCtorSignature.c_str(), jnivalue_zone, value_zone);

            jobject value_reason;
            std::string value_reasonClassName     = "java/lang/Integer";
            std::string value_reasonCtorSignature = "(I)V";
            jint jnivalue_reason                  = static_cast<jint>(cppValue.reason);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_reasonClassName.c_str(), value_reasonCtorSignature.c_str(), jnivalue_reason, value_reason);

            jobject value_nodeID;
            if (!cppValue.nodeID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_nodeID);
            }
            else
            {
                jobject value_nodeIDInsideOptional;
                std::string value_nodeIDInsideOptionalClassName     = "java/lang/Long";
                std::string value_nodeIDInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_nodeIDInsideOptional                 = static_cast<jlong>(cppValue.nodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_nodeIDInsideOptionalClassName.c_str(), value_nodeIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_nodeIDInsideOptional, value_nodeIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_nodeIDInsideOptional,
                                                                                           value_nodeID);
            }

            jobject value_endpointID;
            if (!cppValue.endpointID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_endpointID);
            }
            else
            {
                jobject value_endpointIDInsideOptional;
                std::string value_endpointIDInsideOptionalClassName     = "java/lang/Integer";
                std::string value_endpointIDInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_endpointIDInsideOptional                  = static_cast<jint>(cppValue.endpointID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_endpointIDInsideOptionalClassName.c_str(), value_endpointIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_endpointIDInsideOptional, value_endpointIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_endpointIDInsideOptional,
                                                                                           value_endpointID);
            }

            jclass zoneStoppedStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ZoneManagementClusterZoneStoppedEvent", zoneStoppedStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ZoneManagementClusterZoneStoppedEvent");
                return nullptr;
            }

            jmethodID zoneStoppedStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, zoneStoppedStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V", &zoneStoppedStructCtor);
            if (err != CHIP_NO_ERROR || zoneStoppedStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ZoneManagementClusterZoneStoppedEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(zoneStoppedStructClass, zoneStoppedStructCtor, value_zone, value_reason, value_nodeID,
                                           value_endpointID);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::CameraAvStreamManagement::Id: {
        using namespace app::Clusters::CameraAvStreamManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::CameraAvSettingsUserLevelManagement::Id: {
        using namespace app::Clusters::CameraAvSettingsUserLevelManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::WebRTCTransportProvider::Id: {
        using namespace app::Clusters::WebRTCTransportProvider;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::WebRTCTransportRequestor::Id: {
        using namespace app::Clusters::WebRTCTransportRequestor;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::PushAvStreamTransport::Id: {
        using namespace app::Clusters::PushAvStreamTransport;
        switch (aPath.mEventId)
        {
        case Events::PushTransportBegin::Id: {
            Events::PushTransportBegin::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_connectionID;
            std::string value_connectionIDClassName     = "java/lang/Integer";
            std::string value_connectionIDCtorSignature = "(I)V";
            jint jnivalue_connectionID                  = static_cast<jint>(cppValue.connectionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_connectionIDClassName.c_str(), value_connectionIDCtorSignature.c_str(), jnivalue_connectionID,
                value_connectionID);

            jobject value_triggerType;
            std::string value_triggerTypeClassName     = "java/lang/Integer";
            std::string value_triggerTypeCtorSignature = "(I)V";
            jint jnivalue_triggerType                  = static_cast<jint>(cppValue.triggerType);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_triggerTypeClassName.c_str(), value_triggerTypeCtorSignature.c_str(), jnivalue_triggerType,
                value_triggerType);

            jobject value_activationReason;
            if (!cppValue.activationReason.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_activationReason);
            }
            else
            {
                jobject value_activationReasonInsideOptional;
                std::string value_activationReasonInsideOptionalClassName     = "java/lang/Integer";
                std::string value_activationReasonInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_activationReasonInsideOptional = static_cast<jint>(cppValue.activationReason.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_activationReasonInsideOptionalClassName.c_str(),
                    value_activationReasonInsideOptionalCtorSignature.c_str(), jnivalue_activationReasonInsideOptional,
                    value_activationReasonInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_activationReasonInsideOptional,
                                                                                           value_activationReason);
            }

            jobject value_containerType;
            if (!cppValue.containerType.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_containerType);
            }
            else
            {
                jobject value_containerTypeInsideOptional;
                std::string value_containerTypeInsideOptionalClassName     = "java/lang/Integer";
                std::string value_containerTypeInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_containerTypeInsideOptional                  = static_cast<jint>(cppValue.containerType.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_containerTypeInsideOptionalClassName.c_str(), value_containerTypeInsideOptionalCtorSignature.c_str(),
                    jnivalue_containerTypeInsideOptional, value_containerTypeInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_containerTypeInsideOptional,
                                                                                           value_containerType);
            }

            jobject value_CMAFSessionNumber;
            if (!cppValue.CMAFSessionNumber.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_CMAFSessionNumber);
            }
            else
            {
                jobject value_CMAFSessionNumberInsideOptional;
                std::string value_CMAFSessionNumberInsideOptionalClassName     = "java/lang/Long";
                std::string value_CMAFSessionNumberInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_CMAFSessionNumberInsideOptional = static_cast<jlong>(cppValue.CMAFSessionNumber.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_CMAFSessionNumberInsideOptionalClassName.c_str(),
                    value_CMAFSessionNumberInsideOptionalCtorSignature.c_str(), jnivalue_CMAFSessionNumberInsideOptional,
                    value_CMAFSessionNumberInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_CMAFSessionNumberInsideOptional,
                                                                                           value_CMAFSessionNumber);
            }

            jclass pushTransportBeginStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PushAvStreamTransportClusterPushTransportBeginEvent",
                pushTransportBeginStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PushAvStreamTransportClusterPushTransportBeginEvent");
                return nullptr;
            }

            jmethodID pushTransportBeginStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, pushTransportBeginStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;Ljava/util/Optional;)V",
                &pushTransportBeginStructCtor);
            if (err != CHIP_NO_ERROR || pushTransportBeginStructCtor == nullptr)
            {
                ChipLogError(Zcl,
                             "Could not find ChipEventStructs$PushAvStreamTransportClusterPushTransportBeginEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(pushTransportBeginStructClass, pushTransportBeginStructCtor, value_connectionID,
                                           value_triggerType, value_activationReason, value_containerType, value_CMAFSessionNumber);

            return value;
        }
        case Events::PushTransportEnd::Id: {
            Events::PushTransportEnd::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_connectionID;
            std::string value_connectionIDClassName     = "java/lang/Integer";
            std::string value_connectionIDCtorSignature = "(I)V";
            jint jnivalue_connectionID                  = static_cast<jint>(cppValue.connectionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_connectionIDClassName.c_str(), value_connectionIDCtorSignature.c_str(), jnivalue_connectionID,
                value_connectionID);

            jobject value_containerType;
            if (!cppValue.containerType.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_containerType);
            }
            else
            {
                jobject value_containerTypeInsideOptional;
                std::string value_containerTypeInsideOptionalClassName     = "java/lang/Integer";
                std::string value_containerTypeInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_containerTypeInsideOptional                  = static_cast<jint>(cppValue.containerType.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_containerTypeInsideOptionalClassName.c_str(), value_containerTypeInsideOptionalCtorSignature.c_str(),
                    jnivalue_containerTypeInsideOptional, value_containerTypeInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_containerTypeInsideOptional,
                                                                                           value_containerType);
            }

            jobject value_CMAFSessionNumber;
            if (!cppValue.CMAFSessionNumber.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_CMAFSessionNumber);
            }
            else
            {
                jobject value_CMAFSessionNumberInsideOptional;
                std::string value_CMAFSessionNumberInsideOptionalClassName     = "java/lang/Long";
                std::string value_CMAFSessionNumberInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_CMAFSessionNumberInsideOptional = static_cast<jlong>(cppValue.CMAFSessionNumber.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_CMAFSessionNumberInsideOptionalClassName.c_str(),
                    value_CMAFSessionNumberInsideOptionalCtorSignature.c_str(), jnivalue_CMAFSessionNumberInsideOptional,
                    value_CMAFSessionNumberInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_CMAFSessionNumberInsideOptional,
                                                                                           value_CMAFSessionNumber);
            }

            jclass pushTransportEndStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$PushAvStreamTransportClusterPushTransportEndEvent",
                pushTransportEndStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$PushAvStreamTransportClusterPushTransportEndEvent");
                return nullptr;
            }

            jmethodID pushTransportEndStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, pushTransportEndStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &pushTransportEndStructCtor);
            if (err != CHIP_NO_ERROR || pushTransportEndStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$PushAvStreamTransportClusterPushTransportEndEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(pushTransportEndStructClass, pushTransportEndStructCtor, value_connectionID,
                                           value_containerType, value_CMAFSessionNumber);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::Chime::Id: {
        using namespace app::Clusters::Chime;
        switch (aPath.mEventId)
        {
        case Events::ChimeStartedPlaying::Id: {
            Events::ChimeStartedPlaying::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_chimeID;
            std::string value_chimeIDClassName     = "java/lang/Integer";
            std::string value_chimeIDCtorSignature = "(I)V";
            jint jnivalue_chimeID                  = static_cast<jint>(cppValue.chimeID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_chimeIDClassName.c_str(), value_chimeIDCtorSignature.c_str(), jnivalue_chimeID, value_chimeID);

            jclass chimeStartedPlayingStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$ChimeClusterChimeStartedPlayingEvent", chimeStartedPlayingStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$ChimeClusterChimeStartedPlayingEvent");
                return nullptr;
            }

            jmethodID chimeStartedPlayingStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, chimeStartedPlayingStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &chimeStartedPlayingStructCtor);
            if (err != CHIP_NO_ERROR || chimeStartedPlayingStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$ChimeClusterChimeStartedPlayingEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(chimeStartedPlayingStructClass, chimeStartedPlayingStructCtor, value_chimeID);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::AvAnalysis::Id: {
        using namespace app::Clusters::AvAnalysis;
        switch (aPath.mEventId)
        {
        case Events::AnalysisSessionStart::Id: {
            Events::AnalysisSessionStart::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            std::string value_sessionIDClassName     = "java/lang/Integer";
            std::string value_sessionIDCtorSignature = "(I)V";
            jint jnivalue_sessionID                  = static_cast<jint>(cppValue.sessionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);

            jobject value_sourceNodeID;
            if (!cppValue.sourceNodeID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_sourceNodeID);
            }
            else
            {
                jobject value_sourceNodeIDInsideOptional;
                std::string value_sourceNodeIDInsideOptionalClassName     = "java/lang/Long";
                std::string value_sourceNodeIDInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_sourceNodeIDInsideOptional                 = static_cast<jlong>(cppValue.sourceNodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sourceNodeIDInsideOptionalClassName.c_str(), value_sourceNodeIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_sourceNodeIDInsideOptional, value_sourceNodeIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_sourceNodeIDInsideOptional,
                                                                                           value_sourceNodeID);
            }

            jobject value_triggeredZones;
            if (cppValue.triggeredZones.IsNull())
            {
                value_triggeredZones = nullptr;
            }
            else
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_triggeredZones);

                auto iter_value_triggeredZones_1 = cppValue.triggeredZones.Value().begin();
                while (iter_value_triggeredZones_1.Next())
                {
                    auto & entry_1 = iter_value_triggeredZones_1.GetValue();
                    jobject newElement_1;
                    std::string newElement_1ClassName     = "java/lang/Integer";
                    std::string newElement_1CtorSignature = "(I)V";
                    jint jninewElement_1                  = static_cast<jint>(entry_1);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1ClassName.c_str(), newElement_1CtorSignature.c_str(), jninewElement_1, newElement_1);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_triggeredZones, newElement_1);
                }
            }

            jclass analysisSessionStartStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AvAnalysisClusterAnalysisSessionStartEvent",
                analysisSessionStartStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AvAnalysisClusterAnalysisSessionStartEvent");
                return nullptr;
            }

            jmethodID analysisSessionStartStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, analysisSessionStartStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/ArrayList;)V",
                                                                &analysisSessionStartStructCtor);
            if (err != CHIP_NO_ERROR || analysisSessionStartStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$AvAnalysisClusterAnalysisSessionStartEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(analysisSessionStartStructClass, analysisSessionStartStructCtor, value_sessionID,
                                           value_sourceNodeID, value_triggeredZones);

            return value;
        }
        case Events::AnalysisSessionEnd::Id: {
            Events::AnalysisSessionEnd::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            std::string value_sessionIDClassName     = "java/lang/Integer";
            std::string value_sessionIDCtorSignature = "(I)V";
            jint jnivalue_sessionID                  = static_cast<jint>(cppValue.sessionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);

            jobject value_sourceNodeID;
            if (!cppValue.sourceNodeID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_sourceNodeID);
            }
            else
            {
                jobject value_sourceNodeIDInsideOptional;
                std::string value_sourceNodeIDInsideOptionalClassName     = "java/lang/Long";
                std::string value_sourceNodeIDInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_sourceNodeIDInsideOptional                 = static_cast<jlong>(cppValue.sourceNodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sourceNodeIDInsideOptionalClassName.c_str(), value_sourceNodeIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_sourceNodeIDInsideOptional, value_sourceNodeIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_sourceNodeIDInsideOptional,
                                                                                           value_sourceNodeID);
            }

            jclass analysisSessionEndStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AvAnalysisClusterAnalysisSessionEndEvent",
                analysisSessionEndStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AvAnalysisClusterAnalysisSessionEndEvent");
                return nullptr;
            }

            jmethodID analysisSessionEndStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, analysisSessionEndStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/util/Optional;)V",
                                                                &analysisSessionEndStructCtor);
            if (err != CHIP_NO_ERROR || analysisSessionEndStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$AvAnalysisClusterAnalysisSessionEndEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(analysisSessionEndStructClass, analysisSessionEndStructCtor, value_sessionID, value_sourceNodeID);

            return value;
        }
        case Events::PerceivedContext::Id: {
            Events::PerceivedContext::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_sessionID;
            std::string value_sessionIDClassName     = "java/lang/Integer";
            std::string value_sessionIDCtorSignature = "(I)V";
            jint jnivalue_sessionID                  = static_cast<jint>(cppValue.sessionID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_sessionIDClassName.c_str(), value_sessionIDCtorSignature.c_str(), jnivalue_sessionID, value_sessionID);

            jobject value_sourceNodeID;
            if (!cppValue.sourceNodeID.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_sourceNodeID);
            }
            else
            {
                jobject value_sourceNodeIDInsideOptional;
                std::string value_sourceNodeIDInsideOptionalClassName     = "java/lang/Long";
                std::string value_sourceNodeIDInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_sourceNodeIDInsideOptional                 = static_cast<jlong>(cppValue.sourceNodeID.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sourceNodeIDInsideOptionalClassName.c_str(), value_sourceNodeIDInsideOptionalCtorSignature.c_str(),
                    jnivalue_sourceNodeIDInsideOptional, value_sourceNodeIDInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_sourceNodeIDInsideOptional,
                                                                                           value_sourceNodeID);
            }

            jobject value_sourceStartTimestamp;
            if (!cppValue.sourceStartTimestamp.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_sourceStartTimestamp);
            }
            else
            {
                jobject value_sourceStartTimestampInsideOptional;
                std::string value_sourceStartTimestampInsideOptionalClassName     = "java/lang/Long";
                std::string value_sourceStartTimestampInsideOptionalCtorSignature = "(J)V";
                jlong jnivalue_sourceStartTimestampInsideOptional = static_cast<jlong>(cppValue.sourceStartTimestamp.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                    value_sourceStartTimestampInsideOptionalClassName.c_str(),
                    value_sourceStartTimestampInsideOptionalCtorSignature.c_str(), jnivalue_sourceStartTimestampInsideOptional,
                    value_sourceStartTimestampInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_sourceStartTimestampInsideOptional,
                                                                                           value_sourceStartTimestamp);
            }

            jobject value_newIdentifiedContexts;
            if (!cppValue.newIdentifiedContexts.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_newIdentifiedContexts);
            }
            else
            {
                jobject value_newIdentifiedContextsInsideOptional;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(
                    value_newIdentifiedContextsInsideOptional);

                auto iter_value_newIdentifiedContextsInsideOptional_1 = cppValue.newIdentifiedContexts.Value().begin();
                while (iter_value_newIdentifiedContextsInsideOptional_1.Next())
                {
                    auto & entry_1 = iter_value_newIdentifiedContextsInsideOptional_1.GetValue();
                    jobject newElement_1;
                    jobject newElement_1_identifiedContextID;
                    std::string newElement_1_identifiedContextIDClassName     = "java/lang/Integer";
                    std::string newElement_1_identifiedContextIDCtorSignature = "(I)V";
                    jint jninewElement_1_identifiedContextID                  = static_cast<jint>(entry_1.identifiedContextID);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1_identifiedContextIDClassName.c_str(), newElement_1_identifiedContextIDCtorSignature.c_str(),
                        jninewElement_1_identifiedContextID, newElement_1_identifiedContextID);
                    jobject newElement_1_identifiedContext;
                    jobject newElement_1_identifiedContext_mfgCode;
                    if (entry_1.identifiedContext.mfgCode.IsNull())
                    {
                        newElement_1_identifiedContext_mfgCode = nullptr;
                    }
                    else
                    {
                        std::string newElement_1_identifiedContext_mfgCodeClassName     = "java/lang/Integer";
                        std::string newElement_1_identifiedContext_mfgCodeCtorSignature = "(I)V";
                        jint jninewElement_1_identifiedContext_mfgCode =
                            static_cast<jint>(entry_1.identifiedContext.mfgCode.Value());
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            newElement_1_identifiedContext_mfgCodeClassName.c_str(),
                            newElement_1_identifiedContext_mfgCodeCtorSignature.c_str(), jninewElement_1_identifiedContext_mfgCode,
                            newElement_1_identifiedContext_mfgCode);
                    }
                    jobject newElement_1_identifiedContext_namespaceID;
                    std::string newElement_1_identifiedContext_namespaceIDClassName     = "java/lang/Integer";
                    std::string newElement_1_identifiedContext_namespaceIDCtorSignature = "(I)V";
                    jint jninewElement_1_identifiedContext_namespaceID = static_cast<jint>(entry_1.identifiedContext.namespaceID);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1_identifiedContext_namespaceIDClassName.c_str(),
                        newElement_1_identifiedContext_namespaceIDCtorSignature.c_str(),
                        jninewElement_1_identifiedContext_namespaceID, newElement_1_identifiedContext_namespaceID);
                    jobject newElement_1_identifiedContext_tag;
                    std::string newElement_1_identifiedContext_tagClassName     = "java/lang/Integer";
                    std::string newElement_1_identifiedContext_tagCtorSignature = "(I)V";
                    jint jninewElement_1_identifiedContext_tag                  = static_cast<jint>(entry_1.identifiedContext.tag);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1_identifiedContext_tagClassName.c_str(),
                        newElement_1_identifiedContext_tagCtorSignature.c_str(), jninewElement_1_identifiedContext_tag,
                        newElement_1_identifiedContext_tag);
                    jobject newElement_1_identifiedContext_label;
                    if (!entry_1.identifiedContext.label.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            nullptr, newElement_1_identifiedContext_label);
                    }
                    else
                    {
                        jobject newElement_1_identifiedContext_labelInsideOptional;
                        if (entry_1.identifiedContext.label.Value().IsNull())
                        {
                            newElement_1_identifiedContext_labelInsideOptional = nullptr;
                        }
                        else
                        {
                            LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                                entry_1.identifiedContext.label.Value().Value(),
                                newElement_1_identifiedContext_labelInsideOptional));
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            newElement_1_identifiedContext_labelInsideOptional, newElement_1_identifiedContext_label);
                    }

                    {
                        jclass semanticTagStructStructClass_3;
                        err = chip::JniReferences::GetInstance().GetLocalClassRef(
                            env, "chip/devicecontroller/ChipStructs$AvAnalysisClusterSemanticTagStruct",
                            semanticTagStructStructClass_3);
                        if (err != CHIP_NO_ERROR)
                        {
                            ChipLogError(Zcl, "Could not find class ChipStructs$AvAnalysisClusterSemanticTagStruct");
                            return nullptr;
                        }

                        jmethodID semanticTagStructStructCtor_3;
                        err = chip::JniReferences::GetInstance().FindMethod(
                            env, semanticTagStructStructClass_3, "<init>",
                            "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/util/Optional;)V",
                            &semanticTagStructStructCtor_3);
                        if (err != CHIP_NO_ERROR || semanticTagStructStructCtor_3 == nullptr)
                        {
                            ChipLogError(Zcl, "Could not find ChipStructs$AvAnalysisClusterSemanticTagStruct constructor");
                            return nullptr;
                        }

                        newElement_1_identifiedContext =
                            env->NewObject(semanticTagStructStructClass_3, semanticTagStructStructCtor_3,
                                           newElement_1_identifiedContext_mfgCode, newElement_1_identifiedContext_namespaceID,
                                           newElement_1_identifiedContext_tag, newElement_1_identifiedContext_label);
                    }
                    jobject newElement_1_previousZone;
                    if (!entry_1.previousZone.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                                   newElement_1_previousZone);
                    }
                    else
                    {
                        jobject newElement_1_previousZoneInsideOptional;
                        if (entry_1.previousZone.Value().IsNull())
                        {
                            newElement_1_previousZoneInsideOptional = nullptr;
                        }
                        else
                        {
                            std::string newElement_1_previousZoneInsideOptionalClassName     = "java/lang/Integer";
                            std::string newElement_1_previousZoneInsideOptionalCtorSignature = "(I)V";
                            jint jninewElement_1_previousZoneInsideOptional =
                                static_cast<jint>(entry_1.previousZone.Value().Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                                newElement_1_previousZoneInsideOptionalClassName.c_str(),
                                newElement_1_previousZoneInsideOptionalCtorSignature.c_str(),
                                jninewElement_1_previousZoneInsideOptional, newElement_1_previousZoneInsideOptional);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            newElement_1_previousZoneInsideOptional, newElement_1_previousZone);
                    }
                    jobject newElement_1_currentZone;
                    if (!entry_1.currentZone.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                                   newElement_1_currentZone);
                    }
                    else
                    {
                        jobject newElement_1_currentZoneInsideOptional;
                        if (entry_1.currentZone.Value().IsNull())
                        {
                            newElement_1_currentZoneInsideOptional = nullptr;
                        }
                        else
                        {
                            std::string newElement_1_currentZoneInsideOptionalClassName     = "java/lang/Integer";
                            std::string newElement_1_currentZoneInsideOptionalCtorSignature = "(I)V";
                            jint jninewElement_1_currentZoneInsideOptional = static_cast<jint>(entry_1.currentZone.Value().Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                                newElement_1_currentZoneInsideOptionalClassName.c_str(),
                                newElement_1_currentZoneInsideOptionalCtorSignature.c_str(),
                                jninewElement_1_currentZoneInsideOptional, newElement_1_currentZoneInsideOptional);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            newElement_1_currentZoneInsideOptional, newElement_1_currentZone);
                    }
                    jobject newElement_1_startTime;
                    std::string newElement_1_startTimeClassName     = "java/lang/Long";
                    std::string newElement_1_startTimeCtorSignature = "(J)V";
                    jlong jninewElement_1_startTime                 = static_cast<jlong>(entry_1.startTime);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_1_startTimeClassName.c_str(), newElement_1_startTimeCtorSignature.c_str(),
                        jninewElement_1_startTime, newElement_1_startTime);
                    jobject newElement_1_endTime;
                    if (entry_1.endTime.IsNull())
                    {
                        newElement_1_endTime = nullptr;
                    }
                    else
                    {
                        std::string newElement_1_endTimeClassName     = "java/lang/Long";
                        std::string newElement_1_endTimeCtorSignature = "(J)V";
                        jlong jninewElement_1_endTime                 = static_cast<jlong>(entry_1.endTime.Value());
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                            newElement_1_endTimeClassName.c_str(), newElement_1_endTimeCtorSignature.c_str(),
                            jninewElement_1_endTime, newElement_1_endTime);
                    }

                    {
                        jclass trackedContextStructStructClass_2;
                        err = chip::JniReferences::GetInstance().GetLocalClassRef(
                            env, "chip/devicecontroller/ChipStructs$AvAnalysisClusterTrackedContextStruct",
                            trackedContextStructStructClass_2);
                        if (err != CHIP_NO_ERROR)
                        {
                            ChipLogError(Zcl, "Could not find class ChipStructs$AvAnalysisClusterTrackedContextStruct");
                            return nullptr;
                        }

                        jmethodID trackedContextStructStructCtor_2;
                        err = chip::JniReferences::GetInstance().FindMethod(
                            env, trackedContextStructStructClass_2, "<init>",
                            "(Ljava/lang/Integer;Lchip/devicecontroller/ChipStructs$AvAnalysisClusterSemanticTagStruct;Ljava/util/"
                            "Optional;Ljava/util/Optional;Ljava/lang/Long;Ljava/lang/Long;)V",
                            &trackedContextStructStructCtor_2);
                        if (err != CHIP_NO_ERROR || trackedContextStructStructCtor_2 == nullptr)
                        {
                            ChipLogError(Zcl, "Could not find ChipStructs$AvAnalysisClusterTrackedContextStruct constructor");
                            return nullptr;
                        }

                        newElement_1 = env->NewObject(trackedContextStructStructClass_2, trackedContextStructStructCtor_2,
                                                      newElement_1_identifiedContextID, newElement_1_identifiedContext,
                                                      newElement_1_previousZone, newElement_1_currentZone, newElement_1_startTime,
                                                      newElement_1_endTime);
                    }
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_newIdentifiedContextsInsideOptional,
                                                                                          newElement_1);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_newIdentifiedContextsInsideOptional, value_newIdentifiedContexts);
            }

            jobject value_currentIdentifiedContexts;
            if (!cppValue.currentIdentifiedContexts.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                           value_currentIdentifiedContexts);
            }
            else
            {
                jobject value_currentIdentifiedContextsInsideOptional;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(
                    value_currentIdentifiedContextsInsideOptional);

                auto iter_value_currentIdentifiedContextsInsideOptional_1 = cppValue.currentIdentifiedContexts.Value().begin();
                while (iter_value_currentIdentifiedContextsInsideOptional_1.Next())
                {
                    auto & entry_1 = iter_value_currentIdentifiedContextsInsideOptional_1.GetValue();
                    jobject newElement_1;
                    jobject newElement_1_identifiedContextID;
                    std::string newElement_1_identifiedContextIDClassName     = "java/lang/Integer";
                    std::string newElement_1_identifiedContextIDCtorSignature = "(I)V";
                    jint jninewElement_1_identifiedContextID                  = static_cast<jint>(entry_1.identifiedContextID);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1_identifiedContextIDClassName.c_str(), newElement_1_identifiedContextIDCtorSignature.c_str(),
                        jninewElement_1_identifiedContextID, newElement_1_identifiedContextID);
                    jobject newElement_1_identifiedContext;
                    jobject newElement_1_identifiedContext_mfgCode;
                    if (entry_1.identifiedContext.mfgCode.IsNull())
                    {
                        newElement_1_identifiedContext_mfgCode = nullptr;
                    }
                    else
                    {
                        std::string newElement_1_identifiedContext_mfgCodeClassName     = "java/lang/Integer";
                        std::string newElement_1_identifiedContext_mfgCodeCtorSignature = "(I)V";
                        jint jninewElement_1_identifiedContext_mfgCode =
                            static_cast<jint>(entry_1.identifiedContext.mfgCode.Value());
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            newElement_1_identifiedContext_mfgCodeClassName.c_str(),
                            newElement_1_identifiedContext_mfgCodeCtorSignature.c_str(), jninewElement_1_identifiedContext_mfgCode,
                            newElement_1_identifiedContext_mfgCode);
                    }
                    jobject newElement_1_identifiedContext_namespaceID;
                    std::string newElement_1_identifiedContext_namespaceIDClassName     = "java/lang/Integer";
                    std::string newElement_1_identifiedContext_namespaceIDCtorSignature = "(I)V";
                    jint jninewElement_1_identifiedContext_namespaceID = static_cast<jint>(entry_1.identifiedContext.namespaceID);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1_identifiedContext_namespaceIDClassName.c_str(),
                        newElement_1_identifiedContext_namespaceIDCtorSignature.c_str(),
                        jninewElement_1_identifiedContext_namespaceID, newElement_1_identifiedContext_namespaceID);
                    jobject newElement_1_identifiedContext_tag;
                    std::string newElement_1_identifiedContext_tagClassName     = "java/lang/Integer";
                    std::string newElement_1_identifiedContext_tagCtorSignature = "(I)V";
                    jint jninewElement_1_identifiedContext_tag                  = static_cast<jint>(entry_1.identifiedContext.tag);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1_identifiedContext_tagClassName.c_str(),
                        newElement_1_identifiedContext_tagCtorSignature.c_str(), jninewElement_1_identifiedContext_tag,
                        newElement_1_identifiedContext_tag);
                    jobject newElement_1_identifiedContext_label;
                    if (!entry_1.identifiedContext.label.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            nullptr, newElement_1_identifiedContext_label);
                    }
                    else
                    {
                        jobject newElement_1_identifiedContext_labelInsideOptional;
                        if (entry_1.identifiedContext.label.Value().IsNull())
                        {
                            newElement_1_identifiedContext_labelInsideOptional = nullptr;
                        }
                        else
                        {
                            LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                                entry_1.identifiedContext.label.Value().Value(),
                                newElement_1_identifiedContext_labelInsideOptional));
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            newElement_1_identifiedContext_labelInsideOptional, newElement_1_identifiedContext_label);
                    }

                    {
                        jclass semanticTagStructStructClass_3;
                        err = chip::JniReferences::GetInstance().GetLocalClassRef(
                            env, "chip/devicecontroller/ChipStructs$AvAnalysisClusterSemanticTagStruct",
                            semanticTagStructStructClass_3);
                        if (err != CHIP_NO_ERROR)
                        {
                            ChipLogError(Zcl, "Could not find class ChipStructs$AvAnalysisClusterSemanticTagStruct");
                            return nullptr;
                        }

                        jmethodID semanticTagStructStructCtor_3;
                        err = chip::JniReferences::GetInstance().FindMethod(
                            env, semanticTagStructStructClass_3, "<init>",
                            "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/util/Optional;)V",
                            &semanticTagStructStructCtor_3);
                        if (err != CHIP_NO_ERROR || semanticTagStructStructCtor_3 == nullptr)
                        {
                            ChipLogError(Zcl, "Could not find ChipStructs$AvAnalysisClusterSemanticTagStruct constructor");
                            return nullptr;
                        }

                        newElement_1_identifiedContext =
                            env->NewObject(semanticTagStructStructClass_3, semanticTagStructStructCtor_3,
                                           newElement_1_identifiedContext_mfgCode, newElement_1_identifiedContext_namespaceID,
                                           newElement_1_identifiedContext_tag, newElement_1_identifiedContext_label);
                    }
                    jobject newElement_1_previousZone;
                    if (!entry_1.previousZone.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                                   newElement_1_previousZone);
                    }
                    else
                    {
                        jobject newElement_1_previousZoneInsideOptional;
                        if (entry_1.previousZone.Value().IsNull())
                        {
                            newElement_1_previousZoneInsideOptional = nullptr;
                        }
                        else
                        {
                            std::string newElement_1_previousZoneInsideOptionalClassName     = "java/lang/Integer";
                            std::string newElement_1_previousZoneInsideOptionalCtorSignature = "(I)V";
                            jint jninewElement_1_previousZoneInsideOptional =
                                static_cast<jint>(entry_1.previousZone.Value().Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                                newElement_1_previousZoneInsideOptionalClassName.c_str(),
                                newElement_1_previousZoneInsideOptionalCtorSignature.c_str(),
                                jninewElement_1_previousZoneInsideOptional, newElement_1_previousZoneInsideOptional);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            newElement_1_previousZoneInsideOptional, newElement_1_previousZone);
                    }
                    jobject newElement_1_currentZone;
                    if (!entry_1.currentZone.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                                   newElement_1_currentZone);
                    }
                    else
                    {
                        jobject newElement_1_currentZoneInsideOptional;
                        if (entry_1.currentZone.Value().IsNull())
                        {
                            newElement_1_currentZoneInsideOptional = nullptr;
                        }
                        else
                        {
                            std::string newElement_1_currentZoneInsideOptionalClassName     = "java/lang/Integer";
                            std::string newElement_1_currentZoneInsideOptionalCtorSignature = "(I)V";
                            jint jninewElement_1_currentZoneInsideOptional = static_cast<jint>(entry_1.currentZone.Value().Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                                newElement_1_currentZoneInsideOptionalClassName.c_str(),
                                newElement_1_currentZoneInsideOptionalCtorSignature.c_str(),
                                jninewElement_1_currentZoneInsideOptional, newElement_1_currentZoneInsideOptional);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            newElement_1_currentZoneInsideOptional, newElement_1_currentZone);
                    }
                    jobject newElement_1_startTime;
                    std::string newElement_1_startTimeClassName     = "java/lang/Long";
                    std::string newElement_1_startTimeCtorSignature = "(J)V";
                    jlong jninewElement_1_startTime                 = static_cast<jlong>(entry_1.startTime);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_1_startTimeClassName.c_str(), newElement_1_startTimeCtorSignature.c_str(),
                        jninewElement_1_startTime, newElement_1_startTime);
                    jobject newElement_1_endTime;
                    if (entry_1.endTime.IsNull())
                    {
                        newElement_1_endTime = nullptr;
                    }
                    else
                    {
                        std::string newElement_1_endTimeClassName     = "java/lang/Long";
                        std::string newElement_1_endTimeCtorSignature = "(J)V";
                        jlong jninewElement_1_endTime                 = static_cast<jlong>(entry_1.endTime.Value());
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                            newElement_1_endTimeClassName.c_str(), newElement_1_endTimeCtorSignature.c_str(),
                            jninewElement_1_endTime, newElement_1_endTime);
                    }

                    {
                        jclass trackedContextStructStructClass_2;
                        err = chip::JniReferences::GetInstance().GetLocalClassRef(
                            env, "chip/devicecontroller/ChipStructs$AvAnalysisClusterTrackedContextStruct",
                            trackedContextStructStructClass_2);
                        if (err != CHIP_NO_ERROR)
                        {
                            ChipLogError(Zcl, "Could not find class ChipStructs$AvAnalysisClusterTrackedContextStruct");
                            return nullptr;
                        }

                        jmethodID trackedContextStructStructCtor_2;
                        err = chip::JniReferences::GetInstance().FindMethod(
                            env, trackedContextStructStructClass_2, "<init>",
                            "(Ljava/lang/Integer;Lchip/devicecontroller/ChipStructs$AvAnalysisClusterSemanticTagStruct;Ljava/util/"
                            "Optional;Ljava/util/Optional;Ljava/lang/Long;Ljava/lang/Long;)V",
                            &trackedContextStructStructCtor_2);
                        if (err != CHIP_NO_ERROR || trackedContextStructStructCtor_2 == nullptr)
                        {
                            ChipLogError(Zcl, "Could not find ChipStructs$AvAnalysisClusterTrackedContextStruct constructor");
                            return nullptr;
                        }

                        newElement_1 = env->NewObject(trackedContextStructStructClass_2, trackedContextStructStructCtor_2,
                                                      newElement_1_identifiedContextID, newElement_1_identifiedContext,
                                                      newElement_1_previousZone, newElement_1_currentZone, newElement_1_startTime,
                                                      newElement_1_endTime);
                    }
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(
                        value_currentIdentifiedContextsInsideOptional, newElement_1);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                    value_currentIdentifiedContextsInsideOptional, value_currentIdentifiedContexts);
            }

            jobject value_expiredContexts;
            if (!cppValue.expiredContexts.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_expiredContexts);
            }
            else
            {
                jobject value_expiredContextsInsideOptional;
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_expiredContextsInsideOptional);

                auto iter_value_expiredContextsInsideOptional_1 = cppValue.expiredContexts.Value().begin();
                while (iter_value_expiredContextsInsideOptional_1.Next())
                {
                    auto & entry_1 = iter_value_expiredContextsInsideOptional_1.GetValue();
                    jobject newElement_1;
                    jobject newElement_1_identifiedContextID;
                    std::string newElement_1_identifiedContextIDClassName     = "java/lang/Integer";
                    std::string newElement_1_identifiedContextIDCtorSignature = "(I)V";
                    jint jninewElement_1_identifiedContextID                  = static_cast<jint>(entry_1.identifiedContextID);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1_identifiedContextIDClassName.c_str(), newElement_1_identifiedContextIDCtorSignature.c_str(),
                        jninewElement_1_identifiedContextID, newElement_1_identifiedContextID);
                    jobject newElement_1_identifiedContext;
                    jobject newElement_1_identifiedContext_mfgCode;
                    if (entry_1.identifiedContext.mfgCode.IsNull())
                    {
                        newElement_1_identifiedContext_mfgCode = nullptr;
                    }
                    else
                    {
                        std::string newElement_1_identifiedContext_mfgCodeClassName     = "java/lang/Integer";
                        std::string newElement_1_identifiedContext_mfgCodeCtorSignature = "(I)V";
                        jint jninewElement_1_identifiedContext_mfgCode =
                            static_cast<jint>(entry_1.identifiedContext.mfgCode.Value());
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                            newElement_1_identifiedContext_mfgCodeClassName.c_str(),
                            newElement_1_identifiedContext_mfgCodeCtorSignature.c_str(), jninewElement_1_identifiedContext_mfgCode,
                            newElement_1_identifiedContext_mfgCode);
                    }
                    jobject newElement_1_identifiedContext_namespaceID;
                    std::string newElement_1_identifiedContext_namespaceIDClassName     = "java/lang/Integer";
                    std::string newElement_1_identifiedContext_namespaceIDCtorSignature = "(I)V";
                    jint jninewElement_1_identifiedContext_namespaceID = static_cast<jint>(entry_1.identifiedContext.namespaceID);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1_identifiedContext_namespaceIDClassName.c_str(),
                        newElement_1_identifiedContext_namespaceIDCtorSignature.c_str(),
                        jninewElement_1_identifiedContext_namespaceID, newElement_1_identifiedContext_namespaceID);
                    jobject newElement_1_identifiedContext_tag;
                    std::string newElement_1_identifiedContext_tagClassName     = "java/lang/Integer";
                    std::string newElement_1_identifiedContext_tagCtorSignature = "(I)V";
                    jint jninewElement_1_identifiedContext_tag                  = static_cast<jint>(entry_1.identifiedContext.tag);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_1_identifiedContext_tagClassName.c_str(),
                        newElement_1_identifiedContext_tagCtorSignature.c_str(), jninewElement_1_identifiedContext_tag,
                        newElement_1_identifiedContext_tag);
                    jobject newElement_1_identifiedContext_label;
                    if (!entry_1.identifiedContext.label.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            nullptr, newElement_1_identifiedContext_label);
                    }
                    else
                    {
                        jobject newElement_1_identifiedContext_labelInsideOptional;
                        if (entry_1.identifiedContext.label.Value().IsNull())
                        {
                            newElement_1_identifiedContext_labelInsideOptional = nullptr;
                        }
                        else
                        {
                            LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(
                                entry_1.identifiedContext.label.Value().Value(),
                                newElement_1_identifiedContext_labelInsideOptional));
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            newElement_1_identifiedContext_labelInsideOptional, newElement_1_identifiedContext_label);
                    }

                    {
                        jclass semanticTagStructStructClass_3;
                        err = chip::JniReferences::GetInstance().GetLocalClassRef(
                            env, "chip/devicecontroller/ChipStructs$AvAnalysisClusterSemanticTagStruct",
                            semanticTagStructStructClass_3);
                        if (err != CHIP_NO_ERROR)
                        {
                            ChipLogError(Zcl, "Could not find class ChipStructs$AvAnalysisClusterSemanticTagStruct");
                            return nullptr;
                        }

                        jmethodID semanticTagStructStructCtor_3;
                        err = chip::JniReferences::GetInstance().FindMethod(
                            env, semanticTagStructStructClass_3, "<init>",
                            "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Integer;Ljava/util/Optional;)V",
                            &semanticTagStructStructCtor_3);
                        if (err != CHIP_NO_ERROR || semanticTagStructStructCtor_3 == nullptr)
                        {
                            ChipLogError(Zcl, "Could not find ChipStructs$AvAnalysisClusterSemanticTagStruct constructor");
                            return nullptr;
                        }

                        newElement_1_identifiedContext =
                            env->NewObject(semanticTagStructStructClass_3, semanticTagStructStructCtor_3,
                                           newElement_1_identifiedContext_mfgCode, newElement_1_identifiedContext_namespaceID,
                                           newElement_1_identifiedContext_tag, newElement_1_identifiedContext_label);
                    }
                    jobject newElement_1_previousZone;
                    if (!entry_1.previousZone.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                                   newElement_1_previousZone);
                    }
                    else
                    {
                        jobject newElement_1_previousZoneInsideOptional;
                        if (entry_1.previousZone.Value().IsNull())
                        {
                            newElement_1_previousZoneInsideOptional = nullptr;
                        }
                        else
                        {
                            std::string newElement_1_previousZoneInsideOptionalClassName     = "java/lang/Integer";
                            std::string newElement_1_previousZoneInsideOptionalCtorSignature = "(I)V";
                            jint jninewElement_1_previousZoneInsideOptional =
                                static_cast<jint>(entry_1.previousZone.Value().Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                                newElement_1_previousZoneInsideOptionalClassName.c_str(),
                                newElement_1_previousZoneInsideOptionalCtorSignature.c_str(),
                                jninewElement_1_previousZoneInsideOptional, newElement_1_previousZoneInsideOptional);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            newElement_1_previousZoneInsideOptional, newElement_1_previousZone);
                    }
                    jobject newElement_1_currentZone;
                    if (!entry_1.currentZone.HasValue())
                    {
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr,
                                                                                                   newElement_1_currentZone);
                    }
                    else
                    {
                        jobject newElement_1_currentZoneInsideOptional;
                        if (entry_1.currentZone.Value().IsNull())
                        {
                            newElement_1_currentZoneInsideOptional = nullptr;
                        }
                        else
                        {
                            std::string newElement_1_currentZoneInsideOptionalClassName     = "java/lang/Integer";
                            std::string newElement_1_currentZoneInsideOptionalCtorSignature = "(I)V";
                            jint jninewElement_1_currentZoneInsideOptional = static_cast<jint>(entry_1.currentZone.Value().Value());
                            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                                newElement_1_currentZoneInsideOptionalClassName.c_str(),
                                newElement_1_currentZoneInsideOptionalCtorSignature.c_str(),
                                jninewElement_1_currentZoneInsideOptional, newElement_1_currentZoneInsideOptional);
                        }
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(
                            newElement_1_currentZoneInsideOptional, newElement_1_currentZone);
                    }
                    jobject newElement_1_startTime;
                    std::string newElement_1_startTimeClassName     = "java/lang/Long";
                    std::string newElement_1_startTimeCtorSignature = "(J)V";
                    jlong jninewElement_1_startTime                 = static_cast<jlong>(entry_1.startTime);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                        newElement_1_startTimeClassName.c_str(), newElement_1_startTimeCtorSignature.c_str(),
                        jninewElement_1_startTime, newElement_1_startTime);
                    jobject newElement_1_endTime;
                    if (entry_1.endTime.IsNull())
                    {
                        newElement_1_endTime = nullptr;
                    }
                    else
                    {
                        std::string newElement_1_endTimeClassName     = "java/lang/Long";
                        std::string newElement_1_endTimeCtorSignature = "(J)V";
                        jlong jninewElement_1_endTime                 = static_cast<jlong>(entry_1.endTime.Value());
                        TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                            newElement_1_endTimeClassName.c_str(), newElement_1_endTimeCtorSignature.c_str(),
                            jninewElement_1_endTime, newElement_1_endTime);
                    }

                    {
                        jclass trackedContextStructStructClass_2;
                        err = chip::JniReferences::GetInstance().GetLocalClassRef(
                            env, "chip/devicecontroller/ChipStructs$AvAnalysisClusterTrackedContextStruct",
                            trackedContextStructStructClass_2);
                        if (err != CHIP_NO_ERROR)
                        {
                            ChipLogError(Zcl, "Could not find class ChipStructs$AvAnalysisClusterTrackedContextStruct");
                            return nullptr;
                        }

                        jmethodID trackedContextStructStructCtor_2;
                        err = chip::JniReferences::GetInstance().FindMethod(
                            env, trackedContextStructStructClass_2, "<init>",
                            "(Ljava/lang/Integer;Lchip/devicecontroller/ChipStructs$AvAnalysisClusterSemanticTagStruct;Ljava/util/"
                            "Optional;Ljava/util/Optional;Ljava/lang/Long;Ljava/lang/Long;)V",
                            &trackedContextStructStructCtor_2);
                        if (err != CHIP_NO_ERROR || trackedContextStructStructCtor_2 == nullptr)
                        {
                            ChipLogError(Zcl, "Could not find ChipStructs$AvAnalysisClusterTrackedContextStruct constructor");
                            return nullptr;
                        }

                        newElement_1 = env->NewObject(trackedContextStructStructClass_2, trackedContextStructStructCtor_2,
                                                      newElement_1_identifiedContextID, newElement_1_identifiedContext,
                                                      newElement_1_previousZone, newElement_1_currentZone, newElement_1_startTime,
                                                      newElement_1_endTime);
                    }
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_expiredContextsInsideOptional,
                                                                                          newElement_1);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_expiredContextsInsideOptional,
                                                                                           value_expiredContexts);
            }

            jclass perceivedContextStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$AvAnalysisClusterPerceivedContextEvent", perceivedContextStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$AvAnalysisClusterPerceivedContextEvent");
                return nullptr;
            }

            jmethodID perceivedContextStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, perceivedContextStructClass, "<init>",
                                                                "(Ljava/lang/Integer;Ljava/util/Optional;Ljava/util/Optional;Ljava/"
                                                                "util/Optional;Ljava/util/Optional;Ljava/util/Optional;)V",
                                                                &perceivedContextStructCtor);
            if (err != CHIP_NO_ERROR || perceivedContextStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$AvAnalysisClusterPerceivedContextEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(perceivedContextStructClass, perceivedContextStructCtor, value_sessionID,
                                           value_sourceNodeID, value_sourceStartTimestamp, value_newIdentifiedContexts,
                                           value_currentIdentifiedContexts, value_expiredContexts);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::CommodityTariff::Id: {
        using namespace app::Clusters::CommodityTariff;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::EcosystemInformation::Id: {
        using namespace app::Clusters::EcosystemInformation;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::CommissionerControl::Id: {
        using namespace app::Clusters::CommissionerControl;
        switch (aPath.mEventId)
        {
        case Events::CommissioningRequestResult::Id: {
            Events::CommissioningRequestResult::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_requestID;
            std::string value_requestIDClassName     = "java/lang/Long";
            std::string value_requestIDCtorSignature = "(J)V";
            jlong jnivalue_requestID                 = static_cast<jlong>(cppValue.requestID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_requestIDClassName.c_str(), value_requestIDCtorSignature.c_str(), jnivalue_requestID, value_requestID);

            jobject value_clientNodeID;
            std::string value_clientNodeIDClassName     = "java/lang/Long";
            std::string value_clientNodeIDCtorSignature = "(J)V";
            jlong jnivalue_clientNodeID                 = static_cast<jlong>(cppValue.clientNodeID);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_clientNodeIDClassName.c_str(), value_clientNodeIDCtorSignature.c_str(), jnivalue_clientNodeID,
                value_clientNodeID);

            jobject value_statusCode;
            std::string value_statusCodeClassName     = "java/lang/Integer";
            std::string value_statusCodeCtorSignature = "(I)V";
            jint jnivalue_statusCode                  = static_cast<jint>(cppValue.statusCode);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_statusCodeClassName.c_str(), value_statusCodeCtorSignature.c_str(), jnivalue_statusCode, value_statusCode);

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass commissioningRequestResultStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$CommissionerControlClusterCommissioningRequestResultEvent",
                commissioningRequestResultStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl,
                             "Could not find class ChipEventStructs$CommissionerControlClusterCommissioningRequestResultEvent");
                return nullptr;
            }

            jmethodID commissioningRequestResultStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, commissioningRequestResultStructClass, "<init>",
                "(Ljava/lang/Long;Ljava/lang/Long;Ljava/lang/Integer;Ljava/lang/Integer;)V", &commissioningRequestResultStructCtor);
            if (err != CHIP_NO_ERROR || commissioningRequestResultStructCtor == nullptr)
            {
                ChipLogError(
                    Zcl, "Could not find ChipEventStructs$CommissionerControlClusterCommissioningRequestResultEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(commissioningRequestResultStructClass, commissioningRequestResultStructCtor,
                                           value_requestID, value_clientNodeID, value_statusCode, value_fabricIndex);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::JointFabricDatastore::Id: {
        using namespace app::Clusters::JointFabricDatastore;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::JointFabricAdministrator::Id: {
        using namespace app::Clusters::JointFabricAdministrator;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TlsCertificateManagement::Id: {
        using namespace app::Clusters::TlsCertificateManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TlsClientManagement::Id: {
        using namespace app::Clusters::TlsClientManagement;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::MeterIdentification::Id: {
        using namespace app::Clusters::MeterIdentification;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::CommodityMetering::Id: {
        using namespace app::Clusters::CommodityMetering;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::UnitTesting::Id: {
        using namespace app::Clusters::UnitTesting;
        switch (aPath.mEventId)
        {
        case Events::TestEvent::Id: {
            Events::TestEvent::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_arg1;
            std::string value_arg1ClassName     = "java/lang/Integer";
            std::string value_arg1CtorSignature = "(I)V";
            jint jnivalue_arg1                  = static_cast<jint>(cppValue.arg1);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_arg1ClassName.c_str(), value_arg1CtorSignature.c_str(), jnivalue_arg1, value_arg1);

            jobject value_arg2;
            std::string value_arg2ClassName     = "java/lang/Integer";
            std::string value_arg2CtorSignature = "(I)V";
            jint jnivalue_arg2                  = static_cast<jint>(cppValue.arg2);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_arg2ClassName.c_str(), value_arg2CtorSignature.c_str(), jnivalue_arg2, value_arg2);

            jobject value_arg3;
            std::string value_arg3ClassName     = "java/lang/Boolean";
            std::string value_arg3CtorSignature = "(Z)V";
            jboolean jnivalue_arg3              = static_cast<jboolean>(cppValue.arg3);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_arg3ClassName.c_str(), value_arg3CtorSignature.c_str(), jnivalue_arg3, value_arg3);

            jobject value_arg4;
            jobject value_arg4_a;
            std::string value_arg4_aClassName     = "java/lang/Integer";
            std::string value_arg4_aCtorSignature = "(I)V";
            jint jnivalue_arg4_a                  = static_cast<jint>(cppValue.arg4.a);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_arg4_aClassName.c_str(), value_arg4_aCtorSignature.c_str(), jnivalue_arg4_a, value_arg4_a);
            jobject value_arg4_b;
            std::string value_arg4_bClassName     = "java/lang/Boolean";
            std::string value_arg4_bCtorSignature = "(Z)V";
            jboolean jnivalue_arg4_b              = static_cast<jboolean>(cppValue.arg4.b);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                value_arg4_bClassName.c_str(), value_arg4_bCtorSignature.c_str(), jnivalue_arg4_b, value_arg4_b);
            jobject value_arg4_c;
            std::string value_arg4_cClassName     = "java/lang/Integer";
            std::string value_arg4_cCtorSignature = "(I)V";
            jint jnivalue_arg4_c                  = static_cast<jint>(cppValue.arg4.c);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_arg4_cClassName.c_str(), value_arg4_cCtorSignature.c_str(), jnivalue_arg4_c, value_arg4_c);
            jobject value_arg4_d;
            jbyteArray value_arg4_dByteArray = env->NewByteArray(static_cast<jsize>(cppValue.arg4.d.size()));
            env->SetByteArrayRegion(value_arg4_dByteArray, 0, static_cast<jsize>(cppValue.arg4.d.size()),
                                    reinterpret_cast<const jbyte *>(cppValue.arg4.d.data()));
            value_arg4_d = value_arg4_dByteArray;
            jobject value_arg4_e;
            LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(cppValue.arg4.e, value_arg4_e));
            jobject value_arg4_f;
            std::string value_arg4_fClassName     = "java/lang/Integer";
            std::string value_arg4_fCtorSignature = "(I)V";
            jint jnivalue_arg4_f                  = static_cast<jint>(cppValue.arg4.f.Raw());
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_arg4_fClassName.c_str(), value_arg4_fCtorSignature.c_str(), jnivalue_arg4_f, value_arg4_f);
            jobject value_arg4_g;
            std::string value_arg4_gClassName     = "java/lang/Float";
            std::string value_arg4_gCtorSignature = "(F)V";
            jfloat jnivalue_arg4_g                = static_cast<jfloat>(cppValue.arg4.g);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jfloat>(
                value_arg4_gClassName.c_str(), value_arg4_gCtorSignature.c_str(), jnivalue_arg4_g, value_arg4_g);
            jobject value_arg4_h;
            std::string value_arg4_hClassName     = "java/lang/Double";
            std::string value_arg4_hCtorSignature = "(D)V";
            jdouble jnivalue_arg4_h               = static_cast<jdouble>(cppValue.arg4.h);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jdouble>(
                value_arg4_hClassName.c_str(), value_arg4_hCtorSignature.c_str(), jnivalue_arg4_h, value_arg4_h);
            jobject value_arg4_i;
            if (!cppValue.arg4.i.HasValue())
            {
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, value_arg4_i);
            }
            else
            {
                jobject value_arg4_iInsideOptional;
                std::string value_arg4_iInsideOptionalClassName     = "java/lang/Integer";
                std::string value_arg4_iInsideOptionalCtorSignature = "(I)V";
                jint jnivalue_arg4_iInsideOptional                  = static_cast<jint>(cppValue.arg4.i.Value());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    value_arg4_iInsideOptionalClassName.c_str(), value_arg4_iInsideOptionalCtorSignature.c_str(),
                    jnivalue_arg4_iInsideOptional, value_arg4_iInsideOptional);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(value_arg4_iInsideOptional,
                                                                                           value_arg4_i);
            }

            {
                jclass simpleStructStructClass_0;
                err = chip::JniReferences::GetInstance().GetLocalClassRef(
                    env, "chip/devicecontroller/ChipStructs$UnitTestingClusterSimpleStruct", simpleStructStructClass_0);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(Zcl, "Could not find class ChipStructs$UnitTestingClusterSimpleStruct");
                    return nullptr;
                }

                jmethodID simpleStructStructCtor_0;
                err = chip::JniReferences::GetInstance().FindMethod(
                    env, simpleStructStructClass_0, "<init>",
                    "(Ljava/lang/Integer;Ljava/lang/Boolean;Ljava/lang/Integer;[BLjava/lang/String;Ljava/lang/Integer;Ljava/lang/"
                    "Float;Ljava/lang/Double;Ljava/util/Optional;)V",
                    &simpleStructStructCtor_0);
                if (err != CHIP_NO_ERROR || simpleStructStructCtor_0 == nullptr)
                {
                    ChipLogError(Zcl, "Could not find ChipStructs$UnitTestingClusterSimpleStruct constructor");
                    return nullptr;
                }

                value_arg4 =
                    env->NewObject(simpleStructStructClass_0, simpleStructStructCtor_0, value_arg4_a, value_arg4_b, value_arg4_c,
                                   value_arg4_d, value_arg4_e, value_arg4_f, value_arg4_g, value_arg4_h, value_arg4_i);
            }

            jobject value_arg5;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_arg5);

            auto iter_value_arg5_0 = cppValue.arg5.begin();
            while (iter_value_arg5_0.Next())
            {
                auto & entry_0 = iter_value_arg5_0.GetValue();
                jobject newElement_0;
                jobject newElement_0_a;
                std::string newElement_0_aClassName     = "java/lang/Integer";
                std::string newElement_0_aCtorSignature = "(I)V";
                jint jninewElement_0_a                  = static_cast<jint>(entry_0.a);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_aClassName.c_str(), newElement_0_aCtorSignature.c_str(), jninewElement_0_a, newElement_0_a);
                jobject newElement_0_b;
                std::string newElement_0_bClassName     = "java/lang/Boolean";
                std::string newElement_0_bCtorSignature = "(Z)V";
                jboolean jninewElement_0_b              = static_cast<jboolean>(entry_0.b);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jboolean>(
                    newElement_0_bClassName.c_str(), newElement_0_bCtorSignature.c_str(), jninewElement_0_b, newElement_0_b);
                jobject newElement_0_c;
                std::string newElement_0_cClassName     = "java/lang/Integer";
                std::string newElement_0_cCtorSignature = "(I)V";
                jint jninewElement_0_c                  = static_cast<jint>(entry_0.c);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_cClassName.c_str(), newElement_0_cCtorSignature.c_str(), jninewElement_0_c, newElement_0_c);
                jobject newElement_0_d;
                jbyteArray newElement_0_dByteArray = env->NewByteArray(static_cast<jsize>(entry_0.d.size()));
                env->SetByteArrayRegion(newElement_0_dByteArray, 0, static_cast<jsize>(entry_0.d.size()),
                                        reinterpret_cast<const jbyte *>(entry_0.d.data()));
                newElement_0_d = newElement_0_dByteArray;
                jobject newElement_0_e;
                LogErrorOnFailure(chip::JniReferences::GetInstance().CharToStringUTF(entry_0.e, newElement_0_e));
                jobject newElement_0_f;
                std::string newElement_0_fClassName     = "java/lang/Integer";
                std::string newElement_0_fCtorSignature = "(I)V";
                jint jninewElement_0_f                  = static_cast<jint>(entry_0.f.Raw());
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0_fClassName.c_str(), newElement_0_fCtorSignature.c_str(), jninewElement_0_f, newElement_0_f);
                jobject newElement_0_g;
                std::string newElement_0_gClassName     = "java/lang/Float";
                std::string newElement_0_gCtorSignature = "(F)V";
                jfloat jninewElement_0_g                = static_cast<jfloat>(entry_0.g);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jfloat>(
                    newElement_0_gClassName.c_str(), newElement_0_gCtorSignature.c_str(), jninewElement_0_g, newElement_0_g);
                jobject newElement_0_h;
                std::string newElement_0_hClassName     = "java/lang/Double";
                std::string newElement_0_hCtorSignature = "(D)V";
                jdouble jninewElement_0_h               = static_cast<jdouble>(entry_0.h);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jdouble>(
                    newElement_0_hClassName.c_str(), newElement_0_hCtorSignature.c_str(), jninewElement_0_h, newElement_0_h);
                jobject newElement_0_i;
                if (!entry_0.i.HasValue())
                {
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(nullptr, newElement_0_i);
                }
                else
                {
                    jobject newElement_0_iInsideOptional;
                    std::string newElement_0_iInsideOptionalClassName     = "java/lang/Integer";
                    std::string newElement_0_iInsideOptionalCtorSignature = "(I)V";
                    jint jninewElement_0_iInsideOptional                  = static_cast<jint>(entry_0.i.Value());
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                        newElement_0_iInsideOptionalClassName.c_str(), newElement_0_iInsideOptionalCtorSignature.c_str(),
                        jninewElement_0_iInsideOptional, newElement_0_iInsideOptional);
                    TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateOptional(newElement_0_iInsideOptional,
                                                                                               newElement_0_i);
                }

                {
                    jclass simpleStructStructClass_1;
                    err = chip::JniReferences::GetInstance().GetLocalClassRef(
                        env, "chip/devicecontroller/ChipStructs$UnitTestingClusterSimpleStruct", simpleStructStructClass_1);
                    if (err != CHIP_NO_ERROR)
                    {
                        ChipLogError(Zcl, "Could not find class ChipStructs$UnitTestingClusterSimpleStruct");
                        return nullptr;
                    }

                    jmethodID simpleStructStructCtor_1;
                    err = chip::JniReferences::GetInstance().FindMethod(
                        env, simpleStructStructClass_1, "<init>",
                        "(Ljava/lang/Integer;Ljava/lang/Boolean;Ljava/lang/Integer;[BLjava/lang/String;Ljava/lang/Integer;Ljava/"
                        "lang/Float;Ljava/lang/Double;Ljava/util/Optional;)V",
                        &simpleStructStructCtor_1);
                    if (err != CHIP_NO_ERROR || simpleStructStructCtor_1 == nullptr)
                    {
                        ChipLogError(Zcl, "Could not find ChipStructs$UnitTestingClusterSimpleStruct constructor");
                        return nullptr;
                    }

                    newElement_0 = env->NewObject(simpleStructStructClass_1, simpleStructStructCtor_1, newElement_0_a,
                                                  newElement_0_b, newElement_0_c, newElement_0_d, newElement_0_e, newElement_0_f,
                                                  newElement_0_g, newElement_0_h, newElement_0_i);
                }
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_arg5, newElement_0);
            }

            jobject value_arg6;
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateArrayList(value_arg6);

            auto iter_value_arg6_0 = cppValue.arg6.begin();
            while (iter_value_arg6_0.Next())
            {
                auto & entry_0 = iter_value_arg6_0.GetValue();
                jobject newElement_0;
                std::string newElement_0ClassName     = "java/lang/Integer";
                std::string newElement_0CtorSignature = "(I)V";
                jint jninewElement_0                  = static_cast<jint>(entry_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                    newElement_0ClassName.c_str(), newElement_0CtorSignature.c_str(), jninewElement_0, newElement_0);
                TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().AddToList(value_arg6, newElement_0);
            }

            jclass testEventStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$UnitTestingClusterTestEventEvent", testEventStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$UnitTestingClusterTestEventEvent");
                return nullptr;
            }

            jmethodID testEventStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, testEventStructClass, "<init>",
                "(Ljava/lang/Integer;Ljava/lang/Integer;Ljava/lang/Boolean;Lchip/devicecontroller/"
                "ChipStructs$UnitTestingClusterSimpleStruct;Ljava/util/ArrayList;Ljava/util/ArrayList;)V",
                &testEventStructCtor);
            if (err != CHIP_NO_ERROR || testEventStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$UnitTestingClusterTestEventEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(testEventStructClass, testEventStructCtor, value_arg1, value_arg2, value_arg3,
                                           value_arg4, value_arg5, value_arg6);

            return value;
        }
        case Events::TestFabricScopedEvent::Id: {
            Events::TestFabricScopedEvent::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass testFabricScopedEventStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$UnitTestingClusterTestFabricScopedEventEvent",
                testFabricScopedEventStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$UnitTestingClusterTestFabricScopedEventEvent");
                return nullptr;
            }

            jmethodID testFabricScopedEventStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, testFabricScopedEventStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &testFabricScopedEventStructCtor);
            if (err != CHIP_NO_ERROR || testFabricScopedEventStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$UnitTestingClusterTestFabricScopedEventEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(testFabricScopedEventStructClass, testFabricScopedEventStructCtor, value_fabricIndex);

            return value;
        }
        case Events::TestDifferentVendorMeiEvent::Id: {
            Events::TestDifferentVendorMeiEvent::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_arg1;
            std::string value_arg1ClassName     = "java/lang/Integer";
            std::string value_arg1CtorSignature = "(I)V";
            jint jnivalue_arg1                  = static_cast<jint>(cppValue.arg1);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_arg1ClassName.c_str(), value_arg1CtorSignature.c_str(), jnivalue_arg1, value_arg1);

            jclass testDifferentVendorMeiEventStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$UnitTestingClusterTestDifferentVendorMeiEventEvent",
                testDifferentVendorMeiEventStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$UnitTestingClusterTestDifferentVendorMeiEventEvent");
                return nullptr;
            }

            jmethodID testDifferentVendorMeiEventStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(env, testDifferentVendorMeiEventStructClass, "<init>",
                                                                "(Ljava/lang/Integer;)V", &testDifferentVendorMeiEventStructCtor);
            if (err != CHIP_NO_ERROR || testDifferentVendorMeiEventStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$UnitTestingClusterTestDifferentVendorMeiEventEvent constructor");
                return nullptr;
            }

            jobject value =
                env->NewObject(testDifferentVendorMeiEventStructClass, testDifferentVendorMeiEventStructCtor, value_arg1);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::FaultInjection::Id: {
        using namespace app::Clusters::FaultInjection;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::SampleMei::Id: {
        using namespace app::Clusters::SampleMei;
        switch (aPath.mEventId)
        {
        case Events::PingCountEvent::Id: {
            Events::PingCountEvent::DecodableType cppValue;
            *aError = app::DataModel::Decode(aReader, cppValue);
            if (*aError != CHIP_NO_ERROR)
            {
                return nullptr;
            }
            jobject value_count;
            std::string value_countClassName     = "java/lang/Long";
            std::string value_countCtorSignature = "(J)V";
            jlong jnivalue_count                 = static_cast<jlong>(cppValue.count);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jlong>(
                value_countClassName.c_str(), value_countCtorSignature.c_str(), jnivalue_count, value_count);

            jobject value_fabricIndex;
            std::string value_fabricIndexClassName     = "java/lang/Integer";
            std::string value_fabricIndexCtorSignature = "(I)V";
            jint jnivalue_fabricIndex                  = static_cast<jint>(cppValue.fabricIndex);
            TEMPORARY_RETURN_IGNORED chip::JniReferences::GetInstance().CreateBoxedObject<jint>(
                value_fabricIndexClassName.c_str(), value_fabricIndexCtorSignature.c_str(), jnivalue_fabricIndex,
                value_fabricIndex);

            jclass pingCountEventStructClass;
            err = chip::JniReferences::GetInstance().GetLocalClassRef(
                env, "chip/devicecontroller/ChipEventStructs$SampleMeiClusterPingCountEventEvent", pingCountEventStructClass);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "Could not find class ChipEventStructs$SampleMeiClusterPingCountEventEvent");
                return nullptr;
            }

            jmethodID pingCountEventStructCtor;
            err = chip::JniReferences::GetInstance().FindMethod(
                env, pingCountEventStructClass, "<init>", "(Ljava/lang/Long;Ljava/lang/Integer;)V", &pingCountEventStructCtor);
            if (err != CHIP_NO_ERROR || pingCountEventStructCtor == nullptr)
            {
                ChipLogError(Zcl, "Could not find ChipEventStructs$SampleMeiClusterPingCountEventEvent constructor");
                return nullptr;
            }

            jobject value = env->NewObject(pingCountEventStructClass, pingCountEventStructCtor, value_count, value_fabricIndex);

            return value;
        }
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    case app::Clusters::TestHiddenManufacturerSpecific::Id: {
        using namespace app::Clusters::TestHiddenManufacturerSpecific;
        switch (aPath.mEventId)
        {
        default:
            *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
            break;
        }
        break;
    }
    default:
        *aError = CHIP_ERROR_IM_MALFORMED_EVENT_PATH_IB;
        break;
    }
    return nullptr;
}

} // namespace chip
