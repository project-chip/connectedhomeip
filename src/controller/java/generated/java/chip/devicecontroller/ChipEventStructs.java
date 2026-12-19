/*
 *
 *    Copyright (c) 2023 Project CHIP Authors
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
package chip.devicecontroller;

import javax.annotation.Nullable;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Optional;

import static chip.devicecontroller.ChipTLVType.*;

public class ChipEventStructs {
public static class AccessControlClusterAccessControlEntryChangedEvent {
  public @Nullable Long adminNodeID;
  public @Nullable Integer adminPasscodeID;
  public Integer changeType;
  public @Nullable ChipStructs.AccessControlClusterAccessControlEntryStruct latestValue;
  public Integer fabricIndex;
  private static final long ADMIN_NODE_ID_ID = 1L;
  private static final long ADMIN_PASSCODE_ID_ID = 2L;
  private static final long CHANGE_TYPE_ID = 3L;
  private static final long LATEST_VALUE_ID = 4L;
  private static final long FABRIC_INDEX_ID = 254L;

  public AccessControlClusterAccessControlEntryChangedEvent(
    @Nullable Long adminNodeID,
    @Nullable Integer adminPasscodeID,
    Integer changeType,
    @Nullable ChipStructs.AccessControlClusterAccessControlEntryStruct latestValue,
    Integer fabricIndex
  ) {
    this.adminNodeID = adminNodeID;
    this.adminPasscodeID = adminPasscodeID;
    this.changeType = changeType;
    this.latestValue = latestValue;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ADMIN_NODE_ID_ID, adminNodeID != null ? new UIntType(adminNodeID) : new NullType()));
    values.add(new StructElement(ADMIN_PASSCODE_ID_ID, adminPasscodeID != null ? new UIntType(adminPasscodeID) : new NullType()));
    values.add(new StructElement(CHANGE_TYPE_ID, new UIntType(changeType)));
    values.add(new StructElement(LATEST_VALUE_ID, latestValue != null ? latestValue.encodeTlv() : new NullType()));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static AccessControlClusterAccessControlEntryChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    @Nullable Long adminNodeID = null;
    @Nullable Integer adminPasscodeID = null;
    Integer changeType = null;
    @Nullable ChipStructs.AccessControlClusterAccessControlEntryStruct latestValue = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ADMIN_NODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          adminNodeID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == ADMIN_PASSCODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          adminPasscodeID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == CHANGE_TYPE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          changeType = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == LATEST_VALUE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          latestValue = ChipStructs.AccessControlClusterAccessControlEntryStruct.decodeTlv(castingValue);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new AccessControlClusterAccessControlEntryChangedEvent(
      adminNodeID,
      adminPasscodeID,
      changeType,
      latestValue,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AccessControlClusterAccessControlEntryChangedEvent {\n");
    output.append("\tadminNodeID: ");
    output.append(adminNodeID);
    output.append("\n");
    output.append("\tadminPasscodeID: ");
    output.append(adminPasscodeID);
    output.append("\n");
    output.append("\tchangeType: ");
    output.append(changeType);
    output.append("\n");
    output.append("\tlatestValue: ");
    output.append(latestValue);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AccessControlClusterAccessControlExtensionChangedEvent {
  public @Nullable Long adminNodeID;
  public @Nullable Integer adminPasscodeID;
  public Integer changeType;
  public @Nullable ChipStructs.AccessControlClusterAccessControlExtensionStruct latestValue;
  public Integer fabricIndex;
  private static final long ADMIN_NODE_ID_ID = 1L;
  private static final long ADMIN_PASSCODE_ID_ID = 2L;
  private static final long CHANGE_TYPE_ID = 3L;
  private static final long LATEST_VALUE_ID = 4L;
  private static final long FABRIC_INDEX_ID = 254L;

  public AccessControlClusterAccessControlExtensionChangedEvent(
    @Nullable Long adminNodeID,
    @Nullable Integer adminPasscodeID,
    Integer changeType,
    @Nullable ChipStructs.AccessControlClusterAccessControlExtensionStruct latestValue,
    Integer fabricIndex
  ) {
    this.adminNodeID = adminNodeID;
    this.adminPasscodeID = adminPasscodeID;
    this.changeType = changeType;
    this.latestValue = latestValue;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ADMIN_NODE_ID_ID, adminNodeID != null ? new UIntType(adminNodeID) : new NullType()));
    values.add(new StructElement(ADMIN_PASSCODE_ID_ID, adminPasscodeID != null ? new UIntType(adminPasscodeID) : new NullType()));
    values.add(new StructElement(CHANGE_TYPE_ID, new UIntType(changeType)));
    values.add(new StructElement(LATEST_VALUE_ID, latestValue != null ? latestValue.encodeTlv() : new NullType()));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static AccessControlClusterAccessControlExtensionChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    @Nullable Long adminNodeID = null;
    @Nullable Integer adminPasscodeID = null;
    Integer changeType = null;
    @Nullable ChipStructs.AccessControlClusterAccessControlExtensionStruct latestValue = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ADMIN_NODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          adminNodeID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == ADMIN_PASSCODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          adminPasscodeID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == CHANGE_TYPE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          changeType = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == LATEST_VALUE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          latestValue = ChipStructs.AccessControlClusterAccessControlExtensionStruct.decodeTlv(castingValue);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new AccessControlClusterAccessControlExtensionChangedEvent(
      adminNodeID,
      adminPasscodeID,
      changeType,
      latestValue,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AccessControlClusterAccessControlExtensionChangedEvent {\n");
    output.append("\tadminNodeID: ");
    output.append(adminNodeID);
    output.append("\n");
    output.append("\tadminPasscodeID: ");
    output.append(adminPasscodeID);
    output.append("\n");
    output.append("\tchangeType: ");
    output.append(changeType);
    output.append("\n");
    output.append("\tlatestValue: ");
    output.append(latestValue);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AccessControlClusterFabricRestrictionReviewUpdateEvent {
  public Long token;
  public Optional<String> instruction;
  public Optional<String> ARLRequestFlowUrl;
  public Integer fabricIndex;
  private static final long TOKEN_ID = 0L;
  private static final long INSTRUCTION_ID = 1L;
  private static final long ARL_REQUEST_FLOW_URL_ID = 2L;
  private static final long FABRIC_INDEX_ID = 254L;

  public AccessControlClusterFabricRestrictionReviewUpdateEvent(
    Long token,
    Optional<String> instruction,
    Optional<String> ARLRequestFlowUrl,
    Integer fabricIndex
  ) {
    this.token = token;
    this.instruction = instruction;
    this.ARLRequestFlowUrl = ARLRequestFlowUrl;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(TOKEN_ID, new UIntType(token)));
    values.add(new StructElement(INSTRUCTION_ID, instruction.<BaseTLVType>map((nonOptionalinstruction) -> new StringType(nonOptionalinstruction)).orElse(new EmptyType())));
    values.add(new StructElement(ARL_REQUEST_FLOW_URL_ID, ARLRequestFlowUrl.<BaseTLVType>map((nonOptionalARLRequestFlowUrl) -> new StringType(nonOptionalARLRequestFlowUrl)).orElse(new EmptyType())));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static AccessControlClusterFabricRestrictionReviewUpdateEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long token = null;
    Optional<String> instruction = Optional.empty();
    Optional<String> ARLRequestFlowUrl = Optional.empty();
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == TOKEN_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          token = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == INSTRUCTION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.String) {
          StringType castingValue = element.value(StringType.class);
          instruction = Optional.of(castingValue.value(String.class));
        }
      } else if (element.contextTagNum() == ARL_REQUEST_FLOW_URL_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.String) {
          StringType castingValue = element.value(StringType.class);
          ARLRequestFlowUrl = Optional.of(castingValue.value(String.class));
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new AccessControlClusterFabricRestrictionReviewUpdateEvent(
      token,
      instruction,
      ARLRequestFlowUrl,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AccessControlClusterFabricRestrictionReviewUpdateEvent {\n");
    output.append("\ttoken: ");
    output.append(token);
    output.append("\n");
    output.append("\tinstruction: ");
    output.append(instruction);
    output.append("\n");
    output.append("\tARLRequestFlowUrl: ");
    output.append(ARLRequestFlowUrl);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AccessControlClusterAuxiliaryAccessUpdatedEvent {
  public @Nullable Long adminNodeID;
  public Integer fabricIndex;
  private static final long ADMIN_NODE_ID_ID = 0L;
  private static final long FABRIC_INDEX_ID = 254L;

  public AccessControlClusterAuxiliaryAccessUpdatedEvent(
    @Nullable Long adminNodeID,
    Integer fabricIndex
  ) {
    this.adminNodeID = adminNodeID;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ADMIN_NODE_ID_ID, adminNodeID != null ? new UIntType(adminNodeID) : new NullType()));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static AccessControlClusterAuxiliaryAccessUpdatedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    @Nullable Long adminNodeID = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ADMIN_NODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          adminNodeID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new AccessControlClusterAuxiliaryAccessUpdatedEvent(
      adminNodeID,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AccessControlClusterAuxiliaryAccessUpdatedEvent {\n");
    output.append("\tadminNodeID: ");
    output.append(adminNodeID);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ActionsClusterStateChangedEvent {
  public Integer actionID;
  public Long invokeID;
  public Integer newState;
  private static final long ACTION_ID_ID = 0L;
  private static final long INVOKE_ID_ID = 1L;
  private static final long NEW_STATE_ID = 2L;

  public ActionsClusterStateChangedEvent(
    Integer actionID,
    Long invokeID,
    Integer newState
  ) {
    this.actionID = actionID;
    this.invokeID = invokeID;
    this.newState = newState;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ACTION_ID_ID, new UIntType(actionID)));
    values.add(new StructElement(INVOKE_ID_ID, new UIntType(invokeID)));
    values.add(new StructElement(NEW_STATE_ID, new UIntType(newState)));

    return new StructType(values);
  }

  public static ActionsClusterStateChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer actionID = null;
    Long invokeID = null;
    Integer newState = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ACTION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          actionID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == INVOKE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          invokeID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == NEW_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          newState = castingValue.value(Integer.class);
        }
      }
    }
    return new ActionsClusterStateChangedEvent(
      actionID,
      invokeID,
      newState
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ActionsClusterStateChangedEvent {\n");
    output.append("\tactionID: ");
    output.append(actionID);
    output.append("\n");
    output.append("\tinvokeID: ");
    output.append(invokeID);
    output.append("\n");
    output.append("\tnewState: ");
    output.append(newState);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ActionsClusterActionFailedEvent {
  public Integer actionID;
  public Long invokeID;
  public Integer newState;
  public Integer error;
  private static final long ACTION_ID_ID = 0L;
  private static final long INVOKE_ID_ID = 1L;
  private static final long NEW_STATE_ID = 2L;
  private static final long ERROR_ID = 3L;

  public ActionsClusterActionFailedEvent(
    Integer actionID,
    Long invokeID,
    Integer newState,
    Integer error
  ) {
    this.actionID = actionID;
    this.invokeID = invokeID;
    this.newState = newState;
    this.error = error;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ACTION_ID_ID, new UIntType(actionID)));
    values.add(new StructElement(INVOKE_ID_ID, new UIntType(invokeID)));
    values.add(new StructElement(NEW_STATE_ID, new UIntType(newState)));
    values.add(new StructElement(ERROR_ID, new UIntType(error)));

    return new StructType(values);
  }

  public static ActionsClusterActionFailedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer actionID = null;
    Long invokeID = null;
    Integer newState = null;
    Integer error = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ACTION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          actionID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == INVOKE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          invokeID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == NEW_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          newState = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == ERROR_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          error = castingValue.value(Integer.class);
        }
      }
    }
    return new ActionsClusterActionFailedEvent(
      actionID,
      invokeID,
      newState,
      error
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ActionsClusterActionFailedEvent {\n");
    output.append("\tactionID: ");
    output.append(actionID);
    output.append("\n");
    output.append("\tinvokeID: ");
    output.append(invokeID);
    output.append("\n");
    output.append("\tnewState: ");
    output.append(newState);
    output.append("\n");
    output.append("\terror: ");
    output.append(error);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BasicInformationClusterStartUpEvent {
  public Long softwareVersion;
  private static final long SOFTWARE_VERSION_ID = 0L;

  public BasicInformationClusterStartUpEvent(
    Long softwareVersion
  ) {
    this.softwareVersion = softwareVersion;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SOFTWARE_VERSION_ID, new UIntType(softwareVersion)));

    return new StructType(values);
  }

  public static BasicInformationClusterStartUpEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long softwareVersion = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SOFTWARE_VERSION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          softwareVersion = castingValue.value(Long.class);
        }
      }
    }
    return new BasicInformationClusterStartUpEvent(
      softwareVersion
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BasicInformationClusterStartUpEvent {\n");
    output.append("\tsoftwareVersion: ");
    output.append(softwareVersion);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BasicInformationClusterShutDownEvent {

  public BasicInformationClusterShutDownEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static BasicInformationClusterShutDownEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new BasicInformationClusterShutDownEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BasicInformationClusterShutDownEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BasicInformationClusterLeaveEvent {
  public Integer fabricIndex;
  private static final long FABRIC_INDEX_ID = 0L;

  public BasicInformationClusterLeaveEvent(
    Integer fabricIndex
  ) {
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static BasicInformationClusterLeaveEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new BasicInformationClusterLeaveEvent(
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BasicInformationClusterLeaveEvent {\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BasicInformationClusterReachableChangedEvent {
  public Boolean reachableNewValue;
  private static final long REACHABLE_NEW_VALUE_ID = 0L;

  public BasicInformationClusterReachableChangedEvent(
    Boolean reachableNewValue
  ) {
    this.reachableNewValue = reachableNewValue;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(REACHABLE_NEW_VALUE_ID, new BooleanType(reachableNewValue)));

    return new StructType(values);
  }

  public static BasicInformationClusterReachableChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Boolean reachableNewValue = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == REACHABLE_NEW_VALUE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          reachableNewValue = castingValue.value(Boolean.class);
        }
      }
    }
    return new BasicInformationClusterReachableChangedEvent(
      reachableNewValue
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BasicInformationClusterReachableChangedEvent {\n");
    output.append("\treachableNewValue: ");
    output.append(reachableNewValue);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class OtaSoftwareUpdateRequestorClusterStateTransitionEvent {
  public Integer previousState;
  public Integer newState;
  public Integer reason;
  public @Nullable Long targetSoftwareVersion;
  private static final long PREVIOUS_STATE_ID = 0L;
  private static final long NEW_STATE_ID = 1L;
  private static final long REASON_ID = 2L;
  private static final long TARGET_SOFTWARE_VERSION_ID = 3L;

  public OtaSoftwareUpdateRequestorClusterStateTransitionEvent(
    Integer previousState,
    Integer newState,
    Integer reason,
    @Nullable Long targetSoftwareVersion
  ) {
    this.previousState = previousState;
    this.newState = newState;
    this.reason = reason;
    this.targetSoftwareVersion = targetSoftwareVersion;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_STATE_ID, new UIntType(previousState)));
    values.add(new StructElement(NEW_STATE_ID, new UIntType(newState)));
    values.add(new StructElement(REASON_ID, new UIntType(reason)));
    values.add(new StructElement(TARGET_SOFTWARE_VERSION_ID, targetSoftwareVersion != null ? new UIntType(targetSoftwareVersion) : new NullType()));

    return new StructType(values);
  }

  public static OtaSoftwareUpdateRequestorClusterStateTransitionEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer previousState = null;
    Integer newState = null;
    Integer reason = null;
    @Nullable Long targetSoftwareVersion = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          previousState = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == NEW_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          newState = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == REASON_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          reason = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == TARGET_SOFTWARE_VERSION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          targetSoftwareVersion = castingValue.value(Long.class);
        }
      }
    }
    return new OtaSoftwareUpdateRequestorClusterStateTransitionEvent(
      previousState,
      newState,
      reason,
      targetSoftwareVersion
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("OtaSoftwareUpdateRequestorClusterStateTransitionEvent {\n");
    output.append("\tpreviousState: ");
    output.append(previousState);
    output.append("\n");
    output.append("\tnewState: ");
    output.append(newState);
    output.append("\n");
    output.append("\treason: ");
    output.append(reason);
    output.append("\n");
    output.append("\ttargetSoftwareVersion: ");
    output.append(targetSoftwareVersion);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class OtaSoftwareUpdateRequestorClusterVersionAppliedEvent {
  public Long softwareVersion;
  public Integer productID;
  private static final long SOFTWARE_VERSION_ID = 0L;
  private static final long PRODUCT_ID_ID = 1L;

  public OtaSoftwareUpdateRequestorClusterVersionAppliedEvent(
    Long softwareVersion,
    Integer productID
  ) {
    this.softwareVersion = softwareVersion;
    this.productID = productID;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SOFTWARE_VERSION_ID, new UIntType(softwareVersion)));
    values.add(new StructElement(PRODUCT_ID_ID, new UIntType(productID)));

    return new StructType(values);
  }

  public static OtaSoftwareUpdateRequestorClusterVersionAppliedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long softwareVersion = null;
    Integer productID = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SOFTWARE_VERSION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          softwareVersion = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == PRODUCT_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          productID = castingValue.value(Integer.class);
        }
      }
    }
    return new OtaSoftwareUpdateRequestorClusterVersionAppliedEvent(
      softwareVersion,
      productID
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("OtaSoftwareUpdateRequestorClusterVersionAppliedEvent {\n");
    output.append("\tsoftwareVersion: ");
    output.append(softwareVersion);
    output.append("\n");
    output.append("\tproductID: ");
    output.append(productID);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class OtaSoftwareUpdateRequestorClusterDownloadErrorEvent {
  public Long softwareVersion;
  public Long bytesDownloaded;
  public @Nullable Integer progressPercent;
  public @Nullable Long platformCode;
  private static final long SOFTWARE_VERSION_ID = 0L;
  private static final long BYTES_DOWNLOADED_ID = 1L;
  private static final long PROGRESS_PERCENT_ID = 2L;
  private static final long PLATFORM_CODE_ID = 3L;

  public OtaSoftwareUpdateRequestorClusterDownloadErrorEvent(
    Long softwareVersion,
    Long bytesDownloaded,
    @Nullable Integer progressPercent,
    @Nullable Long platformCode
  ) {
    this.softwareVersion = softwareVersion;
    this.bytesDownloaded = bytesDownloaded;
    this.progressPercent = progressPercent;
    this.platformCode = platformCode;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SOFTWARE_VERSION_ID, new UIntType(softwareVersion)));
    values.add(new StructElement(BYTES_DOWNLOADED_ID, new UIntType(bytesDownloaded)));
    values.add(new StructElement(PROGRESS_PERCENT_ID, progressPercent != null ? new UIntType(progressPercent) : new NullType()));
    values.add(new StructElement(PLATFORM_CODE_ID, platformCode != null ? new IntType(platformCode) : new NullType()));

    return new StructType(values);
  }

  public static OtaSoftwareUpdateRequestorClusterDownloadErrorEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long softwareVersion = null;
    Long bytesDownloaded = null;
    @Nullable Integer progressPercent = null;
    @Nullable Long platformCode = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SOFTWARE_VERSION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          softwareVersion = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == BYTES_DOWNLOADED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          bytesDownloaded = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == PROGRESS_PERCENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          progressPercent = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == PLATFORM_CODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          platformCode = castingValue.value(Long.class);
        }
      }
    }
    return new OtaSoftwareUpdateRequestorClusterDownloadErrorEvent(
      softwareVersion,
      bytesDownloaded,
      progressPercent,
      platformCode
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("OtaSoftwareUpdateRequestorClusterDownloadErrorEvent {\n");
    output.append("\tsoftwareVersion: ");
    output.append(softwareVersion);
    output.append("\n");
    output.append("\tbytesDownloaded: ");
    output.append(bytesDownloaded);
    output.append("\n");
    output.append("\tprogressPercent: ");
    output.append(progressPercent);
    output.append("\n");
    output.append("\tplatformCode: ");
    output.append(platformCode);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PowerSourceClusterWiredFaultChangeEvent {
  public ArrayList<Integer> current;
  public ArrayList<Integer> previous;
  private static final long CURRENT_ID = 0L;
  private static final long PREVIOUS_ID = 1L;

  public PowerSourceClusterWiredFaultChangeEvent(
    ArrayList<Integer> current,
    ArrayList<Integer> previous
  ) {
    this.current = current;
    this.previous = previous;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_ID, ArrayType.generateArrayType(current, (elementcurrent) -> new UIntType(elementcurrent))));
    values.add(new StructElement(PREVIOUS_ID, ArrayType.generateArrayType(previous, (elementprevious) -> new UIntType(elementprevious))));

    return new StructType(values);
  }

  public static PowerSourceClusterWiredFaultChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<Integer> current = null;
    ArrayList<Integer> previous = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          current = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == PREVIOUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          previous = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new PowerSourceClusterWiredFaultChangeEvent(
      current,
      previous
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PowerSourceClusterWiredFaultChangeEvent {\n");
    output.append("\tcurrent: ");
    output.append(current);
    output.append("\n");
    output.append("\tprevious: ");
    output.append(previous);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PowerSourceClusterBatFaultChangeEvent {
  public ArrayList<Integer> current;
  public ArrayList<Integer> previous;
  private static final long CURRENT_ID = 0L;
  private static final long PREVIOUS_ID = 1L;

  public PowerSourceClusterBatFaultChangeEvent(
    ArrayList<Integer> current,
    ArrayList<Integer> previous
  ) {
    this.current = current;
    this.previous = previous;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_ID, ArrayType.generateArrayType(current, (elementcurrent) -> new UIntType(elementcurrent))));
    values.add(new StructElement(PREVIOUS_ID, ArrayType.generateArrayType(previous, (elementprevious) -> new UIntType(elementprevious))));

    return new StructType(values);
  }

  public static PowerSourceClusterBatFaultChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<Integer> current = null;
    ArrayList<Integer> previous = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          current = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == PREVIOUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          previous = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new PowerSourceClusterBatFaultChangeEvent(
      current,
      previous
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PowerSourceClusterBatFaultChangeEvent {\n");
    output.append("\tcurrent: ");
    output.append(current);
    output.append("\n");
    output.append("\tprevious: ");
    output.append(previous);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PowerSourceClusterBatChargeFaultChangeEvent {
  public ArrayList<Integer> current;
  public ArrayList<Integer> previous;
  private static final long CURRENT_ID = 0L;
  private static final long PREVIOUS_ID = 1L;

  public PowerSourceClusterBatChargeFaultChangeEvent(
    ArrayList<Integer> current,
    ArrayList<Integer> previous
  ) {
    this.current = current;
    this.previous = previous;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_ID, ArrayType.generateArrayType(current, (elementcurrent) -> new UIntType(elementcurrent))));
    values.add(new StructElement(PREVIOUS_ID, ArrayType.generateArrayType(previous, (elementprevious) -> new UIntType(elementprevious))));

    return new StructType(values);
  }

  public static PowerSourceClusterBatChargeFaultChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<Integer> current = null;
    ArrayList<Integer> previous = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          current = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == PREVIOUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          previous = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new PowerSourceClusterBatChargeFaultChangeEvent(
      current,
      previous
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PowerSourceClusterBatChargeFaultChangeEvent {\n");
    output.append("\tcurrent: ");
    output.append(current);
    output.append("\n");
    output.append("\tprevious: ");
    output.append(previous);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class GeneralDiagnosticsClusterHardwareFaultChangeEvent {
  public ArrayList<Integer> current;
  public ArrayList<Integer> previous;
  private static final long CURRENT_ID = 0L;
  private static final long PREVIOUS_ID = 1L;

  public GeneralDiagnosticsClusterHardwareFaultChangeEvent(
    ArrayList<Integer> current,
    ArrayList<Integer> previous
  ) {
    this.current = current;
    this.previous = previous;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_ID, ArrayType.generateArrayType(current, (elementcurrent) -> new UIntType(elementcurrent))));
    values.add(new StructElement(PREVIOUS_ID, ArrayType.generateArrayType(previous, (elementprevious) -> new UIntType(elementprevious))));

    return new StructType(values);
  }

  public static GeneralDiagnosticsClusterHardwareFaultChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<Integer> current = null;
    ArrayList<Integer> previous = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          current = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == PREVIOUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          previous = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new GeneralDiagnosticsClusterHardwareFaultChangeEvent(
      current,
      previous
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("GeneralDiagnosticsClusterHardwareFaultChangeEvent {\n");
    output.append("\tcurrent: ");
    output.append(current);
    output.append("\n");
    output.append("\tprevious: ");
    output.append(previous);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class GeneralDiagnosticsClusterRadioFaultChangeEvent {
  public ArrayList<Integer> current;
  public ArrayList<Integer> previous;
  private static final long CURRENT_ID = 0L;
  private static final long PREVIOUS_ID = 1L;

  public GeneralDiagnosticsClusterRadioFaultChangeEvent(
    ArrayList<Integer> current,
    ArrayList<Integer> previous
  ) {
    this.current = current;
    this.previous = previous;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_ID, ArrayType.generateArrayType(current, (elementcurrent) -> new UIntType(elementcurrent))));
    values.add(new StructElement(PREVIOUS_ID, ArrayType.generateArrayType(previous, (elementprevious) -> new UIntType(elementprevious))));

    return new StructType(values);
  }

  public static GeneralDiagnosticsClusterRadioFaultChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<Integer> current = null;
    ArrayList<Integer> previous = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          current = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == PREVIOUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          previous = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new GeneralDiagnosticsClusterRadioFaultChangeEvent(
      current,
      previous
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("GeneralDiagnosticsClusterRadioFaultChangeEvent {\n");
    output.append("\tcurrent: ");
    output.append(current);
    output.append("\n");
    output.append("\tprevious: ");
    output.append(previous);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class GeneralDiagnosticsClusterNetworkFaultChangeEvent {
  public ArrayList<Integer> current;
  public ArrayList<Integer> previous;
  private static final long CURRENT_ID = 0L;
  private static final long PREVIOUS_ID = 1L;

  public GeneralDiagnosticsClusterNetworkFaultChangeEvent(
    ArrayList<Integer> current,
    ArrayList<Integer> previous
  ) {
    this.current = current;
    this.previous = previous;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_ID, ArrayType.generateArrayType(current, (elementcurrent) -> new UIntType(elementcurrent))));
    values.add(new StructElement(PREVIOUS_ID, ArrayType.generateArrayType(previous, (elementprevious) -> new UIntType(elementprevious))));

    return new StructType(values);
  }

  public static GeneralDiagnosticsClusterNetworkFaultChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<Integer> current = null;
    ArrayList<Integer> previous = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          current = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == PREVIOUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          previous = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new GeneralDiagnosticsClusterNetworkFaultChangeEvent(
      current,
      previous
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("GeneralDiagnosticsClusterNetworkFaultChangeEvent {\n");
    output.append("\tcurrent: ");
    output.append(current);
    output.append("\n");
    output.append("\tprevious: ");
    output.append(previous);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class GeneralDiagnosticsClusterBootReasonEvent {
  public Integer bootReason;
  private static final long BOOT_REASON_ID = 0L;

  public GeneralDiagnosticsClusterBootReasonEvent(
    Integer bootReason
  ) {
    this.bootReason = bootReason;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(BOOT_REASON_ID, new UIntType(bootReason)));

    return new StructType(values);
  }

  public static GeneralDiagnosticsClusterBootReasonEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer bootReason = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == BOOT_REASON_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          bootReason = castingValue.value(Integer.class);
        }
      }
    }
    return new GeneralDiagnosticsClusterBootReasonEvent(
      bootReason
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("GeneralDiagnosticsClusterBootReasonEvent {\n");
    output.append("\tbootReason: ");
    output.append(bootReason);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SoftwareDiagnosticsClusterSoftwareFaultEvent {
  public Long id;
  public Optional<String> name;
  public Optional<byte[]> faultRecording;
  private static final long ID_ID = 0L;
  private static final long NAME_ID = 1L;
  private static final long FAULT_RECORDING_ID = 2L;

  public SoftwareDiagnosticsClusterSoftwareFaultEvent(
    Long id,
    Optional<String> name,
    Optional<byte[]> faultRecording
  ) {
    this.id = id;
    this.name = name;
    this.faultRecording = faultRecording;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ID_ID, new UIntType(id)));
    values.add(new StructElement(NAME_ID, name.<BaseTLVType>map((nonOptionalname) -> new StringType(nonOptionalname)).orElse(new EmptyType())));
    values.add(new StructElement(FAULT_RECORDING_ID, faultRecording.<BaseTLVType>map((nonOptionalfaultRecording) -> new ByteArrayType(nonOptionalfaultRecording)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static SoftwareDiagnosticsClusterSoftwareFaultEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long id = null;
    Optional<String> name = Optional.empty();
    Optional<byte[]> faultRecording = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          id = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == NAME_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.String) {
          StringType castingValue = element.value(StringType.class);
          name = Optional.of(castingValue.value(String.class));
        }
      } else if (element.contextTagNum() == FAULT_RECORDING_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          faultRecording = Optional.of(castingValue.value(byte[].class));
        }
      }
    }
    return new SoftwareDiagnosticsClusterSoftwareFaultEvent(
      id,
      name,
      faultRecording
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SoftwareDiagnosticsClusterSoftwareFaultEvent {\n");
    output.append("\tid: ");
    output.append(id);
    output.append("\n");
    output.append("\tname: ");
    output.append(name);
    output.append("\n");
    output.append("\tfaultRecording: ");
    output.append(faultRecording.isPresent() ? Arrays.toString(faultRecording.get()) : "");
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThreadNetworkDiagnosticsClusterConnectionStatusEvent {
  public Integer connectionStatus;
  private static final long CONNECTION_STATUS_ID = 0L;

  public ThreadNetworkDiagnosticsClusterConnectionStatusEvent(
    Integer connectionStatus
  ) {
    this.connectionStatus = connectionStatus;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CONNECTION_STATUS_ID, new UIntType(connectionStatus)));

    return new StructType(values);
  }

  public static ThreadNetworkDiagnosticsClusterConnectionStatusEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer connectionStatus = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CONNECTION_STATUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          connectionStatus = castingValue.value(Integer.class);
        }
      }
    }
    return new ThreadNetworkDiagnosticsClusterConnectionStatusEvent(
      connectionStatus
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThreadNetworkDiagnosticsClusterConnectionStatusEvent {\n");
    output.append("\tconnectionStatus: ");
    output.append(connectionStatus);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThreadNetworkDiagnosticsClusterNetworkFaultChangeEvent {
  public ArrayList<Integer> current;
  public ArrayList<Integer> previous;
  private static final long CURRENT_ID = 0L;
  private static final long PREVIOUS_ID = 1L;

  public ThreadNetworkDiagnosticsClusterNetworkFaultChangeEvent(
    ArrayList<Integer> current,
    ArrayList<Integer> previous
  ) {
    this.current = current;
    this.previous = previous;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_ID, ArrayType.generateArrayType(current, (elementcurrent) -> new UIntType(elementcurrent))));
    values.add(new StructElement(PREVIOUS_ID, ArrayType.generateArrayType(previous, (elementprevious) -> new UIntType(elementprevious))));

    return new StructType(values);
  }

  public static ThreadNetworkDiagnosticsClusterNetworkFaultChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<Integer> current = null;
    ArrayList<Integer> previous = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          current = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == PREVIOUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          previous = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new ThreadNetworkDiagnosticsClusterNetworkFaultChangeEvent(
      current,
      previous
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThreadNetworkDiagnosticsClusterNetworkFaultChangeEvent {\n");
    output.append("\tcurrent: ");
    output.append(current);
    output.append("\n");
    output.append("\tprevious: ");
    output.append(previous);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class WiFiNetworkDiagnosticsClusterDisconnectionEvent {
  public Integer reasonCode;
  private static final long REASON_CODE_ID = 0L;

  public WiFiNetworkDiagnosticsClusterDisconnectionEvent(
    Integer reasonCode
  ) {
    this.reasonCode = reasonCode;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(REASON_CODE_ID, new UIntType(reasonCode)));

    return new StructType(values);
  }

  public static WiFiNetworkDiagnosticsClusterDisconnectionEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer reasonCode = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == REASON_CODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          reasonCode = castingValue.value(Integer.class);
        }
      }
    }
    return new WiFiNetworkDiagnosticsClusterDisconnectionEvent(
      reasonCode
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("WiFiNetworkDiagnosticsClusterDisconnectionEvent {\n");
    output.append("\treasonCode: ");
    output.append(reasonCode);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class WiFiNetworkDiagnosticsClusterAssociationFailureEvent {
  public Integer associationFailureCause;
  public Integer status;
  private static final long ASSOCIATION_FAILURE_CAUSE_ID = 0L;
  private static final long STATUS_ID = 1L;

  public WiFiNetworkDiagnosticsClusterAssociationFailureEvent(
    Integer associationFailureCause,
    Integer status
  ) {
    this.associationFailureCause = associationFailureCause;
    this.status = status;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ASSOCIATION_FAILURE_CAUSE_ID, new UIntType(associationFailureCause)));
    values.add(new StructElement(STATUS_ID, new UIntType(status)));

    return new StructType(values);
  }

  public static WiFiNetworkDiagnosticsClusterAssociationFailureEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer associationFailureCause = null;
    Integer status = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ASSOCIATION_FAILURE_CAUSE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          associationFailureCause = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == STATUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          status = castingValue.value(Integer.class);
        }
      }
    }
    return new WiFiNetworkDiagnosticsClusterAssociationFailureEvent(
      associationFailureCause,
      status
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("WiFiNetworkDiagnosticsClusterAssociationFailureEvent {\n");
    output.append("\tassociationFailureCause: ");
    output.append(associationFailureCause);
    output.append("\n");
    output.append("\tstatus: ");
    output.append(status);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class WiFiNetworkDiagnosticsClusterConnectionStatusEvent {
  public Integer connectionStatus;
  private static final long CONNECTION_STATUS_ID = 0L;

  public WiFiNetworkDiagnosticsClusterConnectionStatusEvent(
    Integer connectionStatus
  ) {
    this.connectionStatus = connectionStatus;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CONNECTION_STATUS_ID, new UIntType(connectionStatus)));

    return new StructType(values);
  }

  public static WiFiNetworkDiagnosticsClusterConnectionStatusEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer connectionStatus = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CONNECTION_STATUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          connectionStatus = castingValue.value(Integer.class);
        }
      }
    }
    return new WiFiNetworkDiagnosticsClusterConnectionStatusEvent(
      connectionStatus
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("WiFiNetworkDiagnosticsClusterConnectionStatusEvent {\n");
    output.append("\tconnectionStatus: ");
    output.append(connectionStatus);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class TimeSynchronizationClusterDSTTableEmptyEvent {

  public TimeSynchronizationClusterDSTTableEmptyEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static TimeSynchronizationClusterDSTTableEmptyEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new TimeSynchronizationClusterDSTTableEmptyEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("TimeSynchronizationClusterDSTTableEmptyEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class TimeSynchronizationClusterDSTStatusEvent {
  public Boolean DSTOffsetActive;
  private static final long DST_OFFSET_ACTIVE_ID = 0L;

  public TimeSynchronizationClusterDSTStatusEvent(
    Boolean DSTOffsetActive
  ) {
    this.DSTOffsetActive = DSTOffsetActive;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(DST_OFFSET_ACTIVE_ID, new BooleanType(DSTOffsetActive)));

    return new StructType(values);
  }

  public static TimeSynchronizationClusterDSTStatusEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Boolean DSTOffsetActive = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == DST_OFFSET_ACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          DSTOffsetActive = castingValue.value(Boolean.class);
        }
      }
    }
    return new TimeSynchronizationClusterDSTStatusEvent(
      DSTOffsetActive
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("TimeSynchronizationClusterDSTStatusEvent {\n");
    output.append("\tDSTOffsetActive: ");
    output.append(DSTOffsetActive);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class TimeSynchronizationClusterTimeZoneStatusEvent {
  public Long offset;
  public Optional<String> name;
  private static final long OFFSET_ID = 0L;
  private static final long NAME_ID = 1L;

  public TimeSynchronizationClusterTimeZoneStatusEvent(
    Long offset,
    Optional<String> name
  ) {
    this.offset = offset;
    this.name = name;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(OFFSET_ID, new IntType(offset)));
    values.add(new StructElement(NAME_ID, name.<BaseTLVType>map((nonOptionalname) -> new StringType(nonOptionalname)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static TimeSynchronizationClusterTimeZoneStatusEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long offset = null;
    Optional<String> name = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == OFFSET_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          offset = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == NAME_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.String) {
          StringType castingValue = element.value(StringType.class);
          name = Optional.of(castingValue.value(String.class));
        }
      }
    }
    return new TimeSynchronizationClusterTimeZoneStatusEvent(
      offset,
      name
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("TimeSynchronizationClusterTimeZoneStatusEvent {\n");
    output.append("\toffset: ");
    output.append(offset);
    output.append("\n");
    output.append("\tname: ");
    output.append(name);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class TimeSynchronizationClusterTimeFailureEvent {

  public TimeSynchronizationClusterTimeFailureEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static TimeSynchronizationClusterTimeFailureEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new TimeSynchronizationClusterTimeFailureEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("TimeSynchronizationClusterTimeFailureEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class TimeSynchronizationClusterMissingTrustedTimeSourceEvent {

  public TimeSynchronizationClusterMissingTrustedTimeSourceEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static TimeSynchronizationClusterMissingTrustedTimeSourceEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new TimeSynchronizationClusterMissingTrustedTimeSourceEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("TimeSynchronizationClusterMissingTrustedTimeSourceEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BridgedDeviceBasicInformationClusterStartUpEvent {
  public Long softwareVersion;
  private static final long SOFTWARE_VERSION_ID = 0L;

  public BridgedDeviceBasicInformationClusterStartUpEvent(
    Long softwareVersion
  ) {
    this.softwareVersion = softwareVersion;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SOFTWARE_VERSION_ID, new UIntType(softwareVersion)));

    return new StructType(values);
  }

  public static BridgedDeviceBasicInformationClusterStartUpEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long softwareVersion = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SOFTWARE_VERSION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          softwareVersion = castingValue.value(Long.class);
        }
      }
    }
    return new BridgedDeviceBasicInformationClusterStartUpEvent(
      softwareVersion
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BridgedDeviceBasicInformationClusterStartUpEvent {\n");
    output.append("\tsoftwareVersion: ");
    output.append(softwareVersion);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BridgedDeviceBasicInformationClusterShutDownEvent {

  public BridgedDeviceBasicInformationClusterShutDownEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static BridgedDeviceBasicInformationClusterShutDownEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new BridgedDeviceBasicInformationClusterShutDownEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BridgedDeviceBasicInformationClusterShutDownEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BridgedDeviceBasicInformationClusterLeaveEvent {

  public BridgedDeviceBasicInformationClusterLeaveEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static BridgedDeviceBasicInformationClusterLeaveEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new BridgedDeviceBasicInformationClusterLeaveEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BridgedDeviceBasicInformationClusterLeaveEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BridgedDeviceBasicInformationClusterReachableChangedEvent {
  public Boolean reachableNewValue;
  private static final long REACHABLE_NEW_VALUE_ID = 0L;

  public BridgedDeviceBasicInformationClusterReachableChangedEvent(
    Boolean reachableNewValue
  ) {
    this.reachableNewValue = reachableNewValue;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(REACHABLE_NEW_VALUE_ID, new BooleanType(reachableNewValue)));

    return new StructType(values);
  }

  public static BridgedDeviceBasicInformationClusterReachableChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Boolean reachableNewValue = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == REACHABLE_NEW_VALUE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          reachableNewValue = castingValue.value(Boolean.class);
        }
      }
    }
    return new BridgedDeviceBasicInformationClusterReachableChangedEvent(
      reachableNewValue
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BridgedDeviceBasicInformationClusterReachableChangedEvent {\n");
    output.append("\treachableNewValue: ");
    output.append(reachableNewValue);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BridgedDeviceBasicInformationClusterActiveChangedEvent {
  public Long promisedActiveDuration;
  private static final long PROMISED_ACTIVE_DURATION_ID = 0L;

  public BridgedDeviceBasicInformationClusterActiveChangedEvent(
    Long promisedActiveDuration
  ) {
    this.promisedActiveDuration = promisedActiveDuration;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PROMISED_ACTIVE_DURATION_ID, new UIntType(promisedActiveDuration)));

    return new StructType(values);
  }

  public static BridgedDeviceBasicInformationClusterActiveChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long promisedActiveDuration = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PROMISED_ACTIVE_DURATION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          promisedActiveDuration = castingValue.value(Long.class);
        }
      }
    }
    return new BridgedDeviceBasicInformationClusterActiveChangedEvent(
      promisedActiveDuration
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BridgedDeviceBasicInformationClusterActiveChangedEvent {\n");
    output.append("\tpromisedActiveDuration: ");
    output.append(promisedActiveDuration);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SwitchClusterSwitchLatchedEvent {
  public Integer newPosition;
  private static final long NEW_POSITION_ID = 0L;

  public SwitchClusterSwitchLatchedEvent(
    Integer newPosition
  ) {
    this.newPosition = newPosition;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(NEW_POSITION_ID, new UIntType(newPosition)));

    return new StructType(values);
  }

  public static SwitchClusterSwitchLatchedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer newPosition = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == NEW_POSITION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          newPosition = castingValue.value(Integer.class);
        }
      }
    }
    return new SwitchClusterSwitchLatchedEvent(
      newPosition
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SwitchClusterSwitchLatchedEvent {\n");
    output.append("\tnewPosition: ");
    output.append(newPosition);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SwitchClusterInitialPressEvent {
  public Integer newPosition;
  private static final long NEW_POSITION_ID = 0L;

  public SwitchClusterInitialPressEvent(
    Integer newPosition
  ) {
    this.newPosition = newPosition;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(NEW_POSITION_ID, new UIntType(newPosition)));

    return new StructType(values);
  }

  public static SwitchClusterInitialPressEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer newPosition = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == NEW_POSITION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          newPosition = castingValue.value(Integer.class);
        }
      }
    }
    return new SwitchClusterInitialPressEvent(
      newPosition
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SwitchClusterInitialPressEvent {\n");
    output.append("\tnewPosition: ");
    output.append(newPosition);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SwitchClusterLongPressEvent {
  public Integer newPosition;
  private static final long NEW_POSITION_ID = 0L;

  public SwitchClusterLongPressEvent(
    Integer newPosition
  ) {
    this.newPosition = newPosition;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(NEW_POSITION_ID, new UIntType(newPosition)));

    return new StructType(values);
  }

  public static SwitchClusterLongPressEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer newPosition = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == NEW_POSITION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          newPosition = castingValue.value(Integer.class);
        }
      }
    }
    return new SwitchClusterLongPressEvent(
      newPosition
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SwitchClusterLongPressEvent {\n");
    output.append("\tnewPosition: ");
    output.append(newPosition);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SwitchClusterShortReleaseEvent {
  public Integer previousPosition;
  private static final long PREVIOUS_POSITION_ID = 0L;

  public SwitchClusterShortReleaseEvent(
    Integer previousPosition
  ) {
    this.previousPosition = previousPosition;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_POSITION_ID, new UIntType(previousPosition)));

    return new StructType(values);
  }

  public static SwitchClusterShortReleaseEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer previousPosition = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_POSITION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          previousPosition = castingValue.value(Integer.class);
        }
      }
    }
    return new SwitchClusterShortReleaseEvent(
      previousPosition
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SwitchClusterShortReleaseEvent {\n");
    output.append("\tpreviousPosition: ");
    output.append(previousPosition);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SwitchClusterLongReleaseEvent {
  public Integer previousPosition;
  private static final long PREVIOUS_POSITION_ID = 0L;

  public SwitchClusterLongReleaseEvent(
    Integer previousPosition
  ) {
    this.previousPosition = previousPosition;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_POSITION_ID, new UIntType(previousPosition)));

    return new StructType(values);
  }

  public static SwitchClusterLongReleaseEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer previousPosition = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_POSITION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          previousPosition = castingValue.value(Integer.class);
        }
      }
    }
    return new SwitchClusterLongReleaseEvent(
      previousPosition
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SwitchClusterLongReleaseEvent {\n");
    output.append("\tpreviousPosition: ");
    output.append(previousPosition);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SwitchClusterMultiPressOngoingEvent {
  public Integer newPosition;
  public Integer currentNumberOfPressesCounted;
  private static final long NEW_POSITION_ID = 0L;
  private static final long CURRENT_NUMBER_OF_PRESSES_COUNTED_ID = 1L;

  public SwitchClusterMultiPressOngoingEvent(
    Integer newPosition,
    Integer currentNumberOfPressesCounted
  ) {
    this.newPosition = newPosition;
    this.currentNumberOfPressesCounted = currentNumberOfPressesCounted;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(NEW_POSITION_ID, new UIntType(newPosition)));
    values.add(new StructElement(CURRENT_NUMBER_OF_PRESSES_COUNTED_ID, new UIntType(currentNumberOfPressesCounted)));

    return new StructType(values);
  }

  public static SwitchClusterMultiPressOngoingEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer newPosition = null;
    Integer currentNumberOfPressesCounted = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == NEW_POSITION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          newPosition = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == CURRENT_NUMBER_OF_PRESSES_COUNTED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          currentNumberOfPressesCounted = castingValue.value(Integer.class);
        }
      }
    }
    return new SwitchClusterMultiPressOngoingEvent(
      newPosition,
      currentNumberOfPressesCounted
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SwitchClusterMultiPressOngoingEvent {\n");
    output.append("\tnewPosition: ");
    output.append(newPosition);
    output.append("\n");
    output.append("\tcurrentNumberOfPressesCounted: ");
    output.append(currentNumberOfPressesCounted);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SwitchClusterMultiPressCompleteEvent {
  public Integer previousPosition;
  public Integer totalNumberOfPressesCounted;
  private static final long PREVIOUS_POSITION_ID = 0L;
  private static final long TOTAL_NUMBER_OF_PRESSES_COUNTED_ID = 1L;

  public SwitchClusterMultiPressCompleteEvent(
    Integer previousPosition,
    Integer totalNumberOfPressesCounted
  ) {
    this.previousPosition = previousPosition;
    this.totalNumberOfPressesCounted = totalNumberOfPressesCounted;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_POSITION_ID, new UIntType(previousPosition)));
    values.add(new StructElement(TOTAL_NUMBER_OF_PRESSES_COUNTED_ID, new UIntType(totalNumberOfPressesCounted)));

    return new StructType(values);
  }

  public static SwitchClusterMultiPressCompleteEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer previousPosition = null;
    Integer totalNumberOfPressesCounted = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_POSITION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          previousPosition = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == TOTAL_NUMBER_OF_PRESSES_COUNTED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          totalNumberOfPressesCounted = castingValue.value(Integer.class);
        }
      }
    }
    return new SwitchClusterMultiPressCompleteEvent(
      previousPosition,
      totalNumberOfPressesCounted
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SwitchClusterMultiPressCompleteEvent {\n");
    output.append("\tpreviousPosition: ");
    output.append(previousPosition);
    output.append("\n");
    output.append("\ttotalNumberOfPressesCounted: ");
    output.append(totalNumberOfPressesCounted);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BooleanStateClusterStateChangeEvent {
  public Boolean stateValue;
  private static final long STATE_VALUE_ID = 0L;

  public BooleanStateClusterStateChangeEvent(
    Boolean stateValue
  ) {
    this.stateValue = stateValue;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(STATE_VALUE_ID, new BooleanType(stateValue)));

    return new StructType(values);
  }

  public static BooleanStateClusterStateChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Boolean stateValue = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == STATE_VALUE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          stateValue = castingValue.value(Boolean.class);
        }
      }
    }
    return new BooleanStateClusterStateChangeEvent(
      stateValue
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BooleanStateClusterStateChangeEvent {\n");
    output.append("\tstateValue: ");
    output.append(stateValue);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class OvenCavityOperationalStateClusterOperationalErrorEvent {
  public ChipStructs.OvenCavityOperationalStateClusterErrorStateStruct errorState;
  private static final long ERROR_STATE_ID = 0L;

  public OvenCavityOperationalStateClusterOperationalErrorEvent(
    ChipStructs.OvenCavityOperationalStateClusterErrorStateStruct errorState
  ) {
    this.errorState = errorState;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ERROR_STATE_ID, errorState.encodeTlv()));

    return new StructType(values);
  }

  public static OvenCavityOperationalStateClusterOperationalErrorEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ChipStructs.OvenCavityOperationalStateClusterErrorStateStruct errorState = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ERROR_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          errorState = ChipStructs.OvenCavityOperationalStateClusterErrorStateStruct.decodeTlv(castingValue);
        }
      }
    }
    return new OvenCavityOperationalStateClusterOperationalErrorEvent(
      errorState
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("OvenCavityOperationalStateClusterOperationalErrorEvent {\n");
    output.append("\terrorState: ");
    output.append(errorState);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class OvenCavityOperationalStateClusterOperationCompletionEvent {
  public Integer completionErrorCode;
  public @Nullable Optional<Long> totalOperationalTime;
  public @Nullable Optional<Long> pausedTime;
  private static final long COMPLETION_ERROR_CODE_ID = 0L;
  private static final long TOTAL_OPERATIONAL_TIME_ID = 1L;
  private static final long PAUSED_TIME_ID = 2L;

  public OvenCavityOperationalStateClusterOperationCompletionEvent(
    Integer completionErrorCode,
    @Nullable Optional<Long> totalOperationalTime,
    @Nullable Optional<Long> pausedTime
  ) {
    this.completionErrorCode = completionErrorCode;
    this.totalOperationalTime = totalOperationalTime;
    this.pausedTime = pausedTime;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(COMPLETION_ERROR_CODE_ID, new UIntType(completionErrorCode)));
    values.add(new StructElement(TOTAL_OPERATIONAL_TIME_ID, totalOperationalTime != null ? totalOperationalTime.<BaseTLVType>map((nonOptionaltotalOperationalTime) -> new UIntType(nonOptionaltotalOperationalTime)).orElse(new EmptyType()) : new NullType()));
    values.add(new StructElement(PAUSED_TIME_ID, pausedTime != null ? pausedTime.<BaseTLVType>map((nonOptionalpausedTime) -> new UIntType(nonOptionalpausedTime)).orElse(new EmptyType()) : new NullType()));

    return new StructType(values);
  }

  public static OvenCavityOperationalStateClusterOperationCompletionEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer completionErrorCode = null;
    @Nullable Optional<Long> totalOperationalTime = null;
    @Nullable Optional<Long> pausedTime = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == COMPLETION_ERROR_CODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          completionErrorCode = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == TOTAL_OPERATIONAL_TIME_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          totalOperationalTime = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == PAUSED_TIME_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          pausedTime = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new OvenCavityOperationalStateClusterOperationCompletionEvent(
      completionErrorCode,
      totalOperationalTime,
      pausedTime
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("OvenCavityOperationalStateClusterOperationCompletionEvent {\n");
    output.append("\tcompletionErrorCode: ");
    output.append(completionErrorCode);
    output.append("\n");
    output.append("\ttotalOperationalTime: ");
    output.append(totalOperationalTime);
    output.append("\n");
    output.append("\tpausedTime: ");
    output.append(pausedTime);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class RefrigeratorAlarmClusterNotifyEvent {
  public Long active;
  public Long inactive;
  public Long state;
  public Long mask;
  private static final long ACTIVE_ID = 0L;
  private static final long INACTIVE_ID = 1L;
  private static final long STATE_ID = 2L;
  private static final long MASK_ID = 3L;

  public RefrigeratorAlarmClusterNotifyEvent(
    Long active,
    Long inactive,
    Long state,
    Long mask
  ) {
    this.active = active;
    this.inactive = inactive;
    this.state = state;
    this.mask = mask;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ACTIVE_ID, new UIntType(active)));
    values.add(new StructElement(INACTIVE_ID, new UIntType(inactive)));
    values.add(new StructElement(STATE_ID, new UIntType(state)));
    values.add(new StructElement(MASK_ID, new UIntType(mask)));

    return new StructType(values);
  }

  public static RefrigeratorAlarmClusterNotifyEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long active = null;
    Long inactive = null;
    Long state = null;
    Long mask = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          active = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == INACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          inactive = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          state = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == MASK_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          mask = castingValue.value(Long.class);
        }
      }
    }
    return new RefrigeratorAlarmClusterNotifyEvent(
      active,
      inactive,
      state,
      mask
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("RefrigeratorAlarmClusterNotifyEvent {\n");
    output.append("\tactive: ");
    output.append(active);
    output.append("\n");
    output.append("\tinactive: ");
    output.append(inactive);
    output.append("\n");
    output.append("\tstate: ");
    output.append(state);
    output.append("\n");
    output.append("\tmask: ");
    output.append(mask);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterSmokeAlarmEvent {
  public Integer alarmSeverityLevel;
  private static final long ALARM_SEVERITY_LEVEL_ID = 0L;

  public SmokeCoAlarmClusterSmokeAlarmEvent(
    Integer alarmSeverityLevel
  ) {
    this.alarmSeverityLevel = alarmSeverityLevel;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ALARM_SEVERITY_LEVEL_ID, new UIntType(alarmSeverityLevel)));

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterSmokeAlarmEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer alarmSeverityLevel = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ALARM_SEVERITY_LEVEL_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          alarmSeverityLevel = castingValue.value(Integer.class);
        }
      }
    }
    return new SmokeCoAlarmClusterSmokeAlarmEvent(
      alarmSeverityLevel
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterSmokeAlarmEvent {\n");
    output.append("\talarmSeverityLevel: ");
    output.append(alarmSeverityLevel);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterCOAlarmEvent {
  public Integer alarmSeverityLevel;
  private static final long ALARM_SEVERITY_LEVEL_ID = 0L;

  public SmokeCoAlarmClusterCOAlarmEvent(
    Integer alarmSeverityLevel
  ) {
    this.alarmSeverityLevel = alarmSeverityLevel;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ALARM_SEVERITY_LEVEL_ID, new UIntType(alarmSeverityLevel)));

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterCOAlarmEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer alarmSeverityLevel = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ALARM_SEVERITY_LEVEL_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          alarmSeverityLevel = castingValue.value(Integer.class);
        }
      }
    }
    return new SmokeCoAlarmClusterCOAlarmEvent(
      alarmSeverityLevel
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterCOAlarmEvent {\n");
    output.append("\talarmSeverityLevel: ");
    output.append(alarmSeverityLevel);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterLowBatteryEvent {
  public Integer alarmSeverityLevel;
  private static final long ALARM_SEVERITY_LEVEL_ID = 0L;

  public SmokeCoAlarmClusterLowBatteryEvent(
    Integer alarmSeverityLevel
  ) {
    this.alarmSeverityLevel = alarmSeverityLevel;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ALARM_SEVERITY_LEVEL_ID, new UIntType(alarmSeverityLevel)));

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterLowBatteryEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer alarmSeverityLevel = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ALARM_SEVERITY_LEVEL_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          alarmSeverityLevel = castingValue.value(Integer.class);
        }
      }
    }
    return new SmokeCoAlarmClusterLowBatteryEvent(
      alarmSeverityLevel
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterLowBatteryEvent {\n");
    output.append("\talarmSeverityLevel: ");
    output.append(alarmSeverityLevel);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterHardwareFaultEvent {

  public SmokeCoAlarmClusterHardwareFaultEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterHardwareFaultEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new SmokeCoAlarmClusterHardwareFaultEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterHardwareFaultEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterEndOfServiceEvent {

  public SmokeCoAlarmClusterEndOfServiceEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterEndOfServiceEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new SmokeCoAlarmClusterEndOfServiceEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterEndOfServiceEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterSelfTestCompleteEvent {

  public SmokeCoAlarmClusterSelfTestCompleteEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterSelfTestCompleteEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new SmokeCoAlarmClusterSelfTestCompleteEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterSelfTestCompleteEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterAlarmMutedEvent {

  public SmokeCoAlarmClusterAlarmMutedEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterAlarmMutedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new SmokeCoAlarmClusterAlarmMutedEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterAlarmMutedEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterMuteEndedEvent {

  public SmokeCoAlarmClusterMuteEndedEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterMuteEndedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new SmokeCoAlarmClusterMuteEndedEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterMuteEndedEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterInterconnectSmokeAlarmEvent {
  public Integer alarmSeverityLevel;
  private static final long ALARM_SEVERITY_LEVEL_ID = 0L;

  public SmokeCoAlarmClusterInterconnectSmokeAlarmEvent(
    Integer alarmSeverityLevel
  ) {
    this.alarmSeverityLevel = alarmSeverityLevel;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ALARM_SEVERITY_LEVEL_ID, new UIntType(alarmSeverityLevel)));

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterInterconnectSmokeAlarmEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer alarmSeverityLevel = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ALARM_SEVERITY_LEVEL_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          alarmSeverityLevel = castingValue.value(Integer.class);
        }
      }
    }
    return new SmokeCoAlarmClusterInterconnectSmokeAlarmEvent(
      alarmSeverityLevel
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterInterconnectSmokeAlarmEvent {\n");
    output.append("\talarmSeverityLevel: ");
    output.append(alarmSeverityLevel);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterInterconnectCOAlarmEvent {
  public Integer alarmSeverityLevel;
  private static final long ALARM_SEVERITY_LEVEL_ID = 0L;

  public SmokeCoAlarmClusterInterconnectCOAlarmEvent(
    Integer alarmSeverityLevel
  ) {
    this.alarmSeverityLevel = alarmSeverityLevel;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ALARM_SEVERITY_LEVEL_ID, new UIntType(alarmSeverityLevel)));

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterInterconnectCOAlarmEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer alarmSeverityLevel = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ALARM_SEVERITY_LEVEL_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          alarmSeverityLevel = castingValue.value(Integer.class);
        }
      }
    }
    return new SmokeCoAlarmClusterInterconnectCOAlarmEvent(
      alarmSeverityLevel
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterInterconnectCOAlarmEvent {\n");
    output.append("\talarmSeverityLevel: ");
    output.append(alarmSeverityLevel);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SmokeCoAlarmClusterAllClearEvent {

  public SmokeCoAlarmClusterAllClearEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static SmokeCoAlarmClusterAllClearEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new SmokeCoAlarmClusterAllClearEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SmokeCoAlarmClusterAllClearEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DishwasherAlarmClusterNotifyEvent {
  public Long active;
  public Long inactive;
  public Long state;
  public Long mask;
  private static final long ACTIVE_ID = 0L;
  private static final long INACTIVE_ID = 1L;
  private static final long STATE_ID = 2L;
  private static final long MASK_ID = 3L;

  public DishwasherAlarmClusterNotifyEvent(
    Long active,
    Long inactive,
    Long state,
    Long mask
  ) {
    this.active = active;
    this.inactive = inactive;
    this.state = state;
    this.mask = mask;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ACTIVE_ID, new UIntType(active)));
    values.add(new StructElement(INACTIVE_ID, new UIntType(inactive)));
    values.add(new StructElement(STATE_ID, new UIntType(state)));
    values.add(new StructElement(MASK_ID, new UIntType(mask)));

    return new StructType(values);
  }

  public static DishwasherAlarmClusterNotifyEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long active = null;
    Long inactive = null;
    Long state = null;
    Long mask = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          active = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == INACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          inactive = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          state = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == MASK_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          mask = castingValue.value(Long.class);
        }
      }
    }
    return new DishwasherAlarmClusterNotifyEvent(
      active,
      inactive,
      state,
      mask
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DishwasherAlarmClusterNotifyEvent {\n");
    output.append("\tactive: ");
    output.append(active);
    output.append("\n");
    output.append("\tinactive: ");
    output.append(inactive);
    output.append("\n");
    output.append("\tstate: ");
    output.append(state);
    output.append("\n");
    output.append("\tmask: ");
    output.append(mask);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class OperationalStateClusterOperationalErrorEvent {
  public ChipStructs.OperationalStateClusterErrorStateStruct errorState;
  private static final long ERROR_STATE_ID = 0L;

  public OperationalStateClusterOperationalErrorEvent(
    ChipStructs.OperationalStateClusterErrorStateStruct errorState
  ) {
    this.errorState = errorState;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ERROR_STATE_ID, errorState.encodeTlv()));

    return new StructType(values);
  }

  public static OperationalStateClusterOperationalErrorEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ChipStructs.OperationalStateClusterErrorStateStruct errorState = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ERROR_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          errorState = ChipStructs.OperationalStateClusterErrorStateStruct.decodeTlv(castingValue);
        }
      }
    }
    return new OperationalStateClusterOperationalErrorEvent(
      errorState
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("OperationalStateClusterOperationalErrorEvent {\n");
    output.append("\terrorState: ");
    output.append(errorState);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class OperationalStateClusterOperationCompletionEvent {
  public Integer completionErrorCode;
  public @Nullable Optional<Long> totalOperationalTime;
  public @Nullable Optional<Long> pausedTime;
  private static final long COMPLETION_ERROR_CODE_ID = 0L;
  private static final long TOTAL_OPERATIONAL_TIME_ID = 1L;
  private static final long PAUSED_TIME_ID = 2L;

  public OperationalStateClusterOperationCompletionEvent(
    Integer completionErrorCode,
    @Nullable Optional<Long> totalOperationalTime,
    @Nullable Optional<Long> pausedTime
  ) {
    this.completionErrorCode = completionErrorCode;
    this.totalOperationalTime = totalOperationalTime;
    this.pausedTime = pausedTime;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(COMPLETION_ERROR_CODE_ID, new UIntType(completionErrorCode)));
    values.add(new StructElement(TOTAL_OPERATIONAL_TIME_ID, totalOperationalTime != null ? totalOperationalTime.<BaseTLVType>map((nonOptionaltotalOperationalTime) -> new UIntType(nonOptionaltotalOperationalTime)).orElse(new EmptyType()) : new NullType()));
    values.add(new StructElement(PAUSED_TIME_ID, pausedTime != null ? pausedTime.<BaseTLVType>map((nonOptionalpausedTime) -> new UIntType(nonOptionalpausedTime)).orElse(new EmptyType()) : new NullType()));

    return new StructType(values);
  }

  public static OperationalStateClusterOperationCompletionEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer completionErrorCode = null;
    @Nullable Optional<Long> totalOperationalTime = null;
    @Nullable Optional<Long> pausedTime = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == COMPLETION_ERROR_CODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          completionErrorCode = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == TOTAL_OPERATIONAL_TIME_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          totalOperationalTime = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == PAUSED_TIME_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          pausedTime = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new OperationalStateClusterOperationCompletionEvent(
      completionErrorCode,
      totalOperationalTime,
      pausedTime
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("OperationalStateClusterOperationCompletionEvent {\n");
    output.append("\tcompletionErrorCode: ");
    output.append(completionErrorCode);
    output.append("\n");
    output.append("\ttotalOperationalTime: ");
    output.append(totalOperationalTime);
    output.append("\n");
    output.append("\tpausedTime: ");
    output.append(pausedTime);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class RvcOperationalStateClusterOperationalErrorEvent {
  public ChipStructs.RvcOperationalStateClusterErrorStateStruct errorState;
  private static final long ERROR_STATE_ID = 0L;

  public RvcOperationalStateClusterOperationalErrorEvent(
    ChipStructs.RvcOperationalStateClusterErrorStateStruct errorState
  ) {
    this.errorState = errorState;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ERROR_STATE_ID, errorState.encodeTlv()));

    return new StructType(values);
  }

  public static RvcOperationalStateClusterOperationalErrorEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ChipStructs.RvcOperationalStateClusterErrorStateStruct errorState = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ERROR_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          errorState = ChipStructs.RvcOperationalStateClusterErrorStateStruct.decodeTlv(castingValue);
        }
      }
    }
    return new RvcOperationalStateClusterOperationalErrorEvent(
      errorState
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("RvcOperationalStateClusterOperationalErrorEvent {\n");
    output.append("\terrorState: ");
    output.append(errorState);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class RvcOperationalStateClusterOperationCompletionEvent {
  public Integer completionErrorCode;
  public @Nullable Optional<Long> totalOperationalTime;
  public @Nullable Optional<Long> pausedTime;
  private static final long COMPLETION_ERROR_CODE_ID = 0L;
  private static final long TOTAL_OPERATIONAL_TIME_ID = 1L;
  private static final long PAUSED_TIME_ID = 2L;

  public RvcOperationalStateClusterOperationCompletionEvent(
    Integer completionErrorCode,
    @Nullable Optional<Long> totalOperationalTime,
    @Nullable Optional<Long> pausedTime
  ) {
    this.completionErrorCode = completionErrorCode;
    this.totalOperationalTime = totalOperationalTime;
    this.pausedTime = pausedTime;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(COMPLETION_ERROR_CODE_ID, new UIntType(completionErrorCode)));
    values.add(new StructElement(TOTAL_OPERATIONAL_TIME_ID, totalOperationalTime != null ? totalOperationalTime.<BaseTLVType>map((nonOptionaltotalOperationalTime) -> new UIntType(nonOptionaltotalOperationalTime)).orElse(new EmptyType()) : new NullType()));
    values.add(new StructElement(PAUSED_TIME_ID, pausedTime != null ? pausedTime.<BaseTLVType>map((nonOptionalpausedTime) -> new UIntType(nonOptionalpausedTime)).orElse(new EmptyType()) : new NullType()));

    return new StructType(values);
  }

  public static RvcOperationalStateClusterOperationCompletionEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer completionErrorCode = null;
    @Nullable Optional<Long> totalOperationalTime = null;
    @Nullable Optional<Long> pausedTime = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == COMPLETION_ERROR_CODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          completionErrorCode = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == TOTAL_OPERATIONAL_TIME_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          totalOperationalTime = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == PAUSED_TIME_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          pausedTime = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new RvcOperationalStateClusterOperationCompletionEvent(
      completionErrorCode,
      totalOperationalTime,
      pausedTime
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("RvcOperationalStateClusterOperationCompletionEvent {\n");
    output.append("\tcompletionErrorCode: ");
    output.append(completionErrorCode);
    output.append("\n");
    output.append("\ttotalOperationalTime: ");
    output.append(totalOperationalTime);
    output.append("\n");
    output.append("\tpausedTime: ");
    output.append(pausedTime);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class GroupcastClusterGroupcastTestingEvent {
  public Optional<byte[]> sourceIpAddress;
  public Optional<byte[]> destinationIpAddress;
  public Optional<Integer> groupID;
  public Optional<Integer> endpointID;
  public Optional<Long> clusterID;
  public Optional<Long> elementID;
  public Optional<Boolean> accessAllowed;
  public Integer groupcastTestResult;
  public Integer fabricIndex;
  private static final long SOURCE_IP_ADDRESS_ID = 0L;
  private static final long DESTINATION_IP_ADDRESS_ID = 1L;
  private static final long GROUP_ID_ID = 2L;
  private static final long ENDPOINT_ID_ID = 3L;
  private static final long CLUSTER_ID_ID = 4L;
  private static final long ELEMENT_ID_ID = 5L;
  private static final long ACCESS_ALLOWED_ID = 6L;
  private static final long GROUPCAST_TEST_RESULT_ID = 7L;
  private static final long FABRIC_INDEX_ID = 254L;

  public GroupcastClusterGroupcastTestingEvent(
    Optional<byte[]> sourceIpAddress,
    Optional<byte[]> destinationIpAddress,
    Optional<Integer> groupID,
    Optional<Integer> endpointID,
    Optional<Long> clusterID,
    Optional<Long> elementID,
    Optional<Boolean> accessAllowed,
    Integer groupcastTestResult,
    Integer fabricIndex
  ) {
    this.sourceIpAddress = sourceIpAddress;
    this.destinationIpAddress = destinationIpAddress;
    this.groupID = groupID;
    this.endpointID = endpointID;
    this.clusterID = clusterID;
    this.elementID = elementID;
    this.accessAllowed = accessAllowed;
    this.groupcastTestResult = groupcastTestResult;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SOURCE_IP_ADDRESS_ID, sourceIpAddress.<BaseTLVType>map((nonOptionalsourceIpAddress) -> new ByteArrayType(nonOptionalsourceIpAddress)).orElse(new EmptyType())));
    values.add(new StructElement(DESTINATION_IP_ADDRESS_ID, destinationIpAddress.<BaseTLVType>map((nonOptionaldestinationIpAddress) -> new ByteArrayType(nonOptionaldestinationIpAddress)).orElse(new EmptyType())));
    values.add(new StructElement(GROUP_ID_ID, groupID.<BaseTLVType>map((nonOptionalgroupID) -> new UIntType(nonOptionalgroupID)).orElse(new EmptyType())));
    values.add(new StructElement(ENDPOINT_ID_ID, endpointID.<BaseTLVType>map((nonOptionalendpointID) -> new UIntType(nonOptionalendpointID)).orElse(new EmptyType())));
    values.add(new StructElement(CLUSTER_ID_ID, clusterID.<BaseTLVType>map((nonOptionalclusterID) -> new UIntType(nonOptionalclusterID)).orElse(new EmptyType())));
    values.add(new StructElement(ELEMENT_ID_ID, elementID.<BaseTLVType>map((nonOptionalelementID) -> new UIntType(nonOptionalelementID)).orElse(new EmptyType())));
    values.add(new StructElement(ACCESS_ALLOWED_ID, accessAllowed.<BaseTLVType>map((nonOptionalaccessAllowed) -> new BooleanType(nonOptionalaccessAllowed)).orElse(new EmptyType())));
    values.add(new StructElement(GROUPCAST_TEST_RESULT_ID, new UIntType(groupcastTestResult)));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static GroupcastClusterGroupcastTestingEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<byte[]> sourceIpAddress = Optional.empty();
    Optional<byte[]> destinationIpAddress = Optional.empty();
    Optional<Integer> groupID = Optional.empty();
    Optional<Integer> endpointID = Optional.empty();
    Optional<Long> clusterID = Optional.empty();
    Optional<Long> elementID = Optional.empty();
    Optional<Boolean> accessAllowed = Optional.empty();
    Integer groupcastTestResult = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SOURCE_IP_ADDRESS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          sourceIpAddress = Optional.of(castingValue.value(byte[].class));
        }
      } else if (element.contextTagNum() == DESTINATION_IP_ADDRESS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          destinationIpAddress = Optional.of(castingValue.value(byte[].class));
        }
      } else if (element.contextTagNum() == GROUP_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          groupID = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == ENDPOINT_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          endpointID = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == CLUSTER_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          clusterID = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == ELEMENT_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          elementID = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == ACCESS_ALLOWED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          accessAllowed = Optional.of(castingValue.value(Boolean.class));
        }
      } else if (element.contextTagNum() == GROUPCAST_TEST_RESULT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          groupcastTestResult = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new GroupcastClusterGroupcastTestingEvent(
      sourceIpAddress,
      destinationIpAddress,
      groupID,
      endpointID,
      clusterID,
      elementID,
      accessAllowed,
      groupcastTestResult,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("GroupcastClusterGroupcastTestingEvent {\n");
    output.append("\tsourceIpAddress: ");
    output.append(sourceIpAddress.isPresent() ? Arrays.toString(sourceIpAddress.get()) : "");
    output.append("\n");
    output.append("\tdestinationIpAddress: ");
    output.append(destinationIpAddress.isPresent() ? Arrays.toString(destinationIpAddress.get()) : "");
    output.append("\n");
    output.append("\tgroupID: ");
    output.append(groupID);
    output.append("\n");
    output.append("\tendpointID: ");
    output.append(endpointID);
    output.append("\n");
    output.append("\tclusterID: ");
    output.append(clusterID);
    output.append("\n");
    output.append("\telementID: ");
    output.append(elementID);
    output.append("\n");
    output.append("\taccessAllowed: ");
    output.append(accessAllowed);
    output.append("\n");
    output.append("\tgroupcastTestResult: ");
    output.append(groupcastTestResult);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BooleanStateConfigurationClusterAlarmsStateChangedEvent {
  public Integer alarmsActive;
  public Optional<Integer> alarmsSuppressed;
  private static final long ALARMS_ACTIVE_ID = 0L;
  private static final long ALARMS_SUPPRESSED_ID = 1L;

  public BooleanStateConfigurationClusterAlarmsStateChangedEvent(
    Integer alarmsActive,
    Optional<Integer> alarmsSuppressed
  ) {
    this.alarmsActive = alarmsActive;
    this.alarmsSuppressed = alarmsSuppressed;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ALARMS_ACTIVE_ID, new UIntType(alarmsActive)));
    values.add(new StructElement(ALARMS_SUPPRESSED_ID, alarmsSuppressed.<BaseTLVType>map((nonOptionalalarmsSuppressed) -> new UIntType(nonOptionalalarmsSuppressed)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static BooleanStateConfigurationClusterAlarmsStateChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer alarmsActive = null;
    Optional<Integer> alarmsSuppressed = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ALARMS_ACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          alarmsActive = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == ALARMS_SUPPRESSED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          alarmsSuppressed = Optional.of(castingValue.value(Integer.class));
        }
      }
    }
    return new BooleanStateConfigurationClusterAlarmsStateChangedEvent(
      alarmsActive,
      alarmsSuppressed
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BooleanStateConfigurationClusterAlarmsStateChangedEvent {\n");
    output.append("\talarmsActive: ");
    output.append(alarmsActive);
    output.append("\n");
    output.append("\talarmsSuppressed: ");
    output.append(alarmsSuppressed);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class BooleanStateConfigurationClusterSensorFaultEvent {
  public Integer sensorFault;
  private static final long SENSOR_FAULT_ID = 0L;

  public BooleanStateConfigurationClusterSensorFaultEvent(
    Integer sensorFault
  ) {
    this.sensorFault = sensorFault;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SENSOR_FAULT_ID, new UIntType(sensorFault)));

    return new StructType(values);
  }

  public static BooleanStateConfigurationClusterSensorFaultEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer sensorFault = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SENSOR_FAULT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sensorFault = castingValue.value(Integer.class);
        }
      }
    }
    return new BooleanStateConfigurationClusterSensorFaultEvent(
      sensorFault
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("BooleanStateConfigurationClusterSensorFaultEvent {\n");
    output.append("\tsensorFault: ");
    output.append(sensorFault);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ValveConfigurationAndControlClusterValveStateChangedEvent {
  public Integer valveState;
  public Optional<Integer> valveLevel;
  private static final long VALVE_STATE_ID = 0L;
  private static final long VALVE_LEVEL_ID = 1L;

  public ValveConfigurationAndControlClusterValveStateChangedEvent(
    Integer valveState,
    Optional<Integer> valveLevel
  ) {
    this.valveState = valveState;
    this.valveLevel = valveLevel;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(VALVE_STATE_ID, new UIntType(valveState)));
    values.add(new StructElement(VALVE_LEVEL_ID, valveLevel.<BaseTLVType>map((nonOptionalvalveLevel) -> new UIntType(nonOptionalvalveLevel)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static ValveConfigurationAndControlClusterValveStateChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer valveState = null;
    Optional<Integer> valveLevel = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == VALVE_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          valveState = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == VALVE_LEVEL_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          valveLevel = Optional.of(castingValue.value(Integer.class));
        }
      }
    }
    return new ValveConfigurationAndControlClusterValveStateChangedEvent(
      valveState,
      valveLevel
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ValveConfigurationAndControlClusterValveStateChangedEvent {\n");
    output.append("\tvalveState: ");
    output.append(valveState);
    output.append("\n");
    output.append("\tvalveLevel: ");
    output.append(valveLevel);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ValveConfigurationAndControlClusterValveFaultEvent {
  public Integer valveFault;
  private static final long VALVE_FAULT_ID = 0L;

  public ValveConfigurationAndControlClusterValveFaultEvent(
    Integer valveFault
  ) {
    this.valveFault = valveFault;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(VALVE_FAULT_ID, new UIntType(valveFault)));

    return new StructType(values);
  }

  public static ValveConfigurationAndControlClusterValveFaultEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer valveFault = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == VALVE_FAULT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          valveFault = castingValue.value(Integer.class);
        }
      }
    }
    return new ValveConfigurationAndControlClusterValveFaultEvent(
      valveFault
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ValveConfigurationAndControlClusterValveFaultEvent {\n");
    output.append("\tvalveFault: ");
    output.append(valveFault);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ElectricalPowerMeasurementClusterMeasurementPeriodRangesEvent {
  public ArrayList<ChipStructs.ElectricalPowerMeasurementClusterMeasurementRangeStruct> ranges;
  private static final long RANGES_ID = 0L;

  public ElectricalPowerMeasurementClusterMeasurementPeriodRangesEvent(
    ArrayList<ChipStructs.ElectricalPowerMeasurementClusterMeasurementRangeStruct> ranges
  ) {
    this.ranges = ranges;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(RANGES_ID, ArrayType.generateArrayType(ranges, (elementranges) -> elementranges.encodeTlv())));

    return new StructType(values);
  }

  public static ElectricalPowerMeasurementClusterMeasurementPeriodRangesEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<ChipStructs.ElectricalPowerMeasurementClusterMeasurementRangeStruct> ranges = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == RANGES_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          ranges = castingValue.map((elementcastingValue) -> ChipStructs.ElectricalPowerMeasurementClusterMeasurementRangeStruct.decodeTlv(elementcastingValue));
        }
      }
    }
    return new ElectricalPowerMeasurementClusterMeasurementPeriodRangesEvent(
      ranges
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ElectricalPowerMeasurementClusterMeasurementPeriodRangesEvent {\n");
    output.append("\tranges: ");
    output.append(ranges);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ElectricalEnergyMeasurementClusterCumulativeEnergyMeasuredEvent {
  public Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyImported;
  public Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyExported;
  private static final long ENERGY_IMPORTED_ID = 0L;
  private static final long ENERGY_EXPORTED_ID = 1L;

  public ElectricalEnergyMeasurementClusterCumulativeEnergyMeasuredEvent(
    Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyImported,
    Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyExported
  ) {
    this.energyImported = energyImported;
    this.energyExported = energyExported;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ENERGY_IMPORTED_ID, energyImported.<BaseTLVType>map((nonOptionalenergyImported) -> nonOptionalenergyImported.encodeTlv()).orElse(new EmptyType())));
    values.add(new StructElement(ENERGY_EXPORTED_ID, energyExported.<BaseTLVType>map((nonOptionalenergyExported) -> nonOptionalenergyExported.encodeTlv()).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static ElectricalEnergyMeasurementClusterCumulativeEnergyMeasuredEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyImported = Optional.empty();
    Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyExported = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ENERGY_IMPORTED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          energyImported = Optional.of(ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct.decodeTlv(castingValue));
        }
      } else if (element.contextTagNum() == ENERGY_EXPORTED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          energyExported = Optional.of(ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct.decodeTlv(castingValue));
        }
      }
    }
    return new ElectricalEnergyMeasurementClusterCumulativeEnergyMeasuredEvent(
      energyImported,
      energyExported
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ElectricalEnergyMeasurementClusterCumulativeEnergyMeasuredEvent {\n");
    output.append("\tenergyImported: ");
    output.append(energyImported);
    output.append("\n");
    output.append("\tenergyExported: ");
    output.append(energyExported);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ElectricalEnergyMeasurementClusterPeriodicEnergyMeasuredEvent {
  public Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyImported;
  public Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyExported;
  private static final long ENERGY_IMPORTED_ID = 0L;
  private static final long ENERGY_EXPORTED_ID = 1L;

  public ElectricalEnergyMeasurementClusterPeriodicEnergyMeasuredEvent(
    Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyImported,
    Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyExported
  ) {
    this.energyImported = energyImported;
    this.energyExported = energyExported;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ENERGY_IMPORTED_ID, energyImported.<BaseTLVType>map((nonOptionalenergyImported) -> nonOptionalenergyImported.encodeTlv()).orElse(new EmptyType())));
    values.add(new StructElement(ENERGY_EXPORTED_ID, energyExported.<BaseTLVType>map((nonOptionalenergyExported) -> nonOptionalenergyExported.encodeTlv()).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static ElectricalEnergyMeasurementClusterPeriodicEnergyMeasuredEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyImported = Optional.empty();
    Optional<ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct> energyExported = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ENERGY_IMPORTED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          energyImported = Optional.of(ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct.decodeTlv(castingValue));
        }
      } else if (element.contextTagNum() == ENERGY_EXPORTED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          energyExported = Optional.of(ChipStructs.ElectricalEnergyMeasurementClusterEnergyMeasurementStruct.decodeTlv(castingValue));
        }
      }
    }
    return new ElectricalEnergyMeasurementClusterPeriodicEnergyMeasuredEvent(
      energyImported,
      energyExported
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ElectricalEnergyMeasurementClusterPeriodicEnergyMeasuredEvent {\n");
    output.append("\tenergyImported: ");
    output.append(energyImported);
    output.append("\n");
    output.append("\tenergyExported: ");
    output.append(energyExported);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class WaterHeaterManagementClusterBoostStartedEvent {
  public ChipStructs.WaterHeaterManagementClusterWaterHeaterBoostInfoStruct boostInfo;
  private static final long BOOST_INFO_ID = 0L;

  public WaterHeaterManagementClusterBoostStartedEvent(
    ChipStructs.WaterHeaterManagementClusterWaterHeaterBoostInfoStruct boostInfo
  ) {
    this.boostInfo = boostInfo;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(BOOST_INFO_ID, boostInfo.encodeTlv()));

    return new StructType(values);
  }

  public static WaterHeaterManagementClusterBoostStartedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ChipStructs.WaterHeaterManagementClusterWaterHeaterBoostInfoStruct boostInfo = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == BOOST_INFO_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          boostInfo = ChipStructs.WaterHeaterManagementClusterWaterHeaterBoostInfoStruct.decodeTlv(castingValue);
        }
      }
    }
    return new WaterHeaterManagementClusterBoostStartedEvent(
      boostInfo
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("WaterHeaterManagementClusterBoostStartedEvent {\n");
    output.append("\tboostInfo: ");
    output.append(boostInfo);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class WaterHeaterManagementClusterBoostEndedEvent {

  public WaterHeaterManagementClusterBoostEndedEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static WaterHeaterManagementClusterBoostEndedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new WaterHeaterManagementClusterBoostEndedEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("WaterHeaterManagementClusterBoostEndedEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class CommodityPriceClusterPriceChangeEvent {
  public @Nullable ChipStructs.CommodityPriceClusterCommodityPriceStruct currentPrice;
  private static final long CURRENT_PRICE_ID = 0L;

  public CommodityPriceClusterPriceChangeEvent(
    @Nullable ChipStructs.CommodityPriceClusterCommodityPriceStruct currentPrice
  ) {
    this.currentPrice = currentPrice;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_PRICE_ID, currentPrice != null ? currentPrice.encodeTlv() : new NullType()));

    return new StructType(values);
  }

  public static CommodityPriceClusterPriceChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    @Nullable ChipStructs.CommodityPriceClusterCommodityPriceStruct currentPrice = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_PRICE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          currentPrice = ChipStructs.CommodityPriceClusterCommodityPriceStruct.decodeTlv(castingValue);
        }
      }
    }
    return new CommodityPriceClusterPriceChangeEvent(
      currentPrice
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("CommodityPriceClusterPriceChangeEvent {\n");
    output.append("\tcurrentPrice: ");
    output.append(currentPrice);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class MessagesClusterMessageQueuedEvent {
  public byte[] messageID;
  private static final long MESSAGE_ID_ID = 0L;

  public MessagesClusterMessageQueuedEvent(
    byte[] messageID
  ) {
    this.messageID = messageID;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(MESSAGE_ID_ID, new ByteArrayType(messageID)));

    return new StructType(values);
  }

  public static MessagesClusterMessageQueuedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    byte[] messageID = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == MESSAGE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          messageID = castingValue.value(byte[].class);
        }
      }
    }
    return new MessagesClusterMessageQueuedEvent(
      messageID
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("MessagesClusterMessageQueuedEvent {\n");
    output.append("\tmessageID: ");
    output.append(Arrays.toString(messageID));
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class MessagesClusterMessagePresentedEvent {
  public byte[] messageID;
  private static final long MESSAGE_ID_ID = 0L;

  public MessagesClusterMessagePresentedEvent(
    byte[] messageID
  ) {
    this.messageID = messageID;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(MESSAGE_ID_ID, new ByteArrayType(messageID)));

    return new StructType(values);
  }

  public static MessagesClusterMessagePresentedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    byte[] messageID = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == MESSAGE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          messageID = castingValue.value(byte[].class);
        }
      }
    }
    return new MessagesClusterMessagePresentedEvent(
      messageID
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("MessagesClusterMessagePresentedEvent {\n");
    output.append("\tmessageID: ");
    output.append(Arrays.toString(messageID));
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class MessagesClusterMessageCompleteEvent {
  public byte[] messageID;
  public @Nullable Optional<Long> responseID;
  public @Nullable Optional<String> reply;
  public @Nullable Integer futureMessagesPreference;
  private static final long MESSAGE_ID_ID = 0L;
  private static final long RESPONSE_ID_ID = 1L;
  private static final long REPLY_ID = 2L;
  private static final long FUTURE_MESSAGES_PREFERENCE_ID = 3L;

  public MessagesClusterMessageCompleteEvent(
    byte[] messageID,
    @Nullable Optional<Long> responseID,
    @Nullable Optional<String> reply,
    @Nullable Integer futureMessagesPreference
  ) {
    this.messageID = messageID;
    this.responseID = responseID;
    this.reply = reply;
    this.futureMessagesPreference = futureMessagesPreference;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(MESSAGE_ID_ID, new ByteArrayType(messageID)));
    values.add(new StructElement(RESPONSE_ID_ID, responseID != null ? responseID.<BaseTLVType>map((nonOptionalresponseID) -> new UIntType(nonOptionalresponseID)).orElse(new EmptyType()) : new NullType()));
    values.add(new StructElement(REPLY_ID, reply != null ? reply.<BaseTLVType>map((nonOptionalreply) -> new StringType(nonOptionalreply)).orElse(new EmptyType()) : new NullType()));
    values.add(new StructElement(FUTURE_MESSAGES_PREFERENCE_ID, futureMessagesPreference != null ? new UIntType(futureMessagesPreference) : new NullType()));

    return new StructType(values);
  }

  public static MessagesClusterMessageCompleteEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    byte[] messageID = null;
    @Nullable Optional<Long> responseID = null;
    @Nullable Optional<String> reply = null;
    @Nullable Integer futureMessagesPreference = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == MESSAGE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          messageID = castingValue.value(byte[].class);
        }
      } else if (element.contextTagNum() == RESPONSE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          responseID = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == REPLY_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.String) {
          StringType castingValue = element.value(StringType.class);
          reply = Optional.of(castingValue.value(String.class));
        }
      } else if (element.contextTagNum() == FUTURE_MESSAGES_PREFERENCE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          futureMessagesPreference = castingValue.value(Integer.class);
        }
      }
    }
    return new MessagesClusterMessageCompleteEvent(
      messageID,
      responseID,
      reply,
      futureMessagesPreference
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("MessagesClusterMessageCompleteEvent {\n");
    output.append("\tmessageID: ");
    output.append(Arrays.toString(messageID));
    output.append("\n");
    output.append("\tresponseID: ");
    output.append(responseID);
    output.append("\n");
    output.append("\treply: ");
    output.append(reply);
    output.append("\n");
    output.append("\tfutureMessagesPreference: ");
    output.append(futureMessagesPreference);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class MessagesClusterMessageNotPresentedEvent {
  public byte[] messageID;
  public Boolean removedFromQueue;
  public Integer fabricIndex;
  private static final long MESSAGE_ID_ID = 0L;
  private static final long REMOVED_FROM_QUEUE_ID = 1L;
  private static final long FABRIC_INDEX_ID = 254L;

  public MessagesClusterMessageNotPresentedEvent(
    byte[] messageID,
    Boolean removedFromQueue,
    Integer fabricIndex
  ) {
    this.messageID = messageID;
    this.removedFromQueue = removedFromQueue;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(MESSAGE_ID_ID, new ByteArrayType(messageID)));
    values.add(new StructElement(REMOVED_FROM_QUEUE_ID, new BooleanType(removedFromQueue)));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static MessagesClusterMessageNotPresentedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    byte[] messageID = null;
    Boolean removedFromQueue = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == MESSAGE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          messageID = castingValue.value(byte[].class);
        }
      } else if (element.contextTagNum() == REMOVED_FROM_QUEUE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          removedFromQueue = castingValue.value(Boolean.class);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new MessagesClusterMessageNotPresentedEvent(
      messageID,
      removedFromQueue,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("MessagesClusterMessageNotPresentedEvent {\n");
    output.append("\tmessageID: ");
    output.append(Arrays.toString(messageID));
    output.append("\n");
    output.append("\tremovedFromQueue: ");
    output.append(removedFromQueue);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DeviceEnergyManagementClusterPowerAdjustStartEvent {

  public DeviceEnergyManagementClusterPowerAdjustStartEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static DeviceEnergyManagementClusterPowerAdjustStartEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new DeviceEnergyManagementClusterPowerAdjustStartEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DeviceEnergyManagementClusterPowerAdjustStartEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DeviceEnergyManagementClusterPowerAdjustEndEvent {
  public Integer cause;
  public Long duration;
  public Long energyUse;
  private static final long CAUSE_ID = 0L;
  private static final long DURATION_ID = 1L;
  private static final long ENERGY_USE_ID = 2L;

  public DeviceEnergyManagementClusterPowerAdjustEndEvent(
    Integer cause,
    Long duration,
    Long energyUse
  ) {
    this.cause = cause;
    this.duration = duration;
    this.energyUse = energyUse;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CAUSE_ID, new UIntType(cause)));
    values.add(new StructElement(DURATION_ID, new UIntType(duration)));
    values.add(new StructElement(ENERGY_USE_ID, new IntType(energyUse)));

    return new StructType(values);
  }

  public static DeviceEnergyManagementClusterPowerAdjustEndEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer cause = null;
    Long duration = null;
    Long energyUse = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CAUSE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          cause = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == DURATION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          duration = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == ENERGY_USE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          energyUse = castingValue.value(Long.class);
        }
      }
    }
    return new DeviceEnergyManagementClusterPowerAdjustEndEvent(
      cause,
      duration,
      energyUse
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DeviceEnergyManagementClusterPowerAdjustEndEvent {\n");
    output.append("\tcause: ");
    output.append(cause);
    output.append("\n");
    output.append("\tduration: ");
    output.append(duration);
    output.append("\n");
    output.append("\tenergyUse: ");
    output.append(energyUse);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DeviceEnergyManagementClusterPausedEvent {

  public DeviceEnergyManagementClusterPausedEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static DeviceEnergyManagementClusterPausedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new DeviceEnergyManagementClusterPausedEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DeviceEnergyManagementClusterPausedEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DeviceEnergyManagementClusterResumedEvent {
  public Integer cause;
  private static final long CAUSE_ID = 0L;

  public DeviceEnergyManagementClusterResumedEvent(
    Integer cause
  ) {
    this.cause = cause;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CAUSE_ID, new UIntType(cause)));

    return new StructType(values);
  }

  public static DeviceEnergyManagementClusterResumedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer cause = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CAUSE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          cause = castingValue.value(Integer.class);
        }
      }
    }
    return new DeviceEnergyManagementClusterResumedEvent(
      cause
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DeviceEnergyManagementClusterResumedEvent {\n");
    output.append("\tcause: ");
    output.append(cause);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DeviceEnergyManagementClusterPowerRangeAdjustStartEvent {
  public ChipStructs.DeviceEnergyManagementClusterPowerRangeAdjustStruct adjustment;
  public Long duration;
  private static final long ADJUSTMENT_ID = 0L;
  private static final long DURATION_ID = 1L;

  public DeviceEnergyManagementClusterPowerRangeAdjustStartEvent(
    ChipStructs.DeviceEnergyManagementClusterPowerRangeAdjustStruct adjustment,
    Long duration
  ) {
    this.adjustment = adjustment;
    this.duration = duration;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ADJUSTMENT_ID, adjustment.encodeTlv()));
    values.add(new StructElement(DURATION_ID, new UIntType(duration)));

    return new StructType(values);
  }

  public static DeviceEnergyManagementClusterPowerRangeAdjustStartEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ChipStructs.DeviceEnergyManagementClusterPowerRangeAdjustStruct adjustment = null;
    Long duration = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ADJUSTMENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          adjustment = ChipStructs.DeviceEnergyManagementClusterPowerRangeAdjustStruct.decodeTlv(castingValue);
        }
      } else if (element.contextTagNum() == DURATION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          duration = castingValue.value(Long.class);
        }
      }
    }
    return new DeviceEnergyManagementClusterPowerRangeAdjustStartEvent(
      adjustment,
      duration
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DeviceEnergyManagementClusterPowerRangeAdjustStartEvent {\n");
    output.append("\tadjustment: ");
    output.append(adjustment);
    output.append("\n");
    output.append("\tduration: ");
    output.append(duration);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DeviceEnergyManagementClusterPowerRangeAdjustEndEvent {
  public Integer cause;
  public Long duration;
  public Long energyUse;
  private static final long CAUSE_ID = 0L;
  private static final long DURATION_ID = 1L;
  private static final long ENERGY_USE_ID = 2L;

  public DeviceEnergyManagementClusterPowerRangeAdjustEndEvent(
    Integer cause,
    Long duration,
    Long energyUse
  ) {
    this.cause = cause;
    this.duration = duration;
    this.energyUse = energyUse;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CAUSE_ID, new UIntType(cause)));
    values.add(new StructElement(DURATION_ID, new UIntType(duration)));
    values.add(new StructElement(ENERGY_USE_ID, new IntType(energyUse)));

    return new StructType(values);
  }

  public static DeviceEnergyManagementClusterPowerRangeAdjustEndEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer cause = null;
    Long duration = null;
    Long energyUse = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CAUSE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          cause = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == DURATION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          duration = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == ENERGY_USE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          energyUse = castingValue.value(Long.class);
        }
      }
    }
    return new DeviceEnergyManagementClusterPowerRangeAdjustEndEvent(
      cause,
      duration,
      energyUse
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DeviceEnergyManagementClusterPowerRangeAdjustEndEvent {\n");
    output.append("\tcause: ");
    output.append(cause);
    output.append("\n");
    output.append("\tduration: ");
    output.append(duration);
    output.append("\n");
    output.append("\tenergyUse: ");
    output.append(energyUse);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class EnergyEvseClusterEVConnectedEvent {
  public Long sessionID;
  private static final long SESSION_ID_ID = 0L;

  public EnergyEvseClusterEVConnectedEvent(
    Long sessionID
  ) {
    this.sessionID = sessionID;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, new UIntType(sessionID)));

    return new StructType(values);
  }

  public static EnergyEvseClusterEVConnectedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long sessionID = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Long.class);
        }
      }
    }
    return new EnergyEvseClusterEVConnectedEvent(
      sessionID
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("EnergyEvseClusterEVConnectedEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class EnergyEvseClusterEVNotDetectedEvent {
  public Long sessionID;
  public Integer state;
  public Long sessionDuration;
  public Long sessionEnergyCharged;
  public Optional<Long> sessionEnergyDischarged;
  private static final long SESSION_ID_ID = 0L;
  private static final long STATE_ID = 1L;
  private static final long SESSION_DURATION_ID = 2L;
  private static final long SESSION_ENERGY_CHARGED_ID = 3L;
  private static final long SESSION_ENERGY_DISCHARGED_ID = 4L;

  public EnergyEvseClusterEVNotDetectedEvent(
    Long sessionID,
    Integer state,
    Long sessionDuration,
    Long sessionEnergyCharged,
    Optional<Long> sessionEnergyDischarged
  ) {
    this.sessionID = sessionID;
    this.state = state;
    this.sessionDuration = sessionDuration;
    this.sessionEnergyCharged = sessionEnergyCharged;
    this.sessionEnergyDischarged = sessionEnergyDischarged;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, new UIntType(sessionID)));
    values.add(new StructElement(STATE_ID, new UIntType(state)));
    values.add(new StructElement(SESSION_DURATION_ID, new UIntType(sessionDuration)));
    values.add(new StructElement(SESSION_ENERGY_CHARGED_ID, new IntType(sessionEnergyCharged)));
    values.add(new StructElement(SESSION_ENERGY_DISCHARGED_ID, sessionEnergyDischarged.<BaseTLVType>map((nonOptionalsessionEnergyDischarged) -> new IntType(nonOptionalsessionEnergyDischarged)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static EnergyEvseClusterEVNotDetectedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long sessionID = null;
    Integer state = null;
    Long sessionDuration = null;
    Long sessionEnergyCharged = null;
    Optional<Long> sessionEnergyDischarged = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          state = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == SESSION_DURATION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionDuration = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == SESSION_ENERGY_CHARGED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          sessionEnergyCharged = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == SESSION_ENERGY_DISCHARGED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          sessionEnergyDischarged = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new EnergyEvseClusterEVNotDetectedEvent(
      sessionID,
      state,
      sessionDuration,
      sessionEnergyCharged,
      sessionEnergyDischarged
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("EnergyEvseClusterEVNotDetectedEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("\tstate: ");
    output.append(state);
    output.append("\n");
    output.append("\tsessionDuration: ");
    output.append(sessionDuration);
    output.append("\n");
    output.append("\tsessionEnergyCharged: ");
    output.append(sessionEnergyCharged);
    output.append("\n");
    output.append("\tsessionEnergyDischarged: ");
    output.append(sessionEnergyDischarged);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class EnergyEvseClusterEnergyTransferStartedEvent {
  public Long sessionID;
  public Integer state;
  public Long maximumCurrent;
  public Optional<Long> maximumDischargeCurrent;
  private static final long SESSION_ID_ID = 0L;
  private static final long STATE_ID = 1L;
  private static final long MAXIMUM_CURRENT_ID = 2L;
  private static final long MAXIMUM_DISCHARGE_CURRENT_ID = 3L;

  public EnergyEvseClusterEnergyTransferStartedEvent(
    Long sessionID,
    Integer state,
    Long maximumCurrent,
    Optional<Long> maximumDischargeCurrent
  ) {
    this.sessionID = sessionID;
    this.state = state;
    this.maximumCurrent = maximumCurrent;
    this.maximumDischargeCurrent = maximumDischargeCurrent;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, new UIntType(sessionID)));
    values.add(new StructElement(STATE_ID, new UIntType(state)));
    values.add(new StructElement(MAXIMUM_CURRENT_ID, new IntType(maximumCurrent)));
    values.add(new StructElement(MAXIMUM_DISCHARGE_CURRENT_ID, maximumDischargeCurrent.<BaseTLVType>map((nonOptionalmaximumDischargeCurrent) -> new IntType(nonOptionalmaximumDischargeCurrent)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static EnergyEvseClusterEnergyTransferStartedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long sessionID = null;
    Integer state = null;
    Long maximumCurrent = null;
    Optional<Long> maximumDischargeCurrent = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          state = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == MAXIMUM_CURRENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          maximumCurrent = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == MAXIMUM_DISCHARGE_CURRENT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          maximumDischargeCurrent = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new EnergyEvseClusterEnergyTransferStartedEvent(
      sessionID,
      state,
      maximumCurrent,
      maximumDischargeCurrent
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("EnergyEvseClusterEnergyTransferStartedEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("\tstate: ");
    output.append(state);
    output.append("\n");
    output.append("\tmaximumCurrent: ");
    output.append(maximumCurrent);
    output.append("\n");
    output.append("\tmaximumDischargeCurrent: ");
    output.append(maximumDischargeCurrent);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class EnergyEvseClusterEnergyTransferStoppedEvent {
  public Long sessionID;
  public Integer state;
  public Integer reason;
  public Long energyTransferred;
  public Optional<Long> energyDischarged;
  private static final long SESSION_ID_ID = 0L;
  private static final long STATE_ID = 1L;
  private static final long REASON_ID = 2L;
  private static final long ENERGY_TRANSFERRED_ID = 4L;
  private static final long ENERGY_DISCHARGED_ID = 5L;

  public EnergyEvseClusterEnergyTransferStoppedEvent(
    Long sessionID,
    Integer state,
    Integer reason,
    Long energyTransferred,
    Optional<Long> energyDischarged
  ) {
    this.sessionID = sessionID;
    this.state = state;
    this.reason = reason;
    this.energyTransferred = energyTransferred;
    this.energyDischarged = energyDischarged;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, new UIntType(sessionID)));
    values.add(new StructElement(STATE_ID, new UIntType(state)));
    values.add(new StructElement(REASON_ID, new UIntType(reason)));
    values.add(new StructElement(ENERGY_TRANSFERRED_ID, new IntType(energyTransferred)));
    values.add(new StructElement(ENERGY_DISCHARGED_ID, energyDischarged.<BaseTLVType>map((nonOptionalenergyDischarged) -> new IntType(nonOptionalenergyDischarged)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static EnergyEvseClusterEnergyTransferStoppedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long sessionID = null;
    Integer state = null;
    Integer reason = null;
    Long energyTransferred = null;
    Optional<Long> energyDischarged = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          state = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == REASON_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          reason = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == ENERGY_TRANSFERRED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          energyTransferred = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == ENERGY_DISCHARGED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          energyDischarged = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new EnergyEvseClusterEnergyTransferStoppedEvent(
      sessionID,
      state,
      reason,
      energyTransferred,
      energyDischarged
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("EnergyEvseClusterEnergyTransferStoppedEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("\tstate: ");
    output.append(state);
    output.append("\n");
    output.append("\treason: ");
    output.append(reason);
    output.append("\n");
    output.append("\tenergyTransferred: ");
    output.append(energyTransferred);
    output.append("\n");
    output.append("\tenergyDischarged: ");
    output.append(energyDischarged);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class EnergyEvseClusterFaultEvent {
  public @Nullable Long sessionID;
  public Integer state;
  public Integer faultStatePreviousState;
  public Integer faultStateCurrentState;
  private static final long SESSION_ID_ID = 0L;
  private static final long STATE_ID = 1L;
  private static final long FAULT_STATE_PREVIOUS_STATE_ID = 2L;
  private static final long FAULT_STATE_CURRENT_STATE_ID = 4L;

  public EnergyEvseClusterFaultEvent(
    @Nullable Long sessionID,
    Integer state,
    Integer faultStatePreviousState,
    Integer faultStateCurrentState
  ) {
    this.sessionID = sessionID;
    this.state = state;
    this.faultStatePreviousState = faultStatePreviousState;
    this.faultStateCurrentState = faultStateCurrentState;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, sessionID != null ? new UIntType(sessionID) : new NullType()));
    values.add(new StructElement(STATE_ID, new UIntType(state)));
    values.add(new StructElement(FAULT_STATE_PREVIOUS_STATE_ID, new UIntType(faultStatePreviousState)));
    values.add(new StructElement(FAULT_STATE_CURRENT_STATE_ID, new UIntType(faultStateCurrentState)));

    return new StructType(values);
  }

  public static EnergyEvseClusterFaultEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    @Nullable Long sessionID = null;
    Integer state = null;
    Integer faultStatePreviousState = null;
    Integer faultStateCurrentState = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          state = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == FAULT_STATE_PREVIOUS_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          faultStatePreviousState = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == FAULT_STATE_CURRENT_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          faultStateCurrentState = castingValue.value(Integer.class);
        }
      }
    }
    return new EnergyEvseClusterFaultEvent(
      sessionID,
      state,
      faultStatePreviousState,
      faultStateCurrentState
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("EnergyEvseClusterFaultEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("\tstate: ");
    output.append(state);
    output.append("\n");
    output.append("\tfaultStatePreviousState: ");
    output.append(faultStatePreviousState);
    output.append("\n");
    output.append("\tfaultStateCurrentState: ");
    output.append(faultStateCurrentState);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class EnergyEvseClusterRFIDEvent {
  public byte[] uid;
  private static final long UID_ID = 0L;

  public EnergyEvseClusterRFIDEvent(
    byte[] uid
  ) {
    this.uid = uid;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(UID_ID, new ByteArrayType(uid)));

    return new StructType(values);
  }

  public static EnergyEvseClusterRFIDEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    byte[] uid = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == UID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          uid = castingValue.value(byte[].class);
        }
      }
    }
    return new EnergyEvseClusterRFIDEvent(
      uid
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("EnergyEvseClusterRFIDEvent {\n");
    output.append("\tuid: ");
    output.append(Arrays.toString(uid));
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ElectricalGridConditionsClusterCurrentConditionsChangedEvent {
  public @Nullable ChipStructs.ElectricalGridConditionsClusterElectricalGridConditionsStruct currentConditions;
  private static final long CURRENT_CONDITIONS_ID = 0L;

  public ElectricalGridConditionsClusterCurrentConditionsChangedEvent(
    @Nullable ChipStructs.ElectricalGridConditionsClusterElectricalGridConditionsStruct currentConditions
  ) {
    this.currentConditions = currentConditions;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_CONDITIONS_ID, currentConditions != null ? currentConditions.encodeTlv() : new NullType()));

    return new StructType(values);
  }

  public static ElectricalGridConditionsClusterCurrentConditionsChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    @Nullable ChipStructs.ElectricalGridConditionsClusterElectricalGridConditionsStruct currentConditions = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_CONDITIONS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          currentConditions = ChipStructs.ElectricalGridConditionsClusterElectricalGridConditionsStruct.decodeTlv(castingValue);
        }
      }
    }
    return new ElectricalGridConditionsClusterCurrentConditionsChangedEvent(
      currentConditions
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ElectricalGridConditionsClusterCurrentConditionsChangedEvent {\n");
    output.append("\tcurrentConditions: ");
    output.append(currentConditions);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ElectricalAlarmClusterNotifyEvent {
  public Long active;
  public Long inactive;
  public Long state;
  public Long mask;
  private static final long ACTIVE_ID = 0L;
  private static final long INACTIVE_ID = 1L;
  private static final long STATE_ID = 2L;
  private static final long MASK_ID = 3L;

  public ElectricalAlarmClusterNotifyEvent(
    Long active,
    Long inactive,
    Long state,
    Long mask
  ) {
    this.active = active;
    this.inactive = inactive;
    this.state = state;
    this.mask = mask;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ACTIVE_ID, new UIntType(active)));
    values.add(new StructElement(INACTIVE_ID, new UIntType(inactive)));
    values.add(new StructElement(STATE_ID, new UIntType(state)));
    values.add(new StructElement(MASK_ID, new UIntType(mask)));

    return new StructType(values);
  }

  public static ElectricalAlarmClusterNotifyEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long active = null;
    Long inactive = null;
    Long state = null;
    Long mask = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          active = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == INACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          inactive = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          state = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == MASK_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          mask = castingValue.value(Long.class);
        }
      }
    }
    return new ElectricalAlarmClusterNotifyEvent(
      active,
      inactive,
      state,
      mask
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ElectricalAlarmClusterNotifyEvent {\n");
    output.append("\tactive: ");
    output.append(active);
    output.append("\n");
    output.append("\tinactive: ");
    output.append(inactive);
    output.append("\n");
    output.append("\tstate: ");
    output.append(state);
    output.append("\n");
    output.append("\tmask: ");
    output.append(mask);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ElectricalProtectionAlarmClusterNotifyEvent {
  public Long active;
  public Long inactive;
  public Long state;
  public Long mask;
  private static final long ACTIVE_ID = 0L;
  private static final long INACTIVE_ID = 1L;
  private static final long STATE_ID = 2L;
  private static final long MASK_ID = 3L;

  public ElectricalProtectionAlarmClusterNotifyEvent(
    Long active,
    Long inactive,
    Long state,
    Long mask
  ) {
    this.active = active;
    this.inactive = inactive;
    this.state = state;
    this.mask = mask;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ACTIVE_ID, new UIntType(active)));
    values.add(new StructElement(INACTIVE_ID, new UIntType(inactive)));
    values.add(new StructElement(STATE_ID, new UIntType(state)));
    values.add(new StructElement(MASK_ID, new UIntType(mask)));

    return new StructType(values);
  }

  public static ElectricalProtectionAlarmClusterNotifyEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long active = null;
    Long inactive = null;
    Long state = null;
    Long mask = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          active = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == INACTIVE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          inactive = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          state = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == MASK_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          mask = castingValue.value(Long.class);
        }
      }
    }
    return new ElectricalProtectionAlarmClusterNotifyEvent(
      active,
      inactive,
      state,
      mask
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ElectricalProtectionAlarmClusterNotifyEvent {\n");
    output.append("\tactive: ");
    output.append(active);
    output.append("\n");
    output.append("\tinactive: ");
    output.append(inactive);
    output.append("\n");
    output.append("\tstate: ");
    output.append(state);
    output.append("\n");
    output.append("\tmask: ");
    output.append(mask);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DoorLockClusterDoorLockAlarmEvent {
  public Integer alarmCode;
  private static final long ALARM_CODE_ID = 0L;

  public DoorLockClusterDoorLockAlarmEvent(
    Integer alarmCode
  ) {
    this.alarmCode = alarmCode;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ALARM_CODE_ID, new UIntType(alarmCode)));

    return new StructType(values);
  }

  public static DoorLockClusterDoorLockAlarmEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer alarmCode = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ALARM_CODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          alarmCode = castingValue.value(Integer.class);
        }
      }
    }
    return new DoorLockClusterDoorLockAlarmEvent(
      alarmCode
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DoorLockClusterDoorLockAlarmEvent {\n");
    output.append("\talarmCode: ");
    output.append(alarmCode);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DoorLockClusterDoorStateChangeEvent {
  public Integer doorState;
  private static final long DOOR_STATE_ID = 0L;

  public DoorLockClusterDoorStateChangeEvent(
    Integer doorState
  ) {
    this.doorState = doorState;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(DOOR_STATE_ID, new UIntType(doorState)));

    return new StructType(values);
  }

  public static DoorLockClusterDoorStateChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer doorState = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == DOOR_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          doorState = castingValue.value(Integer.class);
        }
      }
    }
    return new DoorLockClusterDoorStateChangeEvent(
      doorState
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DoorLockClusterDoorStateChangeEvent {\n");
    output.append("\tdoorState: ");
    output.append(doorState);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DoorLockClusterLockOperationEvent {
  public Integer lockOperationType;
  public Integer operationSource;
  public @Nullable Integer userIndex;
  public @Nullable Integer fabricIndex;
  public @Nullable Long sourceNode;
  public @Nullable Optional<ArrayList<ChipStructs.DoorLockClusterCredentialStruct>> credentials;
  private static final long LOCK_OPERATION_TYPE_ID = 0L;
  private static final long OPERATION_SOURCE_ID = 1L;
  private static final long USER_INDEX_ID = 2L;
  private static final long FABRIC_INDEX_ID = 3L;
  private static final long SOURCE_NODE_ID = 4L;
  private static final long CREDENTIALS_ID = 5L;

  public DoorLockClusterLockOperationEvent(
    Integer lockOperationType,
    Integer operationSource,
    @Nullable Integer userIndex,
    @Nullable Integer fabricIndex,
    @Nullable Long sourceNode,
    @Nullable Optional<ArrayList<ChipStructs.DoorLockClusterCredentialStruct>> credentials
  ) {
    this.lockOperationType = lockOperationType;
    this.operationSource = operationSource;
    this.userIndex = userIndex;
    this.fabricIndex = fabricIndex;
    this.sourceNode = sourceNode;
    this.credentials = credentials;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(LOCK_OPERATION_TYPE_ID, new UIntType(lockOperationType)));
    values.add(new StructElement(OPERATION_SOURCE_ID, new UIntType(operationSource)));
    values.add(new StructElement(USER_INDEX_ID, userIndex != null ? new UIntType(userIndex) : new NullType()));
    values.add(new StructElement(FABRIC_INDEX_ID, fabricIndex != null ? new UIntType(fabricIndex) : new NullType()));
    values.add(new StructElement(SOURCE_NODE_ID, sourceNode != null ? new UIntType(sourceNode) : new NullType()));
    values.add(new StructElement(CREDENTIALS_ID, credentials != null ? credentials.<BaseTLVType>map((nonOptionalcredentials) -> ArrayType.generateArrayType(nonOptionalcredentials, (elementnonOptionalcredentials) -> elementnonOptionalcredentials.encodeTlv())).orElse(new EmptyType()) : new NullType()));

    return new StructType(values);
  }

  public static DoorLockClusterLockOperationEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer lockOperationType = null;
    Integer operationSource = null;
    @Nullable Integer userIndex = null;
    @Nullable Integer fabricIndex = null;
    @Nullable Long sourceNode = null;
    @Nullable Optional<ArrayList<ChipStructs.DoorLockClusterCredentialStruct>> credentials = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == LOCK_OPERATION_TYPE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          lockOperationType = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == OPERATION_SOURCE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          operationSource = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == USER_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          userIndex = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == SOURCE_NODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sourceNode = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == CREDENTIALS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          credentials = Optional.of(castingValue.map((elementcastingValue) -> ChipStructs.DoorLockClusterCredentialStruct.decodeTlv(elementcastingValue)));
        }
      }
    }
    return new DoorLockClusterLockOperationEvent(
      lockOperationType,
      operationSource,
      userIndex,
      fabricIndex,
      sourceNode,
      credentials
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DoorLockClusterLockOperationEvent {\n");
    output.append("\tlockOperationType: ");
    output.append(lockOperationType);
    output.append("\n");
    output.append("\toperationSource: ");
    output.append(operationSource);
    output.append("\n");
    output.append("\tuserIndex: ");
    output.append(userIndex);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("\tsourceNode: ");
    output.append(sourceNode);
    output.append("\n");
    output.append("\tcredentials: ");
    output.append(credentials);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DoorLockClusterLockOperationErrorEvent {
  public Integer lockOperationType;
  public Integer operationSource;
  public Integer operationError;
  public @Nullable Integer userIndex;
  public @Nullable Integer fabricIndex;
  public @Nullable Long sourceNode;
  public @Nullable Optional<ArrayList<ChipStructs.DoorLockClusterCredentialStruct>> credentials;
  private static final long LOCK_OPERATION_TYPE_ID = 0L;
  private static final long OPERATION_SOURCE_ID = 1L;
  private static final long OPERATION_ERROR_ID = 2L;
  private static final long USER_INDEX_ID = 3L;
  private static final long FABRIC_INDEX_ID = 4L;
  private static final long SOURCE_NODE_ID = 5L;
  private static final long CREDENTIALS_ID = 6L;

  public DoorLockClusterLockOperationErrorEvent(
    Integer lockOperationType,
    Integer operationSource,
    Integer operationError,
    @Nullable Integer userIndex,
    @Nullable Integer fabricIndex,
    @Nullable Long sourceNode,
    @Nullable Optional<ArrayList<ChipStructs.DoorLockClusterCredentialStruct>> credentials
  ) {
    this.lockOperationType = lockOperationType;
    this.operationSource = operationSource;
    this.operationError = operationError;
    this.userIndex = userIndex;
    this.fabricIndex = fabricIndex;
    this.sourceNode = sourceNode;
    this.credentials = credentials;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(LOCK_OPERATION_TYPE_ID, new UIntType(lockOperationType)));
    values.add(new StructElement(OPERATION_SOURCE_ID, new UIntType(operationSource)));
    values.add(new StructElement(OPERATION_ERROR_ID, new UIntType(operationError)));
    values.add(new StructElement(USER_INDEX_ID, userIndex != null ? new UIntType(userIndex) : new NullType()));
    values.add(new StructElement(FABRIC_INDEX_ID, fabricIndex != null ? new UIntType(fabricIndex) : new NullType()));
    values.add(new StructElement(SOURCE_NODE_ID, sourceNode != null ? new UIntType(sourceNode) : new NullType()));
    values.add(new StructElement(CREDENTIALS_ID, credentials != null ? credentials.<BaseTLVType>map((nonOptionalcredentials) -> ArrayType.generateArrayType(nonOptionalcredentials, (elementnonOptionalcredentials) -> elementnonOptionalcredentials.encodeTlv())).orElse(new EmptyType()) : new NullType()));

    return new StructType(values);
  }

  public static DoorLockClusterLockOperationErrorEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer lockOperationType = null;
    Integer operationSource = null;
    Integer operationError = null;
    @Nullable Integer userIndex = null;
    @Nullable Integer fabricIndex = null;
    @Nullable Long sourceNode = null;
    @Nullable Optional<ArrayList<ChipStructs.DoorLockClusterCredentialStruct>> credentials = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == LOCK_OPERATION_TYPE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          lockOperationType = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == OPERATION_SOURCE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          operationSource = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == OPERATION_ERROR_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          operationError = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == USER_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          userIndex = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == SOURCE_NODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sourceNode = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == CREDENTIALS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          credentials = Optional.of(castingValue.map((elementcastingValue) -> ChipStructs.DoorLockClusterCredentialStruct.decodeTlv(elementcastingValue)));
        }
      }
    }
    return new DoorLockClusterLockOperationErrorEvent(
      lockOperationType,
      operationSource,
      operationError,
      userIndex,
      fabricIndex,
      sourceNode,
      credentials
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DoorLockClusterLockOperationErrorEvent {\n");
    output.append("\tlockOperationType: ");
    output.append(lockOperationType);
    output.append("\n");
    output.append("\toperationSource: ");
    output.append(operationSource);
    output.append("\n");
    output.append("\toperationError: ");
    output.append(operationError);
    output.append("\n");
    output.append("\tuserIndex: ");
    output.append(userIndex);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("\tsourceNode: ");
    output.append(sourceNode);
    output.append("\n");
    output.append("\tcredentials: ");
    output.append(credentials);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class DoorLockClusterLockUserChangeEvent {
  public Integer lockDataType;
  public Integer dataOperationType;
  public Integer operationSource;
  public @Nullable Integer userIndex;
  public @Nullable Integer fabricIndex;
  public @Nullable Long sourceNode;
  public @Nullable Integer dataIndex;
  private static final long LOCK_DATA_TYPE_ID = 0L;
  private static final long DATA_OPERATION_TYPE_ID = 1L;
  private static final long OPERATION_SOURCE_ID = 2L;
  private static final long USER_INDEX_ID = 3L;
  private static final long FABRIC_INDEX_ID = 4L;
  private static final long SOURCE_NODE_ID = 5L;
  private static final long DATA_INDEX_ID = 6L;

  public DoorLockClusterLockUserChangeEvent(
    Integer lockDataType,
    Integer dataOperationType,
    Integer operationSource,
    @Nullable Integer userIndex,
    @Nullable Integer fabricIndex,
    @Nullable Long sourceNode,
    @Nullable Integer dataIndex
  ) {
    this.lockDataType = lockDataType;
    this.dataOperationType = dataOperationType;
    this.operationSource = operationSource;
    this.userIndex = userIndex;
    this.fabricIndex = fabricIndex;
    this.sourceNode = sourceNode;
    this.dataIndex = dataIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(LOCK_DATA_TYPE_ID, new UIntType(lockDataType)));
    values.add(new StructElement(DATA_OPERATION_TYPE_ID, new UIntType(dataOperationType)));
    values.add(new StructElement(OPERATION_SOURCE_ID, new UIntType(operationSource)));
    values.add(new StructElement(USER_INDEX_ID, userIndex != null ? new UIntType(userIndex) : new NullType()));
    values.add(new StructElement(FABRIC_INDEX_ID, fabricIndex != null ? new UIntType(fabricIndex) : new NullType()));
    values.add(new StructElement(SOURCE_NODE_ID, sourceNode != null ? new UIntType(sourceNode) : new NullType()));
    values.add(new StructElement(DATA_INDEX_ID, dataIndex != null ? new UIntType(dataIndex) : new NullType()));

    return new StructType(values);
  }

  public static DoorLockClusterLockUserChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer lockDataType = null;
    Integer dataOperationType = null;
    Integer operationSource = null;
    @Nullable Integer userIndex = null;
    @Nullable Integer fabricIndex = null;
    @Nullable Long sourceNode = null;
    @Nullable Integer dataIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == LOCK_DATA_TYPE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          lockDataType = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == DATA_OPERATION_TYPE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          dataOperationType = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == OPERATION_SOURCE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          operationSource = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == USER_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          userIndex = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == SOURCE_NODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sourceNode = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == DATA_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          dataIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new DoorLockClusterLockUserChangeEvent(
      lockDataType,
      dataOperationType,
      operationSource,
      userIndex,
      fabricIndex,
      sourceNode,
      dataIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("DoorLockClusterLockUserChangeEvent {\n");
    output.append("\tlockDataType: ");
    output.append(lockDataType);
    output.append("\n");
    output.append("\tdataOperationType: ");
    output.append(dataOperationType);
    output.append("\n");
    output.append("\toperationSource: ");
    output.append(operationSource);
    output.append("\n");
    output.append("\tuserIndex: ");
    output.append(userIndex);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("\tsourceNode: ");
    output.append(sourceNode);
    output.append("\n");
    output.append("\tdataIndex: ");
    output.append(dataIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ClosureControlClusterOperationalErrorEvent {
  public ArrayList<Integer> errorState;
  private static final long ERROR_STATE_ID = 0L;

  public ClosureControlClusterOperationalErrorEvent(
    ArrayList<Integer> errorState
  ) {
    this.errorState = errorState;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ERROR_STATE_ID, ArrayType.generateArrayType(errorState, (elementerrorState) -> new UIntType(elementerrorState))));

    return new StructType(values);
  }

  public static ClosureControlClusterOperationalErrorEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<Integer> errorState = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ERROR_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          errorState = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new ClosureControlClusterOperationalErrorEvent(
      errorState
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ClosureControlClusterOperationalErrorEvent {\n");
    output.append("\terrorState: ");
    output.append(errorState);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ClosureControlClusterMovementCompletedEvent {

  public ClosureControlClusterMovementCompletedEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static ClosureControlClusterMovementCompletedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new ClosureControlClusterMovementCompletedEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ClosureControlClusterMovementCompletedEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ClosureControlClusterEngageStateChangedEvent {
  public Boolean engageValue;
  private static final long ENGAGE_VALUE_ID = 0L;

  public ClosureControlClusterEngageStateChangedEvent(
    Boolean engageValue
  ) {
    this.engageValue = engageValue;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ENGAGE_VALUE_ID, new BooleanType(engageValue)));

    return new StructType(values);
  }

  public static ClosureControlClusterEngageStateChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Boolean engageValue = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ENGAGE_VALUE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          engageValue = castingValue.value(Boolean.class);
        }
      }
    }
    return new ClosureControlClusterEngageStateChangedEvent(
      engageValue
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ClosureControlClusterEngageStateChangedEvent {\n");
    output.append("\tengageValue: ");
    output.append(engageValue);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ClosureControlClusterSecureStateChangedEvent {
  public Boolean secureValue;
  private static final long SECURE_VALUE_ID = 0L;

  public ClosureControlClusterSecureStateChangedEvent(
    Boolean secureValue
  ) {
    this.secureValue = secureValue;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SECURE_VALUE_ID, new BooleanType(secureValue)));

    return new StructType(values);
  }

  public static ClosureControlClusterSecureStateChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Boolean secureValue = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SECURE_VALUE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          secureValue = castingValue.value(Boolean.class);
        }
      }
    }
    return new ClosureControlClusterSecureStateChangedEvent(
      secureValue
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ClosureControlClusterSecureStateChangedEvent {\n");
    output.append("\tsecureValue: ");
    output.append(secureValue);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterSupplyVoltageLowEvent {

  public PumpConfigurationAndControlClusterSupplyVoltageLowEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterSupplyVoltageLowEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterSupplyVoltageLowEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterSupplyVoltageLowEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterSupplyVoltageHighEvent {

  public PumpConfigurationAndControlClusterSupplyVoltageHighEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterSupplyVoltageHighEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterSupplyVoltageHighEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterSupplyVoltageHighEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterPowerMissingPhaseEvent {

  public PumpConfigurationAndControlClusterPowerMissingPhaseEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterPowerMissingPhaseEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterPowerMissingPhaseEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterPowerMissingPhaseEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterSystemPressureLowEvent {

  public PumpConfigurationAndControlClusterSystemPressureLowEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterSystemPressureLowEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterSystemPressureLowEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterSystemPressureLowEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterSystemPressureHighEvent {

  public PumpConfigurationAndControlClusterSystemPressureHighEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterSystemPressureHighEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterSystemPressureHighEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterSystemPressureHighEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterDryRunningEvent {

  public PumpConfigurationAndControlClusterDryRunningEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterDryRunningEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterDryRunningEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterDryRunningEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterMotorTemperatureHighEvent {

  public PumpConfigurationAndControlClusterMotorTemperatureHighEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterMotorTemperatureHighEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterMotorTemperatureHighEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterMotorTemperatureHighEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterPumpMotorFatalFailureEvent {

  public PumpConfigurationAndControlClusterPumpMotorFatalFailureEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterPumpMotorFatalFailureEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterPumpMotorFatalFailureEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterPumpMotorFatalFailureEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterElectronicTemperatureHighEvent {

  public PumpConfigurationAndControlClusterElectronicTemperatureHighEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterElectronicTemperatureHighEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterElectronicTemperatureHighEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterElectronicTemperatureHighEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterPumpBlockedEvent {

  public PumpConfigurationAndControlClusterPumpBlockedEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterPumpBlockedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterPumpBlockedEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterPumpBlockedEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterSensorFailureEvent {

  public PumpConfigurationAndControlClusterSensorFailureEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterSensorFailureEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterSensorFailureEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterSensorFailureEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterElectronicNonFatalFailureEvent {

  public PumpConfigurationAndControlClusterElectronicNonFatalFailureEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterElectronicNonFatalFailureEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterElectronicNonFatalFailureEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterElectronicNonFatalFailureEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterElectronicFatalFailureEvent {

  public PumpConfigurationAndControlClusterElectronicFatalFailureEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterElectronicFatalFailureEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterElectronicFatalFailureEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterElectronicFatalFailureEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterGeneralFaultEvent {

  public PumpConfigurationAndControlClusterGeneralFaultEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterGeneralFaultEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterGeneralFaultEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterGeneralFaultEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterLeakageEvent {

  public PumpConfigurationAndControlClusterLeakageEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterLeakageEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterLeakageEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterLeakageEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterAirDetectionEvent {

  public PumpConfigurationAndControlClusterAirDetectionEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterAirDetectionEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterAirDetectionEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterAirDetectionEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PumpConfigurationAndControlClusterTurbineOperationEvent {

  public PumpConfigurationAndControlClusterTurbineOperationEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static PumpConfigurationAndControlClusterTurbineOperationEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new PumpConfigurationAndControlClusterTurbineOperationEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PumpConfigurationAndControlClusterTurbineOperationEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThermostatClusterSystemModeChangeEvent {
  public Optional<Integer> previousSystemMode;
  public Integer currentSystemMode;
  private static final long PREVIOUS_SYSTEM_MODE_ID = 0L;
  private static final long CURRENT_SYSTEM_MODE_ID = 1L;

  public ThermostatClusterSystemModeChangeEvent(
    Optional<Integer> previousSystemMode,
    Integer currentSystemMode
  ) {
    this.previousSystemMode = previousSystemMode;
    this.currentSystemMode = currentSystemMode;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_SYSTEM_MODE_ID, previousSystemMode.<BaseTLVType>map((nonOptionalpreviousSystemMode) -> new UIntType(nonOptionalpreviousSystemMode)).orElse(new EmptyType())));
    values.add(new StructElement(CURRENT_SYSTEM_MODE_ID, new UIntType(currentSystemMode)));

    return new StructType(values);
  }

  public static ThermostatClusterSystemModeChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<Integer> previousSystemMode = Optional.empty();
    Integer currentSystemMode = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_SYSTEM_MODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          previousSystemMode = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == CURRENT_SYSTEM_MODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          currentSystemMode = castingValue.value(Integer.class);
        }
      }
    }
    return new ThermostatClusterSystemModeChangeEvent(
      previousSystemMode,
      currentSystemMode
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThermostatClusterSystemModeChangeEvent {\n");
    output.append("\tpreviousSystemMode: ");
    output.append(previousSystemMode);
    output.append("\n");
    output.append("\tcurrentSystemMode: ");
    output.append(currentSystemMode);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThermostatClusterLocalTemperatureChangeEvent {
  public @Nullable Integer currentLocalTemperature;
  private static final long CURRENT_LOCAL_TEMPERATURE_ID = 0L;

  public ThermostatClusterLocalTemperatureChangeEvent(
    @Nullable Integer currentLocalTemperature
  ) {
    this.currentLocalTemperature = currentLocalTemperature;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_LOCAL_TEMPERATURE_ID, currentLocalTemperature != null ? new IntType(currentLocalTemperature) : new NullType()));

    return new StructType(values);
  }

  public static ThermostatClusterLocalTemperatureChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    @Nullable Integer currentLocalTemperature = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_LOCAL_TEMPERATURE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          currentLocalTemperature = castingValue.value(Integer.class);
        }
      }
    }
    return new ThermostatClusterLocalTemperatureChangeEvent(
      currentLocalTemperature
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThermostatClusterLocalTemperatureChangeEvent {\n");
    output.append("\tcurrentLocalTemperature: ");
    output.append(currentLocalTemperature);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThermostatClusterOccupancyChangeEvent {
  public Optional<Integer> previousOccupancy;
  public Integer currentOccupancy;
  private static final long PREVIOUS_OCCUPANCY_ID = 0L;
  private static final long CURRENT_OCCUPANCY_ID = 1L;

  public ThermostatClusterOccupancyChangeEvent(
    Optional<Integer> previousOccupancy,
    Integer currentOccupancy
  ) {
    this.previousOccupancy = previousOccupancy;
    this.currentOccupancy = currentOccupancy;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_OCCUPANCY_ID, previousOccupancy.<BaseTLVType>map((nonOptionalpreviousOccupancy) -> new UIntType(nonOptionalpreviousOccupancy)).orElse(new EmptyType())));
    values.add(new StructElement(CURRENT_OCCUPANCY_ID, new UIntType(currentOccupancy)));

    return new StructType(values);
  }

  public static ThermostatClusterOccupancyChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<Integer> previousOccupancy = Optional.empty();
    Integer currentOccupancy = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_OCCUPANCY_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          previousOccupancy = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == CURRENT_OCCUPANCY_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          currentOccupancy = castingValue.value(Integer.class);
        }
      }
    }
    return new ThermostatClusterOccupancyChangeEvent(
      previousOccupancy,
      currentOccupancy
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThermostatClusterOccupancyChangeEvent {\n");
    output.append("\tpreviousOccupancy: ");
    output.append(previousOccupancy);
    output.append("\n");
    output.append("\tcurrentOccupancy: ");
    output.append(currentOccupancy);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThermostatClusterSetpointChangeEvent {
  public Integer systemMode;
  public Optional<Integer> occupancy;
  public Optional<Integer> previousSetpoint;
  public Integer currentSetpoint;
  private static final long SYSTEM_MODE_ID = 0L;
  private static final long OCCUPANCY_ID = 1L;
  private static final long PREVIOUS_SETPOINT_ID = 2L;
  private static final long CURRENT_SETPOINT_ID = 3L;

  public ThermostatClusterSetpointChangeEvent(
    Integer systemMode,
    Optional<Integer> occupancy,
    Optional<Integer> previousSetpoint,
    Integer currentSetpoint
  ) {
    this.systemMode = systemMode;
    this.occupancy = occupancy;
    this.previousSetpoint = previousSetpoint;
    this.currentSetpoint = currentSetpoint;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SYSTEM_MODE_ID, new UIntType(systemMode)));
    values.add(new StructElement(OCCUPANCY_ID, occupancy.<BaseTLVType>map((nonOptionaloccupancy) -> new UIntType(nonOptionaloccupancy)).orElse(new EmptyType())));
    values.add(new StructElement(PREVIOUS_SETPOINT_ID, previousSetpoint.<BaseTLVType>map((nonOptionalpreviousSetpoint) -> new IntType(nonOptionalpreviousSetpoint)).orElse(new EmptyType())));
    values.add(new StructElement(CURRENT_SETPOINT_ID, new IntType(currentSetpoint)));

    return new StructType(values);
  }

  public static ThermostatClusterSetpointChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer systemMode = null;
    Optional<Integer> occupancy = Optional.empty();
    Optional<Integer> previousSetpoint = Optional.empty();
    Integer currentSetpoint = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SYSTEM_MODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          systemMode = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == OCCUPANCY_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          occupancy = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == PREVIOUS_SETPOINT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          previousSetpoint = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == CURRENT_SETPOINT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Int) {
          IntType castingValue = element.value(IntType.class);
          currentSetpoint = castingValue.value(Integer.class);
        }
      }
    }
    return new ThermostatClusterSetpointChangeEvent(
      systemMode,
      occupancy,
      previousSetpoint,
      currentSetpoint
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThermostatClusterSetpointChangeEvent {\n");
    output.append("\tsystemMode: ");
    output.append(systemMode);
    output.append("\n");
    output.append("\toccupancy: ");
    output.append(occupancy);
    output.append("\n");
    output.append("\tpreviousSetpoint: ");
    output.append(previousSetpoint);
    output.append("\n");
    output.append("\tcurrentSetpoint: ");
    output.append(currentSetpoint);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThermostatClusterRunningStateChangeEvent {
  public Optional<Integer> previousRunningState;
  public Integer currentRunningState;
  private static final long PREVIOUS_RUNNING_STATE_ID = 0L;
  private static final long CURRENT_RUNNING_STATE_ID = 1L;

  public ThermostatClusterRunningStateChangeEvent(
    Optional<Integer> previousRunningState,
    Integer currentRunningState
  ) {
    this.previousRunningState = previousRunningState;
    this.currentRunningState = currentRunningState;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_RUNNING_STATE_ID, previousRunningState.<BaseTLVType>map((nonOptionalpreviousRunningState) -> new UIntType(nonOptionalpreviousRunningState)).orElse(new EmptyType())));
    values.add(new StructElement(CURRENT_RUNNING_STATE_ID, new UIntType(currentRunningState)));

    return new StructType(values);
  }

  public static ThermostatClusterRunningStateChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<Integer> previousRunningState = Optional.empty();
    Integer currentRunningState = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_RUNNING_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          previousRunningState = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == CURRENT_RUNNING_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          currentRunningState = castingValue.value(Integer.class);
        }
      }
    }
    return new ThermostatClusterRunningStateChangeEvent(
      previousRunningState,
      currentRunningState
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThermostatClusterRunningStateChangeEvent {\n");
    output.append("\tpreviousRunningState: ");
    output.append(previousRunningState);
    output.append("\n");
    output.append("\tcurrentRunningState: ");
    output.append(currentRunningState);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThermostatClusterRunningModeChangeEvent {
  public Optional<Integer> previousRunningMode;
  public Integer currentRunningMode;
  private static final long PREVIOUS_RUNNING_MODE_ID = 0L;
  private static final long CURRENT_RUNNING_MODE_ID = 1L;

  public ThermostatClusterRunningModeChangeEvent(
    Optional<Integer> previousRunningMode,
    Integer currentRunningMode
  ) {
    this.previousRunningMode = previousRunningMode;
    this.currentRunningMode = currentRunningMode;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_RUNNING_MODE_ID, previousRunningMode.<BaseTLVType>map((nonOptionalpreviousRunningMode) -> new UIntType(nonOptionalpreviousRunningMode)).orElse(new EmptyType())));
    values.add(new StructElement(CURRENT_RUNNING_MODE_ID, new UIntType(currentRunningMode)));

    return new StructType(values);
  }

  public static ThermostatClusterRunningModeChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<Integer> previousRunningMode = Optional.empty();
    Integer currentRunningMode = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_RUNNING_MODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          previousRunningMode = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == CURRENT_RUNNING_MODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          currentRunningMode = castingValue.value(Integer.class);
        }
      }
    }
    return new ThermostatClusterRunningModeChangeEvent(
      previousRunningMode,
      currentRunningMode
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThermostatClusterRunningModeChangeEvent {\n");
    output.append("\tpreviousRunningMode: ");
    output.append(previousRunningMode);
    output.append("\n");
    output.append("\tcurrentRunningMode: ");
    output.append(currentRunningMode);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThermostatClusterActiveScheduleChangeEvent {
  public @Nullable Optional<byte[]> previousScheduleHandle;
  public @Nullable byte[] currentScheduleHandle;
  private static final long PREVIOUS_SCHEDULE_HANDLE_ID = 0L;
  private static final long CURRENT_SCHEDULE_HANDLE_ID = 1L;

  public ThermostatClusterActiveScheduleChangeEvent(
    @Nullable Optional<byte[]> previousScheduleHandle,
    @Nullable byte[] currentScheduleHandle
  ) {
    this.previousScheduleHandle = previousScheduleHandle;
    this.currentScheduleHandle = currentScheduleHandle;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_SCHEDULE_HANDLE_ID, previousScheduleHandle != null ? previousScheduleHandle.<BaseTLVType>map((nonOptionalpreviousScheduleHandle) -> new ByteArrayType(nonOptionalpreviousScheduleHandle)).orElse(new EmptyType()) : new NullType()));
    values.add(new StructElement(CURRENT_SCHEDULE_HANDLE_ID, currentScheduleHandle != null ? new ByteArrayType(currentScheduleHandle) : new NullType()));

    return new StructType(values);
  }

  public static ThermostatClusterActiveScheduleChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    @Nullable Optional<byte[]> previousScheduleHandle = null;
    @Nullable byte[] currentScheduleHandle = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_SCHEDULE_HANDLE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          previousScheduleHandle = Optional.of(castingValue.value(byte[].class));
        }
      } else if (element.contextTagNum() == CURRENT_SCHEDULE_HANDLE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          currentScheduleHandle = castingValue.value(byte[].class);
        }
      }
    }
    return new ThermostatClusterActiveScheduleChangeEvent(
      previousScheduleHandle,
      currentScheduleHandle
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThermostatClusterActiveScheduleChangeEvent {\n");
    output.append("\tpreviousScheduleHandle: ");
    output.append(previousScheduleHandle.isPresent() ? Arrays.toString(previousScheduleHandle.get()) : "");
    output.append("\n");
    output.append("\tcurrentScheduleHandle: ");
    output.append(Arrays.toString(currentScheduleHandle));
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ThermostatClusterActivePresetChangeEvent {
  public @Nullable Optional<byte[]> previousPresetHandle;
  public @Nullable byte[] currentPresetHandle;
  private static final long PREVIOUS_PRESET_HANDLE_ID = 0L;
  private static final long CURRENT_PRESET_HANDLE_ID = 1L;

  public ThermostatClusterActivePresetChangeEvent(
    @Nullable Optional<byte[]> previousPresetHandle,
    @Nullable byte[] currentPresetHandle
  ) {
    this.previousPresetHandle = previousPresetHandle;
    this.currentPresetHandle = currentPresetHandle;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(PREVIOUS_PRESET_HANDLE_ID, previousPresetHandle != null ? previousPresetHandle.<BaseTLVType>map((nonOptionalpreviousPresetHandle) -> new ByteArrayType(nonOptionalpreviousPresetHandle)).orElse(new EmptyType()) : new NullType()));
    values.add(new StructElement(CURRENT_PRESET_HANDLE_ID, currentPresetHandle != null ? new ByteArrayType(currentPresetHandle) : new NullType()));

    return new StructType(values);
  }

  public static ThermostatClusterActivePresetChangeEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    @Nullable Optional<byte[]> previousPresetHandle = null;
    @Nullable byte[] currentPresetHandle = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == PREVIOUS_PRESET_HANDLE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          previousPresetHandle = Optional.of(castingValue.value(byte[].class));
        }
      } else if (element.contextTagNum() == CURRENT_PRESET_HANDLE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          currentPresetHandle = castingValue.value(byte[].class);
        }
      }
    }
    return new ThermostatClusterActivePresetChangeEvent(
      previousPresetHandle,
      currentPresetHandle
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ThermostatClusterActivePresetChangeEvent {\n");
    output.append("\tpreviousPresetHandle: ");
    output.append(previousPresetHandle.isPresent() ? Arrays.toString(previousPresetHandle.get()) : "");
    output.append("\n");
    output.append("\tcurrentPresetHandle: ");
    output.append(Arrays.toString(currentPresetHandle));
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class OccupancySensingClusterOccupancyChangedEvent {
  public Integer occupancy;
  private static final long OCCUPANCY_ID = 0L;

  public OccupancySensingClusterOccupancyChangedEvent(
    Integer occupancy
  ) {
    this.occupancy = occupancy;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(OCCUPANCY_ID, new UIntType(occupancy)));

    return new StructType(values);
  }

  public static OccupancySensingClusterOccupancyChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer occupancy = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == OCCUPANCY_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          occupancy = castingValue.value(Integer.class);
        }
      }
    }
    return new OccupancySensingClusterOccupancyChangedEvent(
      occupancy
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("OccupancySensingClusterOccupancyChangedEvent {\n");
    output.append("\toccupancy: ");
    output.append(occupancy);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AmbientContextSensingClusterAmbientContextDetectStartedEvent {
  public Optional<ChipStructs.AmbientContextSensingClusterAmbientContextTypeStruct> ambientContextDetected;
  public Optional<Boolean> objectCountThresholdReached;
  public Optional<Integer> objectCount;
  private static final long AMBIENT_CONTEXT_DETECTED_ID = 0L;
  private static final long OBJECT_COUNT_THRESHOLD_REACHED_ID = 1L;
  private static final long OBJECT_COUNT_ID = 2L;

  public AmbientContextSensingClusterAmbientContextDetectStartedEvent(
    Optional<ChipStructs.AmbientContextSensingClusterAmbientContextTypeStruct> ambientContextDetected,
    Optional<Boolean> objectCountThresholdReached,
    Optional<Integer> objectCount
  ) {
    this.ambientContextDetected = ambientContextDetected;
    this.objectCountThresholdReached = objectCountThresholdReached;
    this.objectCount = objectCount;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(AMBIENT_CONTEXT_DETECTED_ID, ambientContextDetected.<BaseTLVType>map((nonOptionalambientContextDetected) -> nonOptionalambientContextDetected.encodeTlv()).orElse(new EmptyType())));
    values.add(new StructElement(OBJECT_COUNT_THRESHOLD_REACHED_ID, objectCountThresholdReached.<BaseTLVType>map((nonOptionalobjectCountThresholdReached) -> new BooleanType(nonOptionalobjectCountThresholdReached)).orElse(new EmptyType())));
    values.add(new StructElement(OBJECT_COUNT_ID, objectCount.<BaseTLVType>map((nonOptionalobjectCount) -> new UIntType(nonOptionalobjectCount)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static AmbientContextSensingClusterAmbientContextDetectStartedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<ChipStructs.AmbientContextSensingClusterAmbientContextTypeStruct> ambientContextDetected = Optional.empty();
    Optional<Boolean> objectCountThresholdReached = Optional.empty();
    Optional<Integer> objectCount = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == AMBIENT_CONTEXT_DETECTED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          ambientContextDetected = Optional.of(ChipStructs.AmbientContextSensingClusterAmbientContextTypeStruct.decodeTlv(castingValue));
        }
      } else if (element.contextTagNum() == OBJECT_COUNT_THRESHOLD_REACHED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          objectCountThresholdReached = Optional.of(castingValue.value(Boolean.class));
        }
      } else if (element.contextTagNum() == OBJECT_COUNT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          objectCount = Optional.of(castingValue.value(Integer.class));
        }
      }
    }
    return new AmbientContextSensingClusterAmbientContextDetectStartedEvent(
      ambientContextDetected,
      objectCountThresholdReached,
      objectCount
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AmbientContextSensingClusterAmbientContextDetectStartedEvent {\n");
    output.append("\tambientContextDetected: ");
    output.append(ambientContextDetected);
    output.append("\n");
    output.append("\tobjectCountThresholdReached: ");
    output.append(objectCountThresholdReached);
    output.append("\n");
    output.append("\tobjectCount: ");
    output.append(objectCount);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AmbientContextSensingClusterAmbientContextDetectEndedEvent {
  public Optional<Long> eventStartTimePos;
  public Optional<Long> eventStartTimeSys;
  private static final long EVENT_START_TIME_POS_ID = 0L;
  private static final long EVENT_START_TIME_SYS_ID = 1L;

  public AmbientContextSensingClusterAmbientContextDetectEndedEvent(
    Optional<Long> eventStartTimePos,
    Optional<Long> eventStartTimeSys
  ) {
    this.eventStartTimePos = eventStartTimePos;
    this.eventStartTimeSys = eventStartTimeSys;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(EVENT_START_TIME_POS_ID, eventStartTimePos.<BaseTLVType>map((nonOptionaleventStartTimePos) -> new UIntType(nonOptionaleventStartTimePos)).orElse(new EmptyType())));
    values.add(new StructElement(EVENT_START_TIME_SYS_ID, eventStartTimeSys.<BaseTLVType>map((nonOptionaleventStartTimeSys) -> new UIntType(nonOptionaleventStartTimeSys)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static AmbientContextSensingClusterAmbientContextDetectEndedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<Long> eventStartTimePos = Optional.empty();
    Optional<Long> eventStartTimeSys = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == EVENT_START_TIME_POS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          eventStartTimePos = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == EVENT_START_TIME_SYS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          eventStartTimeSys = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new AmbientContextSensingClusterAmbientContextDetectEndedEvent(
      eventStartTimePos,
      eventStartTimeSys
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AmbientContextSensingClusterAmbientContextDetectEndedEvent {\n");
    output.append("\teventStartTimePos: ");
    output.append(eventStartTimePos);
    output.append("\n");
    output.append("\teventStartTimeSys: ");
    output.append(eventStartTimeSys);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AmbientSensingUnionClusterUnionContributorAddedEvent {
  public ArrayList<ChipStructs.AmbientSensingUnionClusterUnionContributorStruct> addedContributor;
  public Integer fabricIndex;
  private static final long ADDED_CONTRIBUTOR_ID = 0L;
  private static final long FABRIC_INDEX_ID = 254L;

  public AmbientSensingUnionClusterUnionContributorAddedEvent(
    ArrayList<ChipStructs.AmbientSensingUnionClusterUnionContributorStruct> addedContributor,
    Integer fabricIndex
  ) {
    this.addedContributor = addedContributor;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ADDED_CONTRIBUTOR_ID, ArrayType.generateArrayType(addedContributor, (elementaddedContributor) -> elementaddedContributor.encodeTlv())));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static AmbientSensingUnionClusterUnionContributorAddedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<ChipStructs.AmbientSensingUnionClusterUnionContributorStruct> addedContributor = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ADDED_CONTRIBUTOR_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          addedContributor = castingValue.map((elementcastingValue) -> ChipStructs.AmbientSensingUnionClusterUnionContributorStruct.decodeTlv(elementcastingValue));
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new AmbientSensingUnionClusterUnionContributorAddedEvent(
      addedContributor,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AmbientSensingUnionClusterUnionContributorAddedEvent {\n");
    output.append("\taddedContributor: ");
    output.append(addedContributor);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AmbientSensingUnionClusterUnionContributorRemovedEvent {
  public ArrayList<ChipStructs.AmbientSensingUnionClusterUnionContributorStruct> removedContributor;
  public Integer fabricIndex;
  private static final long REMOVED_CONTRIBUTOR_ID = 0L;
  private static final long FABRIC_INDEX_ID = 254L;

  public AmbientSensingUnionClusterUnionContributorRemovedEvent(
    ArrayList<ChipStructs.AmbientSensingUnionClusterUnionContributorStruct> removedContributor,
    Integer fabricIndex
  ) {
    this.removedContributor = removedContributor;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(REMOVED_CONTRIBUTOR_ID, ArrayType.generateArrayType(removedContributor, (elementremovedContributor) -> elementremovedContributor.encodeTlv())));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static AmbientSensingUnionClusterUnionContributorRemovedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<ChipStructs.AmbientSensingUnionClusterUnionContributorStruct> removedContributor = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == REMOVED_CONTRIBUTOR_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          removedContributor = castingValue.map((elementcastingValue) -> ChipStructs.AmbientSensingUnionClusterUnionContributorStruct.decodeTlv(elementcastingValue));
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new AmbientSensingUnionClusterUnionContributorRemovedEvent(
      removedContributor,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AmbientSensingUnionClusterUnionContributorRemovedEvent {\n");
    output.append("\tremovedContributor: ");
    output.append(removedContributor);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AmbientSensingUnionClusterUnionContributorStatusChangedEvent {
  public ArrayList<ChipStructs.AmbientSensingUnionClusterContributorStatusChangeStruct> contributorStatusChange;
  public Integer fabricIndex;
  private static final long CONTRIBUTOR_STATUS_CHANGE_ID = 0L;
  private static final long FABRIC_INDEX_ID = 254L;

  public AmbientSensingUnionClusterUnionContributorStatusChangedEvent(
    ArrayList<ChipStructs.AmbientSensingUnionClusterContributorStatusChangeStruct> contributorStatusChange,
    Integer fabricIndex
  ) {
    this.contributorStatusChange = contributorStatusChange;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CONTRIBUTOR_STATUS_CHANGE_ID, ArrayType.generateArrayType(contributorStatusChange, (elementcontributorStatusChange) -> elementcontributorStatusChange.encodeTlv())));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static AmbientSensingUnionClusterUnionContributorStatusChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<ChipStructs.AmbientSensingUnionClusterContributorStatusChangeStruct> contributorStatusChange = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CONTRIBUTOR_STATUS_CHANGE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          contributorStatusChange = castingValue.map((elementcastingValue) -> ChipStructs.AmbientSensingUnionClusterContributorStatusChangeStruct.decodeTlv(elementcastingValue));
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new AmbientSensingUnionClusterUnionContributorStatusChangedEvent(
      contributorStatusChange,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AmbientSensingUnionClusterUnionContributorStatusChangedEvent {\n");
    output.append("\tcontributorStatusChange: ");
    output.append(contributorStatusChange);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ProximityRangingClusterRangingResultEvent {
  public Integer sessionID;
  public ChipStructs.ProximityRangingClusterRangingMeasurementDataStruct rangingResultData;
  private static final long SESSION_ID_ID = 0L;
  private static final long RANGING_RESULT_DATA_ID = 1L;

  public ProximityRangingClusterRangingResultEvent(
    Integer sessionID,
    ChipStructs.ProximityRangingClusterRangingMeasurementDataStruct rangingResultData
  ) {
    this.sessionID = sessionID;
    this.rangingResultData = rangingResultData;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, new UIntType(sessionID)));
    values.add(new StructElement(RANGING_RESULT_DATA_ID, rangingResultData.encodeTlv()));

    return new StructType(values);
  }

  public static ProximityRangingClusterRangingResultEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer sessionID = null;
    ChipStructs.ProximityRangingClusterRangingMeasurementDataStruct rangingResultData = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == RANGING_RESULT_DATA_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          rangingResultData = ChipStructs.ProximityRangingClusterRangingMeasurementDataStruct.decodeTlv(castingValue);
        }
      }
    }
    return new ProximityRangingClusterRangingResultEvent(
      sessionID,
      rangingResultData
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ProximityRangingClusterRangingResultEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("\trangingResultData: ");
    output.append(rangingResultData);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ProximityRangingClusterRangingSessionStatusEvent {
  public Integer sessionID;
  public Integer status;
  private static final long SESSION_ID_ID = 0L;
  private static final long STATUS_ID = 1L;

  public ProximityRangingClusterRangingSessionStatusEvent(
    Integer sessionID,
    Integer status
  ) {
    this.sessionID = sessionID;
    this.status = status;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, new UIntType(sessionID)));
    values.add(new StructElement(STATUS_ID, new UIntType(status)));

    return new StructType(values);
  }

  public static ProximityRangingClusterRangingSessionStatusEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer sessionID = null;
    Integer status = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == STATUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          status = castingValue.value(Integer.class);
        }
      }
    }
    return new ProximityRangingClusterRangingSessionStatusEvent(
      sessionID,
      status
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ProximityRangingClusterRangingSessionStatusEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("\tstatus: ");
    output.append(status);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class TargetNavigatorClusterTargetUpdatedEvent {
  public ArrayList<ChipStructs.TargetNavigatorClusterTargetInfoStruct> targetList;
  public Integer currentTarget;
  public byte[] data;
  private static final long TARGET_LIST_ID = 0L;
  private static final long CURRENT_TARGET_ID = 1L;
  private static final long DATA_ID = 2L;

  public TargetNavigatorClusterTargetUpdatedEvent(
    ArrayList<ChipStructs.TargetNavigatorClusterTargetInfoStruct> targetList,
    Integer currentTarget,
    byte[] data
  ) {
    this.targetList = targetList;
    this.currentTarget = currentTarget;
    this.data = data;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(TARGET_LIST_ID, ArrayType.generateArrayType(targetList, (elementtargetList) -> elementtargetList.encodeTlv())));
    values.add(new StructElement(CURRENT_TARGET_ID, new UIntType(currentTarget)));
    values.add(new StructElement(DATA_ID, new ByteArrayType(data)));

    return new StructType(values);
  }

  public static TargetNavigatorClusterTargetUpdatedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    ArrayList<ChipStructs.TargetNavigatorClusterTargetInfoStruct> targetList = null;
    Integer currentTarget = null;
    byte[] data = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == TARGET_LIST_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          targetList = castingValue.map((elementcastingValue) -> ChipStructs.TargetNavigatorClusterTargetInfoStruct.decodeTlv(elementcastingValue));
        }
      } else if (element.contextTagNum() == CURRENT_TARGET_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          currentTarget = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == DATA_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          data = castingValue.value(byte[].class);
        }
      }
    }
    return new TargetNavigatorClusterTargetUpdatedEvent(
      targetList,
      currentTarget,
      data
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("TargetNavigatorClusterTargetUpdatedEvent {\n");
    output.append("\ttargetList: ");
    output.append(targetList);
    output.append("\n");
    output.append("\tcurrentTarget: ");
    output.append(currentTarget);
    output.append("\n");
    output.append("\tdata: ");
    output.append(Arrays.toString(data));
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class MediaPlaybackClusterStateChangedEvent {
  public Integer currentState;
  public Long startTime;
  public Long duration;
  public ChipStructs.MediaPlaybackClusterPlaybackPositionStruct sampledPosition;
  public Float playbackSpeed;
  public Long seekRangeEnd;
  public Long seekRangeStart;
  public Optional<byte[]> data;
  public Boolean audioAdvanceUnmuted;
  private static final long CURRENT_STATE_ID = 0L;
  private static final long START_TIME_ID = 1L;
  private static final long DURATION_ID = 2L;
  private static final long SAMPLED_POSITION_ID = 3L;
  private static final long PLAYBACK_SPEED_ID = 4L;
  private static final long SEEK_RANGE_END_ID = 5L;
  private static final long SEEK_RANGE_START_ID = 6L;
  private static final long DATA_ID = 7L;
  private static final long AUDIO_ADVANCE_UNMUTED_ID = 8L;

  public MediaPlaybackClusterStateChangedEvent(
    Integer currentState,
    Long startTime,
    Long duration,
    ChipStructs.MediaPlaybackClusterPlaybackPositionStruct sampledPosition,
    Float playbackSpeed,
    Long seekRangeEnd,
    Long seekRangeStart,
    Optional<byte[]> data,
    Boolean audioAdvanceUnmuted
  ) {
    this.currentState = currentState;
    this.startTime = startTime;
    this.duration = duration;
    this.sampledPosition = sampledPosition;
    this.playbackSpeed = playbackSpeed;
    this.seekRangeEnd = seekRangeEnd;
    this.seekRangeStart = seekRangeStart;
    this.data = data;
    this.audioAdvanceUnmuted = audioAdvanceUnmuted;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CURRENT_STATE_ID, new UIntType(currentState)));
    values.add(new StructElement(START_TIME_ID, new UIntType(startTime)));
    values.add(new StructElement(DURATION_ID, new UIntType(duration)));
    values.add(new StructElement(SAMPLED_POSITION_ID, sampledPosition.encodeTlv()));
    values.add(new StructElement(PLAYBACK_SPEED_ID, new FloatType(playbackSpeed)));
    values.add(new StructElement(SEEK_RANGE_END_ID, new UIntType(seekRangeEnd)));
    values.add(new StructElement(SEEK_RANGE_START_ID, new UIntType(seekRangeStart)));
    values.add(new StructElement(DATA_ID, data.<BaseTLVType>map((nonOptionaldata) -> new ByteArrayType(nonOptionaldata)).orElse(new EmptyType())));
    values.add(new StructElement(AUDIO_ADVANCE_UNMUTED_ID, new BooleanType(audioAdvanceUnmuted)));

    return new StructType(values);
  }

  public static MediaPlaybackClusterStateChangedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer currentState = null;
    Long startTime = null;
    Long duration = null;
    ChipStructs.MediaPlaybackClusterPlaybackPositionStruct sampledPosition = null;
    Float playbackSpeed = null;
    Long seekRangeEnd = null;
    Long seekRangeStart = null;
    Optional<byte[]> data = Optional.empty();
    Boolean audioAdvanceUnmuted = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CURRENT_STATE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          currentState = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == START_TIME_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          startTime = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == DURATION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          duration = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == SAMPLED_POSITION_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          sampledPosition = ChipStructs.MediaPlaybackClusterPlaybackPositionStruct.decodeTlv(castingValue);
        }
      } else if (element.contextTagNum() == PLAYBACK_SPEED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Float) {
          FloatType castingValue = element.value(FloatType.class);
          playbackSpeed = castingValue.value(Float.class);
        }
      } else if (element.contextTagNum() == SEEK_RANGE_END_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          seekRangeEnd = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == SEEK_RANGE_START_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          seekRangeStart = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == DATA_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.ByteArray) {
          ByteArrayType castingValue = element.value(ByteArrayType.class);
          data = Optional.of(castingValue.value(byte[].class));
        }
      } else if (element.contextTagNum() == AUDIO_ADVANCE_UNMUTED_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          audioAdvanceUnmuted = castingValue.value(Boolean.class);
        }
      }
    }
    return new MediaPlaybackClusterStateChangedEvent(
      currentState,
      startTime,
      duration,
      sampledPosition,
      playbackSpeed,
      seekRangeEnd,
      seekRangeStart,
      data,
      audioAdvanceUnmuted
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("MediaPlaybackClusterStateChangedEvent {\n");
    output.append("\tcurrentState: ");
    output.append(currentState);
    output.append("\n");
    output.append("\tstartTime: ");
    output.append(startTime);
    output.append("\n");
    output.append("\tduration: ");
    output.append(duration);
    output.append("\n");
    output.append("\tsampledPosition: ");
    output.append(sampledPosition);
    output.append("\n");
    output.append("\tplaybackSpeed: ");
    output.append(playbackSpeed);
    output.append("\n");
    output.append("\tseekRangeEnd: ");
    output.append(seekRangeEnd);
    output.append("\n");
    output.append("\tseekRangeStart: ");
    output.append(seekRangeStart);
    output.append("\n");
    output.append("\tdata: ");
    output.append(data.isPresent() ? Arrays.toString(data.get()) : "");
    output.append("\n");
    output.append("\taudioAdvanceUnmuted: ");
    output.append(audioAdvanceUnmuted);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ContentLauncherClusterContentReplicationEvent {
  public Integer status;
  private static final long STATUS_ID = 0L;

  public ContentLauncherClusterContentReplicationEvent(
    Integer status
  ) {
    this.status = status;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(STATUS_ID, new UIntType(status)));

    return new StructType(values);
  }

  public static ContentLauncherClusterContentReplicationEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer status = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == STATUS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          status = castingValue.value(Integer.class);
        }
      }
    }
    return new ContentLauncherClusterContentReplicationEvent(
      status
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ContentLauncherClusterContentReplicationEvent {\n");
    output.append("\tstatus: ");
    output.append(status);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AccountLoginClusterLoggedOutEvent {
  public Optional<Long> node;
  public Integer fabricIndex;
  private static final long NODE_ID = 0L;
  private static final long FABRIC_INDEX_ID = 254L;

  public AccountLoginClusterLoggedOutEvent(
    Optional<Long> node,
    Integer fabricIndex
  ) {
    this.node = node;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(NODE_ID, node.<BaseTLVType>map((nonOptionalnode) -> new UIntType(nonOptionalnode)).orElse(new EmptyType())));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static AccountLoginClusterLoggedOutEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Optional<Long> node = Optional.empty();
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == NODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          node = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new AccountLoginClusterLoggedOutEvent(
      node,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AccountLoginClusterLoggedOutEvent {\n");
    output.append("\tnode: ");
    output.append(node);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ContentControlClusterRemainingScreenTimeExpiredEvent {

  public ContentControlClusterRemainingScreenTimeExpiredEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static ContentControlClusterRemainingScreenTimeExpiredEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new ContentControlClusterRemainingScreenTimeExpiredEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ContentControlClusterRemainingScreenTimeExpiredEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ContentControlClusterEnteringBlockContentTimeWindowEvent {

  public ContentControlClusterEnteringBlockContentTimeWindowEvent(
  ) {
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();

    return new StructType(values);
  }

  public static ContentControlClusterEnteringBlockContentTimeWindowEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    return new ContentControlClusterEnteringBlockContentTimeWindowEvent(
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ContentControlClusterEnteringBlockContentTimeWindowEvent {\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class MediaFileManagementClusterSharedFilesAddedEvent {
  public Integer requestID;
  public Integer responseID;
  private static final long REQUEST_ID_ID = 0L;
  private static final long RESPONSE_ID_ID = 1L;

  public MediaFileManagementClusterSharedFilesAddedEvent(
    Integer requestID,
    Integer responseID
  ) {
    this.requestID = requestID;
    this.responseID = responseID;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(REQUEST_ID_ID, new UIntType(requestID)));
    values.add(new StructElement(RESPONSE_ID_ID, new UIntType(responseID)));

    return new StructType(values);
  }

  public static MediaFileManagementClusterSharedFilesAddedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer requestID = null;
    Integer responseID = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == REQUEST_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          requestID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == RESPONSE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          responseID = castingValue.value(Integer.class);
        }
      }
    }
    return new MediaFileManagementClusterSharedFilesAddedEvent(
      requestID,
      responseID
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("MediaFileManagementClusterSharedFilesAddedEvent {\n");
    output.append("\trequestID: ");
    output.append(requestID);
    output.append("\n");
    output.append("\tresponseID: ");
    output.append(responseID);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ZoneManagementClusterZoneTriggeredEvent {
  public Integer zone;
  public Integer reason;
  public Optional<Long> nodeID;
  public Optional<Integer> endpointID;
  private static final long ZONE_ID = 0L;
  private static final long REASON_ID = 1L;
  private static final long NODE_ID_ID = 2L;
  private static final long ENDPOINT_ID_ID = 3L;

  public ZoneManagementClusterZoneTriggeredEvent(
    Integer zone,
    Integer reason,
    Optional<Long> nodeID,
    Optional<Integer> endpointID
  ) {
    this.zone = zone;
    this.reason = reason;
    this.nodeID = nodeID;
    this.endpointID = endpointID;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ZONE_ID, new UIntType(zone)));
    values.add(new StructElement(REASON_ID, new UIntType(reason)));
    values.add(new StructElement(NODE_ID_ID, nodeID.<BaseTLVType>map((nonOptionalnodeID) -> new UIntType(nonOptionalnodeID)).orElse(new EmptyType())));
    values.add(new StructElement(ENDPOINT_ID_ID, endpointID.<BaseTLVType>map((nonOptionalendpointID) -> new UIntType(nonOptionalendpointID)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static ZoneManagementClusterZoneTriggeredEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer zone = null;
    Integer reason = null;
    Optional<Long> nodeID = Optional.empty();
    Optional<Integer> endpointID = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ZONE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          zone = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == REASON_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          reason = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == NODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          nodeID = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == ENDPOINT_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          endpointID = Optional.of(castingValue.value(Integer.class));
        }
      }
    }
    return new ZoneManagementClusterZoneTriggeredEvent(
      zone,
      reason,
      nodeID,
      endpointID
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ZoneManagementClusterZoneTriggeredEvent {\n");
    output.append("\tzone: ");
    output.append(zone);
    output.append("\n");
    output.append("\treason: ");
    output.append(reason);
    output.append("\n");
    output.append("\tnodeID: ");
    output.append(nodeID);
    output.append("\n");
    output.append("\tendpointID: ");
    output.append(endpointID);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ZoneManagementClusterZoneStoppedEvent {
  public Integer zone;
  public Integer reason;
  public Optional<Long> nodeID;
  public Optional<Integer> endpointID;
  private static final long ZONE_ID = 0L;
  private static final long REASON_ID = 1L;
  private static final long NODE_ID_ID = 2L;
  private static final long ENDPOINT_ID_ID = 3L;

  public ZoneManagementClusterZoneStoppedEvent(
    Integer zone,
    Integer reason,
    Optional<Long> nodeID,
    Optional<Integer> endpointID
  ) {
    this.zone = zone;
    this.reason = reason;
    this.nodeID = nodeID;
    this.endpointID = endpointID;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ZONE_ID, new UIntType(zone)));
    values.add(new StructElement(REASON_ID, new UIntType(reason)));
    values.add(new StructElement(NODE_ID_ID, nodeID.<BaseTLVType>map((nonOptionalnodeID) -> new UIntType(nonOptionalnodeID)).orElse(new EmptyType())));
    values.add(new StructElement(ENDPOINT_ID_ID, endpointID.<BaseTLVType>map((nonOptionalendpointID) -> new UIntType(nonOptionalendpointID)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static ZoneManagementClusterZoneStoppedEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer zone = null;
    Integer reason = null;
    Optional<Long> nodeID = Optional.empty();
    Optional<Integer> endpointID = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ZONE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          zone = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == REASON_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          reason = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == NODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          nodeID = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == ENDPOINT_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          endpointID = Optional.of(castingValue.value(Integer.class));
        }
      }
    }
    return new ZoneManagementClusterZoneStoppedEvent(
      zone,
      reason,
      nodeID,
      endpointID
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ZoneManagementClusterZoneStoppedEvent {\n");
    output.append("\tzone: ");
    output.append(zone);
    output.append("\n");
    output.append("\treason: ");
    output.append(reason);
    output.append("\n");
    output.append("\tnodeID: ");
    output.append(nodeID);
    output.append("\n");
    output.append("\tendpointID: ");
    output.append(endpointID);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PushAvStreamTransportClusterPushTransportBeginEvent {
  public Integer connectionID;
  public Integer triggerType;
  public Optional<Integer> activationReason;
  public Optional<Integer> containerType;
  public Optional<Long> CMAFSessionNumber;
  private static final long CONNECTION_ID_ID = 0L;
  private static final long TRIGGER_TYPE_ID = 1L;
  private static final long ACTIVATION_REASON_ID = 2L;
  private static final long CONTAINER_TYPE_ID = 3L;
  private static final long CMAF_SESSION_NUMBER_ID = 4L;

  public PushAvStreamTransportClusterPushTransportBeginEvent(
    Integer connectionID,
    Integer triggerType,
    Optional<Integer> activationReason,
    Optional<Integer> containerType,
    Optional<Long> CMAFSessionNumber
  ) {
    this.connectionID = connectionID;
    this.triggerType = triggerType;
    this.activationReason = activationReason;
    this.containerType = containerType;
    this.CMAFSessionNumber = CMAFSessionNumber;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CONNECTION_ID_ID, new UIntType(connectionID)));
    values.add(new StructElement(TRIGGER_TYPE_ID, new UIntType(triggerType)));
    values.add(new StructElement(ACTIVATION_REASON_ID, activationReason.<BaseTLVType>map((nonOptionalactivationReason) -> new UIntType(nonOptionalactivationReason)).orElse(new EmptyType())));
    values.add(new StructElement(CONTAINER_TYPE_ID, containerType.<BaseTLVType>map((nonOptionalcontainerType) -> new UIntType(nonOptionalcontainerType)).orElse(new EmptyType())));
    values.add(new StructElement(CMAF_SESSION_NUMBER_ID, CMAFSessionNumber.<BaseTLVType>map((nonOptionalCMAFSessionNumber) -> new UIntType(nonOptionalCMAFSessionNumber)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static PushAvStreamTransportClusterPushTransportBeginEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer connectionID = null;
    Integer triggerType = null;
    Optional<Integer> activationReason = Optional.empty();
    Optional<Integer> containerType = Optional.empty();
    Optional<Long> CMAFSessionNumber = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CONNECTION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          connectionID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == TRIGGER_TYPE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          triggerType = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == ACTIVATION_REASON_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          activationReason = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == CONTAINER_TYPE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          containerType = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == CMAF_SESSION_NUMBER_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          CMAFSessionNumber = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new PushAvStreamTransportClusterPushTransportBeginEvent(
      connectionID,
      triggerType,
      activationReason,
      containerType,
      CMAFSessionNumber
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PushAvStreamTransportClusterPushTransportBeginEvent {\n");
    output.append("\tconnectionID: ");
    output.append(connectionID);
    output.append("\n");
    output.append("\ttriggerType: ");
    output.append(triggerType);
    output.append("\n");
    output.append("\tactivationReason: ");
    output.append(activationReason);
    output.append("\n");
    output.append("\tcontainerType: ");
    output.append(containerType);
    output.append("\n");
    output.append("\tCMAFSessionNumber: ");
    output.append(CMAFSessionNumber);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class PushAvStreamTransportClusterPushTransportEndEvent {
  public Integer connectionID;
  public Optional<Integer> containerType;
  public Optional<Long> CMAFSessionNumber;
  private static final long CONNECTION_ID_ID = 0L;
  private static final long CONTAINER_TYPE_ID = 1L;
  private static final long CMAF_SESSION_NUMBER_ID = 2L;

  public PushAvStreamTransportClusterPushTransportEndEvent(
    Integer connectionID,
    Optional<Integer> containerType,
    Optional<Long> CMAFSessionNumber
  ) {
    this.connectionID = connectionID;
    this.containerType = containerType;
    this.CMAFSessionNumber = CMAFSessionNumber;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CONNECTION_ID_ID, new UIntType(connectionID)));
    values.add(new StructElement(CONTAINER_TYPE_ID, containerType.<BaseTLVType>map((nonOptionalcontainerType) -> new UIntType(nonOptionalcontainerType)).orElse(new EmptyType())));
    values.add(new StructElement(CMAF_SESSION_NUMBER_ID, CMAFSessionNumber.<BaseTLVType>map((nonOptionalCMAFSessionNumber) -> new UIntType(nonOptionalCMAFSessionNumber)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static PushAvStreamTransportClusterPushTransportEndEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer connectionID = null;
    Optional<Integer> containerType = Optional.empty();
    Optional<Long> CMAFSessionNumber = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CONNECTION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          connectionID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == CONTAINER_TYPE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          containerType = Optional.of(castingValue.value(Integer.class));
        }
      } else if (element.contextTagNum() == CMAF_SESSION_NUMBER_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          CMAFSessionNumber = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new PushAvStreamTransportClusterPushTransportEndEvent(
      connectionID,
      containerType,
      CMAFSessionNumber
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("PushAvStreamTransportClusterPushTransportEndEvent {\n");
    output.append("\tconnectionID: ");
    output.append(connectionID);
    output.append("\n");
    output.append("\tcontainerType: ");
    output.append(containerType);
    output.append("\n");
    output.append("\tCMAFSessionNumber: ");
    output.append(CMAFSessionNumber);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class ChimeClusterChimeStartedPlayingEvent {
  public Integer chimeID;
  private static final long CHIME_ID_ID = 0L;

  public ChimeClusterChimeStartedPlayingEvent(
    Integer chimeID
  ) {
    this.chimeID = chimeID;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(CHIME_ID_ID, new UIntType(chimeID)));

    return new StructType(values);
  }

  public static ChimeClusterChimeStartedPlayingEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer chimeID = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == CHIME_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          chimeID = castingValue.value(Integer.class);
        }
      }
    }
    return new ChimeClusterChimeStartedPlayingEvent(
      chimeID
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("ChimeClusterChimeStartedPlayingEvent {\n");
    output.append("\tchimeID: ");
    output.append(chimeID);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AvAnalysisClusterAnalysisSessionStartEvent {
  public Integer sessionID;
  public Optional<Long> sourceNodeID;
  public @Nullable ArrayList<Integer> triggeredZones;
  private static final long SESSION_ID_ID = 0L;
  private static final long SOURCE_NODE_ID_ID = 1L;
  private static final long TRIGGERED_ZONES_ID = 2L;

  public AvAnalysisClusterAnalysisSessionStartEvent(
    Integer sessionID,
    Optional<Long> sourceNodeID,
    @Nullable ArrayList<Integer> triggeredZones
  ) {
    this.sessionID = sessionID;
    this.sourceNodeID = sourceNodeID;
    this.triggeredZones = triggeredZones;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, new UIntType(sessionID)));
    values.add(new StructElement(SOURCE_NODE_ID_ID, sourceNodeID.<BaseTLVType>map((nonOptionalsourceNodeID) -> new UIntType(nonOptionalsourceNodeID)).orElse(new EmptyType())));
    values.add(new StructElement(TRIGGERED_ZONES_ID, triggeredZones != null ? ArrayType.generateArrayType(triggeredZones, (elementtriggeredZones) -> new UIntType(elementtriggeredZones)) : new NullType()));

    return new StructType(values);
  }

  public static AvAnalysisClusterAnalysisSessionStartEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer sessionID = null;
    Optional<Long> sourceNodeID = Optional.empty();
    @Nullable ArrayList<Integer> triggeredZones = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == SOURCE_NODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sourceNodeID = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == TRIGGERED_ZONES_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          triggeredZones = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new AvAnalysisClusterAnalysisSessionStartEvent(
      sessionID,
      sourceNodeID,
      triggeredZones
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AvAnalysisClusterAnalysisSessionStartEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("\tsourceNodeID: ");
    output.append(sourceNodeID);
    output.append("\n");
    output.append("\ttriggeredZones: ");
    output.append(triggeredZones);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AvAnalysisClusterAnalysisSessionEndEvent {
  public Integer sessionID;
  public Optional<Long> sourceNodeID;
  private static final long SESSION_ID_ID = 0L;
  private static final long SOURCE_NODE_ID_ID = 1L;

  public AvAnalysisClusterAnalysisSessionEndEvent(
    Integer sessionID,
    Optional<Long> sourceNodeID
  ) {
    this.sessionID = sessionID;
    this.sourceNodeID = sourceNodeID;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, new UIntType(sessionID)));
    values.add(new StructElement(SOURCE_NODE_ID_ID, sourceNodeID.<BaseTLVType>map((nonOptionalsourceNodeID) -> new UIntType(nonOptionalsourceNodeID)).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static AvAnalysisClusterAnalysisSessionEndEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer sessionID = null;
    Optional<Long> sourceNodeID = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == SOURCE_NODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sourceNodeID = Optional.of(castingValue.value(Long.class));
        }
      }
    }
    return new AvAnalysisClusterAnalysisSessionEndEvent(
      sessionID,
      sourceNodeID
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AvAnalysisClusterAnalysisSessionEndEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("\tsourceNodeID: ");
    output.append(sourceNodeID);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class AvAnalysisClusterPerceivedContextEvent {
  public Integer sessionID;
  public Optional<Long> sourceNodeID;
  public Optional<Long> sourceStartTimestamp;
  public Optional<ArrayList<ChipStructs.AvAnalysisClusterTrackedContextStruct>> newIdentifiedContexts;
  public Optional<ArrayList<ChipStructs.AvAnalysisClusterTrackedContextStruct>> currentIdentifiedContexts;
  public Optional<ArrayList<ChipStructs.AvAnalysisClusterTrackedContextStruct>> expiredContexts;
  private static final long SESSION_ID_ID = 0L;
  private static final long SOURCE_NODE_ID_ID = 1L;
  private static final long SOURCE_START_TIMESTAMP_ID = 2L;
  private static final long NEW_IDENTIFIED_CONTEXTS_ID = 3L;
  private static final long CURRENT_IDENTIFIED_CONTEXTS_ID = 4L;
  private static final long EXPIRED_CONTEXTS_ID = 5L;

  public AvAnalysisClusterPerceivedContextEvent(
    Integer sessionID,
    Optional<Long> sourceNodeID,
    Optional<Long> sourceStartTimestamp,
    Optional<ArrayList<ChipStructs.AvAnalysisClusterTrackedContextStruct>> newIdentifiedContexts,
    Optional<ArrayList<ChipStructs.AvAnalysisClusterTrackedContextStruct>> currentIdentifiedContexts,
    Optional<ArrayList<ChipStructs.AvAnalysisClusterTrackedContextStruct>> expiredContexts
  ) {
    this.sessionID = sessionID;
    this.sourceNodeID = sourceNodeID;
    this.sourceStartTimestamp = sourceStartTimestamp;
    this.newIdentifiedContexts = newIdentifiedContexts;
    this.currentIdentifiedContexts = currentIdentifiedContexts;
    this.expiredContexts = expiredContexts;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(SESSION_ID_ID, new UIntType(sessionID)));
    values.add(new StructElement(SOURCE_NODE_ID_ID, sourceNodeID.<BaseTLVType>map((nonOptionalsourceNodeID) -> new UIntType(nonOptionalsourceNodeID)).orElse(new EmptyType())));
    values.add(new StructElement(SOURCE_START_TIMESTAMP_ID, sourceStartTimestamp.<BaseTLVType>map((nonOptionalsourceStartTimestamp) -> new UIntType(nonOptionalsourceStartTimestamp)).orElse(new EmptyType())));
    values.add(new StructElement(NEW_IDENTIFIED_CONTEXTS_ID, newIdentifiedContexts.<BaseTLVType>map((nonOptionalnewIdentifiedContexts) -> ArrayType.generateArrayType(nonOptionalnewIdentifiedContexts, (elementnonOptionalnewIdentifiedContexts) -> elementnonOptionalnewIdentifiedContexts.encodeTlv())).orElse(new EmptyType())));
    values.add(new StructElement(CURRENT_IDENTIFIED_CONTEXTS_ID, currentIdentifiedContexts.<BaseTLVType>map((nonOptionalcurrentIdentifiedContexts) -> ArrayType.generateArrayType(nonOptionalcurrentIdentifiedContexts, (elementnonOptionalcurrentIdentifiedContexts) -> elementnonOptionalcurrentIdentifiedContexts.encodeTlv())).orElse(new EmptyType())));
    values.add(new StructElement(EXPIRED_CONTEXTS_ID, expiredContexts.<BaseTLVType>map((nonOptionalexpiredContexts) -> ArrayType.generateArrayType(nonOptionalexpiredContexts, (elementnonOptionalexpiredContexts) -> elementnonOptionalexpiredContexts.encodeTlv())).orElse(new EmptyType())));

    return new StructType(values);
  }

  public static AvAnalysisClusterPerceivedContextEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer sessionID = null;
    Optional<Long> sourceNodeID = Optional.empty();
    Optional<Long> sourceStartTimestamp = Optional.empty();
    Optional<ArrayList<ChipStructs.AvAnalysisClusterTrackedContextStruct>> newIdentifiedContexts = Optional.empty();
    Optional<ArrayList<ChipStructs.AvAnalysisClusterTrackedContextStruct>> currentIdentifiedContexts = Optional.empty();
    Optional<ArrayList<ChipStructs.AvAnalysisClusterTrackedContextStruct>> expiredContexts = Optional.empty();
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == SESSION_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sessionID = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == SOURCE_NODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sourceNodeID = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == SOURCE_START_TIMESTAMP_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          sourceStartTimestamp = Optional.of(castingValue.value(Long.class));
        }
      } else if (element.contextTagNum() == NEW_IDENTIFIED_CONTEXTS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          newIdentifiedContexts = Optional.of(castingValue.map((elementcastingValue) -> ChipStructs.AvAnalysisClusterTrackedContextStruct.decodeTlv(elementcastingValue)));
        }
      } else if (element.contextTagNum() == CURRENT_IDENTIFIED_CONTEXTS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          currentIdentifiedContexts = Optional.of(castingValue.map((elementcastingValue) -> ChipStructs.AvAnalysisClusterTrackedContextStruct.decodeTlv(elementcastingValue)));
        }
      } else if (element.contextTagNum() == EXPIRED_CONTEXTS_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          expiredContexts = Optional.of(castingValue.map((elementcastingValue) -> ChipStructs.AvAnalysisClusterTrackedContextStruct.decodeTlv(elementcastingValue)));
        }
      }
    }
    return new AvAnalysisClusterPerceivedContextEvent(
      sessionID,
      sourceNodeID,
      sourceStartTimestamp,
      newIdentifiedContexts,
      currentIdentifiedContexts,
      expiredContexts
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("AvAnalysisClusterPerceivedContextEvent {\n");
    output.append("\tsessionID: ");
    output.append(sessionID);
    output.append("\n");
    output.append("\tsourceNodeID: ");
    output.append(sourceNodeID);
    output.append("\n");
    output.append("\tsourceStartTimestamp: ");
    output.append(sourceStartTimestamp);
    output.append("\n");
    output.append("\tnewIdentifiedContexts: ");
    output.append(newIdentifiedContexts);
    output.append("\n");
    output.append("\tcurrentIdentifiedContexts: ");
    output.append(currentIdentifiedContexts);
    output.append("\n");
    output.append("\texpiredContexts: ");
    output.append(expiredContexts);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class CommissionerControlClusterCommissioningRequestResultEvent {
  public Long requestID;
  public Long clientNodeID;
  public Integer statusCode;
  public Integer fabricIndex;
  private static final long REQUEST_ID_ID = 0L;
  private static final long CLIENT_NODE_ID_ID = 1L;
  private static final long STATUS_CODE_ID = 2L;
  private static final long FABRIC_INDEX_ID = 254L;

  public CommissionerControlClusterCommissioningRequestResultEvent(
    Long requestID,
    Long clientNodeID,
    Integer statusCode,
    Integer fabricIndex
  ) {
    this.requestID = requestID;
    this.clientNodeID = clientNodeID;
    this.statusCode = statusCode;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(REQUEST_ID_ID, new UIntType(requestID)));
    values.add(new StructElement(CLIENT_NODE_ID_ID, new UIntType(clientNodeID)));
    values.add(new StructElement(STATUS_CODE_ID, new UIntType(statusCode)));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static CommissionerControlClusterCommissioningRequestResultEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long requestID = null;
    Long clientNodeID = null;
    Integer statusCode = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == REQUEST_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          requestID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == CLIENT_NODE_ID_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          clientNodeID = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == STATUS_CODE_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          statusCode = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new CommissionerControlClusterCommissioningRequestResultEvent(
      requestID,
      clientNodeID,
      statusCode,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("CommissionerControlClusterCommissioningRequestResultEvent {\n");
    output.append("\trequestID: ");
    output.append(requestID);
    output.append("\n");
    output.append("\tclientNodeID: ");
    output.append(clientNodeID);
    output.append("\n");
    output.append("\tstatusCode: ");
    output.append(statusCode);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class UnitTestingClusterTestEventEvent {
  public Integer arg1;
  public Integer arg2;
  public Boolean arg3;
  public ChipStructs.UnitTestingClusterSimpleStruct arg4;
  public ArrayList<ChipStructs.UnitTestingClusterSimpleStruct> arg5;
  public ArrayList<Integer> arg6;
  private static final long ARG1_ID = 1L;
  private static final long ARG2_ID = 2L;
  private static final long ARG3_ID = 3L;
  private static final long ARG4_ID = 4L;
  private static final long ARG5_ID = 5L;
  private static final long ARG6_ID = 6L;

  public UnitTestingClusterTestEventEvent(
    Integer arg1,
    Integer arg2,
    Boolean arg3,
    ChipStructs.UnitTestingClusterSimpleStruct arg4,
    ArrayList<ChipStructs.UnitTestingClusterSimpleStruct> arg5,
    ArrayList<Integer> arg6
  ) {
    this.arg1 = arg1;
    this.arg2 = arg2;
    this.arg3 = arg3;
    this.arg4 = arg4;
    this.arg5 = arg5;
    this.arg6 = arg6;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ARG1_ID, new UIntType(arg1)));
    values.add(new StructElement(ARG2_ID, new UIntType(arg2)));
    values.add(new StructElement(ARG3_ID, new BooleanType(arg3)));
    values.add(new StructElement(ARG4_ID, arg4.encodeTlv()));
    values.add(new StructElement(ARG5_ID, ArrayType.generateArrayType(arg5, (elementarg5) -> elementarg5.encodeTlv())));
    values.add(new StructElement(ARG6_ID, ArrayType.generateArrayType(arg6, (elementarg6) -> new UIntType(elementarg6))));

    return new StructType(values);
  }

  public static UnitTestingClusterTestEventEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer arg1 = null;
    Integer arg2 = null;
    Boolean arg3 = null;
    ChipStructs.UnitTestingClusterSimpleStruct arg4 = null;
    ArrayList<ChipStructs.UnitTestingClusterSimpleStruct> arg5 = null;
    ArrayList<Integer> arg6 = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ARG1_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          arg1 = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == ARG2_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          arg2 = castingValue.value(Integer.class);
        }
      } else if (element.contextTagNum() == ARG3_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Boolean) {
          BooleanType castingValue = element.value(BooleanType.class);
          arg3 = castingValue.value(Boolean.class);
        }
      } else if (element.contextTagNum() == ARG4_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Struct) {
          StructType castingValue = element.value(StructType.class);
          arg4 = ChipStructs.UnitTestingClusterSimpleStruct.decodeTlv(castingValue);
        }
      } else if (element.contextTagNum() == ARG5_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          arg5 = castingValue.map((elementcastingValue) -> ChipStructs.UnitTestingClusterSimpleStruct.decodeTlv(elementcastingValue));
        }
      } else if (element.contextTagNum() == ARG6_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.Array) {
          ArrayType castingValue = element.value(ArrayType.class);
          arg6 = castingValue.map((elementcastingValue) -> elementcastingValue.value(Integer.class));
        }
      }
    }
    return new UnitTestingClusterTestEventEvent(
      arg1,
      arg2,
      arg3,
      arg4,
      arg5,
      arg6
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("UnitTestingClusterTestEventEvent {\n");
    output.append("\targ1: ");
    output.append(arg1);
    output.append("\n");
    output.append("\targ2: ");
    output.append(arg2);
    output.append("\n");
    output.append("\targ3: ");
    output.append(arg3);
    output.append("\n");
    output.append("\targ4: ");
    output.append(arg4);
    output.append("\n");
    output.append("\targ5: ");
    output.append(arg5);
    output.append("\n");
    output.append("\targ6: ");
    output.append(arg6);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class UnitTestingClusterTestFabricScopedEventEvent {
  public Integer fabricIndex;
  private static final long FABRIC_INDEX_ID = 254L;

  public UnitTestingClusterTestFabricScopedEventEvent(
    Integer fabricIndex
  ) {
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static UnitTestingClusterTestFabricScopedEventEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new UnitTestingClusterTestFabricScopedEventEvent(
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("UnitTestingClusterTestFabricScopedEventEvent {\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class UnitTestingClusterTestDifferentVendorMeiEventEvent {
  public Integer arg1;
  private static final long ARG1_ID = 1L;

  public UnitTestingClusterTestDifferentVendorMeiEventEvent(
    Integer arg1
  ) {
    this.arg1 = arg1;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(ARG1_ID, new UIntType(arg1)));

    return new StructType(values);
  }

  public static UnitTestingClusterTestDifferentVendorMeiEventEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Integer arg1 = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == ARG1_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          arg1 = castingValue.value(Integer.class);
        }
      }
    }
    return new UnitTestingClusterTestDifferentVendorMeiEventEvent(
      arg1
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("UnitTestingClusterTestDifferentVendorMeiEventEvent {\n");
    output.append("\targ1: ");
    output.append(arg1);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
public static class SampleMeiClusterPingCountEventEvent {
  public Long count;
  public Integer fabricIndex;
  private static final long COUNT_ID = 1L;
  private static final long FABRIC_INDEX_ID = 254L;

  public SampleMeiClusterPingCountEventEvent(
    Long count,
    Integer fabricIndex
  ) {
    this.count = count;
    this.fabricIndex = fabricIndex;
  }

  public StructType encodeTlv() {
    ArrayList<StructElement> values = new ArrayList<>();
    values.add(new StructElement(COUNT_ID, new UIntType(count)));
    values.add(new StructElement(FABRIC_INDEX_ID, new UIntType(fabricIndex)));

    return new StructType(values);
  }

  public static SampleMeiClusterPingCountEventEvent decodeTlv(BaseTLVType tlvValue) {
    if (tlvValue == null || tlvValue.type() != TLVType.Struct) {
      return null;
    }
    Long count = null;
    Integer fabricIndex = null;
    for (StructElement element: ((StructType)tlvValue).value()) {
      if (element.contextTagNum() == COUNT_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          count = castingValue.value(Long.class);
        }
      } else if (element.contextTagNum() == FABRIC_INDEX_ID) {
        if (element.value(BaseTLVType.class).type() == TLVType.UInt) {
          UIntType castingValue = element.value(UIntType.class);
          fabricIndex = castingValue.value(Integer.class);
        }
      }
    }
    return new SampleMeiClusterPingCountEventEvent(
      count,
      fabricIndex
    );
  }

  @Override
  public String toString() {
    StringBuilder output = new StringBuilder();
    output.append("SampleMeiClusterPingCountEventEvent {\n");
    output.append("\tcount: ");
    output.append(count);
    output.append("\n");
    output.append("\tfabricIndex: ");
    output.append(fabricIndex);
    output.append("\n");
    output.append("}\n");
    return output.toString();
  }
}
}
