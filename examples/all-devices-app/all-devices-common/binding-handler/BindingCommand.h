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

#pragma once

#include <app/CommandSender.h>
#include <app/ConcreteCommandPath.h>
#include <app/MessageDef/StatusIB.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/GroupId.h>
#include <lib/core/TLVReader.h>
#include <messaging/ExchangeMgr.h>
#include <transport/Session.h>

#include <optional>
#include <variant>

namespace chip {
namespace app {

/**
 * Checks one Invoke response for a tracked unicast target.
 *
 * @p data is null when the peer answered with a CommandStatusIB (a status with no response fields), and
 * otherwise points to the response command's fields. Returns CHIP_NO_ERROR to report @p status as the
 * target's result, or an error to report instead.
 *
 * The decoder runs inside CommandSender::ExtendableCallback::OnResponse, so it must not cancel or destroy the
 * BindingDispatchHandle that owns the target.
 */
using BindingResponseDecoder = CHIP_ERROR (*)(const ConcreteCommandPath & path, const StatusIB & status, TLV::TLVReader * data);

/**
 * Destination of a unicast binding, resolved once the CASE session to the peer is established.
 */
struct UnicastBindingTarget
{
    /** Exchange manager of the peer's session. */
    Messaging::ExchangeManager & exchangeManager;
    /** Secure session to the bound peer node. */
    const SessionHandle & session;
    /** Endpoint on the bound peer node. */
    EndpointId endpoint;
};

/**
 * Destination of a multicast (group) binding.
 */
struct GroupBindingTarget
{
    /** Exchange manager used to send group messages. */
    Messaging::ExchangeManager & exchangeManager;
    FabricIndex fabricIndex;
    GroupId groupId;
};

/**
 * Where BindingCommand::Dispatch must send its command. Each alternative carries everything needed to
 * send to that kind of destination.
 *
 * The references in a target are only valid for the duration of the BindingCommand::Dispatch call.
 */
using BindingTarget = std::variant<UnicastBindingTarget, GroupBindingTarget>;

/**
 * A command that a device sends to the peers bound to one of its endpoints.
 *
 * Instances are handed to BindingHandler::Dispatch, which owns them until every matching binding has
 * been served. Unicast bindings are served once the session to the peer is established, which can be
 * long after Dispatch returned, so implementations must own all the data they send (no spans or lists
 * pointing to caller-owned buffers).
 */
class BindingCommand
{
public:
    virtual ~BindingCommand() = default;

    /**
     * Cluster of the command. Only bindings on this cluster (or without a cluster) are served.
     */
    virtual ClusterId GetClusterId() const = 0;

    /**
     * Command ID of the Invoke request. A status-only response must carry this command ID in its path.
     */
    virtual CommandId GetCommandId() const = 0;

    /**
     * Sends the command to @p target on the Matter event loop and returns the local send result. The
     * implementation handles any unicast Invoke response.
     *
     * Untracked dispatch calls this once per matching binding and logs a returned error. Tracked dispatch calls
     * it only for group targets and reports the returned error as the target's result.
     */
    virtual CHIP_ERROR Dispatch(const BindingTarget & target) = 0;

    /**
     * Encodes the Invoke request (its path on @p endpoint and its fields) into @p sender, typically with
     * CommandSender::AddRequestData. Tracked dispatch calls this before the CASE session to the peer exists.
     * The sender must hold one complete command when this returns; otherwise the target fails with
     * CHIP_ERROR_INCORRECT_STATE when its session is ready.
     *
     * Tracked dispatch is unsupported unless an implementation overrides this method.
     */
    virtual CHIP_ERROR AddUnicastRequestData(CommandSender & /* sender */, EndpointId /* endpoint */) const
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }

    /**
     * Returns true when the command must be sent as a timed invoke. Tracked dispatch uses it to create the
     * CommandSender; the timeout itself is set by AddUnicastRequestData.
     */
    virtual bool IsTimedInvoke() const { return false; }

    /**
     * Returns the decoder that checks each Invoke response for tracked unicast targets. Must not return null.
     * The default accepts only status responses.
     */
    virtual BindingResponseDecoder GetResponseDecoder() const { return DecodeStatusOnlyResponse; }

private:
    static CHIP_ERROR DecodeStatusOnlyResponse(const ConcreteCommandPath &, const StatusIB &, TLV::TLVReader * data)
    {
        return data == nullptr ? CHIP_NO_ERROR : CHIP_ERROR_NOT_IMPLEMENTED;
    }
};

} // namespace app
} // namespace chip
