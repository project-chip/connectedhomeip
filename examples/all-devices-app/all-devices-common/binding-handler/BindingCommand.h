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

using BindingResponseDecoder = CHIP_ERROR (*)(const ConcreteCommandPath &, const StatusIB &, TLV::TLVReader *);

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
     * Returns the command ID in the InvokeRequest path, when the implementation can provide it.
     */
    virtual std::optional<CommandId> GetRequestCommandId() const { return std::nullopt; }

    /**
     * Sends the command to @p target. Called once per matching binding, on the Matter event loop.
     */
    virtual void Dispatch(const BindingTarget & target) = 0;

    /**
     * Adds the unicast request to a sender before a CASE session is available. The handler finalizes the
     * request after this returns, so the sender must hold a complete command.
     * Tracked dispatch is unsupported unless an implementation overrides this method.
     */
    virtual CHIP_ERROR AddUnicastRequestData(CommandSender &, EndpointId) const { return CHIP_ERROR_NOT_IMPLEMENTED; }

    virtual bool IsTimedInvoke() const { return false; }

    /**
     * Returns the decoder used to validate an Invoke response. A null reader represents a StatusIB response.
     */
    virtual BindingResponseDecoder GetResponseDecoder() const { return DecodeStatusOnlyResponse; }

    /**
     * Sends a tracked group target and returns the local send result.
     */
    virtual CHIP_ERROR DispatchGroup(const GroupBindingTarget &) { return CHIP_ERROR_NOT_IMPLEMENTED; }

private:
    static CHIP_ERROR DecodeStatusOnlyResponse(const ConcreteCommandPath &, const StatusIB &, TLV::TLVReader * data)
    {
        return data == nullptr ? CHIP_NO_ERROR : CHIP_ERROR_NOT_IMPLEMENTED;
    }
};

} // namespace app
} // namespace chip
