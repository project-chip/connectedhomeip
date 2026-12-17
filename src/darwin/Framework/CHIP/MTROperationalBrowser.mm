/**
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

#import <Foundation/Foundation.h>

#import "MTRDeviceControllerFactory_Internal.h"
#import "MTRLogging_Internal.h"
#import "MTROperationalBrowser.h"

#include <cinttypes>
#include <lib/dnssd/ServiceNaming.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/LockTracker.h>

namespace {
constexpr const char * kBrowseDomains[] = {
    "default.service.arpa.", // SRP
    "local.",
};
constexpr char kOperationalType[] = "_matter._tcp";
}

MTROperationalBrowser::MTROperationalBrowser(MTRDeviceControllerFactory * aFactory, dispatch_queue_t aQueue)
    : mDeviceControllerFactory(aFactory)
    , mQueue(aQueue)
{
}

void MTROperationalBrowser::ControllerActivated()
{
    assertChipStackLockedByCurrentThread();

    if (mActiveControllerCount == 0) {
        EnsureBrowse();
    }
    ++mActiveControllerCount;
}

void MTROperationalBrowser::ControllerDeactivated()
{
    assertChipStackLockedByCurrentThread();

    if (mActiveControllerCount == 1) {
        StopBrowse();
    }

    --mActiveControllerCount;
}

void MTROperationalBrowser::EnsureBrowse()
{
    assertChipStackLockedByCurrentThread();

    if (mInitialized) {
        ChipLogProgress(Controller, "%p already has a persistent operational browse running", this);
        return;
    }

    ChipLogProgress(Controller, "%p trying to start persistent operational browse", this);

    auto err = DNSServiceCreateConnection(&mBrowseRef);
    if (err != kDNSServiceErr_NoError) {
        ChipLogError(Controller, "%p failed to create connection for persistent operational browse: %" PRId32, this, err);
        return;
    }

    err = DNSServiceSetDispatchQueue(mBrowseRef, mQueue);
    if (err != kDNSServiceErr_NoError) {
        ChipLogError(Controller, "%p failed to set up dispatch queue properly for persistent operational browse: %" PRId32, this, err);
        DNSServiceRefDeallocate(mBrowseRef);
        return;
    }

    mAdvertisedInstances = [[NSMutableDictionary alloc] init];
    mInstancesToNotify = [[NSMutableSet alloc] init];
    mInstancesRemovedSinceNotified = [[NSMutableSet alloc] init];
    mInstancesAtNewLocation = [[NSMutableSet alloc] init];

    mInitialized = true;

    for (auto domain : kBrowseDomains) {
        auto browseRef = mBrowseRef; // Mandatory copy because of kDNSServiceFlagsShareConnection.
        err = DNSServiceBrowse(&browseRef, kDNSServiceFlagsShareConnection, kDNSServiceInterfaceIndexAny, kOperationalType, domain, OnBrowse, this);
        if (err != kDNSServiceErr_NoError) {
            ChipLogError(Controller, "%p failed to start persistent operational browse for \"%s\" domain: %" PRId32, this, StringOrNullMarker(domain), err);
        }
    }
}

void MTROperationalBrowser::StopBrowse()
{
    ChipLogProgress(Controller, "%p stopping persistent operational browse", this);
    if (mInitialized) {
        mAdvertisedInstances = nil;
        mInstancesToNotify = nil;
        mInstancesRemovedSinceNotified = nil;
        mInstancesAtNewLocation = nil;
        DNSServiceRefDeallocate(mBrowseRef);
        mInitialized = false;
    }
}

void MTROperationalBrowser::OnBrowse(DNSServiceRef aServiceRef, DNSServiceFlags aFlags, uint32_t aInterfaceId,
    DNSServiceErrorType aError, const char * aName, const char * aType, const char * aDomain, void * aContext)
{
    assertChipStackLockedByCurrentThread();

    auto self = static_cast<MTROperationalBrowser *>(aContext);

    // We only expect to get notified about our type/domain.
    if (aError != kDNSServiceErr_NoError) {
        ChipLogError(Controller, "Operational browse failure: %" PRId32, aError);
        self->StopBrowse();

        // We shouldn't really get callbacks under our destructor, but guard
        // against it just in case.
        if (!self->mIsDestroying) {
            // Try to start a new browse, so we have one going.
            self->EnsureBrowse();
        }
        return;
    }

    auto * instanceName = [NSString stringWithUTF8String:aName];
    auto * advertisedWhere = [NSString stringWithFormat:@"%" PRIu32 "/%s", aInterfaceId, StringOrNullMarker(aDomain)];
    NSMutableSet<NSString *> * advertisedOn = self->mAdvertisedInstances[instanceName];
    chip::PeerId peerIdForName;
    if (chip::Dnssd::ExtractIdFromInstanceName(aName, &peerIdForName) != CHIP_NO_ERROR) {
        // Not a Matter operational instance name: nothing to track, but the batch below still ends.
        MTR_LOG_ERROR("Ignoring invalid Matter operational instance name: '%@'", instanceName);
    } else if (aFlags & kDNSServiceFlagsAdd) {
        MTR_LOG("Matter operational instance advertised: '%@' on %@", instanceName, advertisedWhere);
        // One advertisement is reported once per interface and domain we browse. Only an Add with no earlier
        // Add, or with a removal since the last notification, means the node may be back.
        if (advertisedOn == nil) {
            advertisedOn = [[NSMutableSet alloc] init];
            self->mAdvertisedInstances[instanceName] = advertisedOn;
            [self->mInstancesToNotify addObject:instanceName];
        } else if ([self->mInstancesRemovedSinceNotified containsObject:instanceName]) {
            [self->mInstancesToNotify addObject:instanceName];
        } else if (![advertisedOn containsObject:advertisedWhere]) {
            // Not a sign the node is back, but it may be reachable here when an older location is stale.
            [self->mInstancesAtNewLocation addObject:instanceName];
        }
        [self->mInstancesRemovedSinceNotified removeObject:instanceName];
        [advertisedOn addObject:advertisedWhere];
    } else {
        MTR_LOG("Matter operational instance advertisement removed: '%@' on %@", instanceName, advertisedWhere);
        // A removal for a location we were never told about changes nothing.
        if ([advertisedOn containsObject:advertisedWhere]) {
            [advertisedOn removeObject:advertisedWhere];
            if (advertisedOn.count == 0) {
                [self->mAdvertisedInstances removeObjectForKey:instanceName];
                // Make sure that we don't notify about things that appear and then disappear.
                [self->mInstancesToNotify removeObject:instanceName];
                [self->mInstancesAtNewLocation removeObject:instanceName];
                // A later Add finds no entry and is reported anyway, so no removal record is needed.
                [self->mInstancesRemovedSinceNotified removeObject:instanceName];
            } else {
                [self->mInstancesRemovedSinceNotified addObject:instanceName];
            }
        }
    }

    if (aFlags & kDNSServiceFlagsMoreComing) {
        // Just wait for those other notifications, so we coalesce everything.
        return;
    }

    for (NSString * instanceToNotify in self->mInstancesToNotify) {
        // This notification covers any removal earlier in the batch.
        [self->mInstancesRemovedSinceNotified removeObject:instanceToNotify];

        chip::PeerId peerId;
        CHIP_ERROR err = chip::Dnssd::ExtractIdFromInstanceName(instanceToNotify.UTF8String, &peerId);
        if (err != CHIP_NO_ERROR) {
            ChipLogError(Controller, "Invalid instance name: '%@'\n", instanceToNotify);
            continue;
        }

        ChipLogProgress(Controller, "Notifying controller factory about new operational instance: '%@'", instanceToNotify);
        [self->mDeviceControllerFactory operationalInstanceAdded:peerId];
    }

    for (NSString * instanceAtNewLocation in self->mInstancesAtNewLocation) {
        // The notification above already covers an instance that is in both sets.
        if ([self->mInstancesToNotify containsObject:instanceAtNewLocation]) {
            continue;
        }

        chip::PeerId peerId;
        if (chip::Dnssd::ExtractIdFromInstanceName(instanceAtNewLocation.UTF8String, &peerId) != CHIP_NO_ERROR) {
            continue;
        }

        ChipLogProgress(Controller, "Notifying controller factory about operational instance at a new location: '%@'", instanceAtNewLocation);
        [self->mDeviceControllerFactory operationalInstanceAdvertisedAtNewLocation:peerId];
    }
    [self->mInstancesToNotify removeAllObjects];
    [self->mInstancesAtNewLocation removeAllObjects];
}

#ifdef DEBUG
void MTROperationalBrowser::UnitTestInjectBrowseResult(DNSServiceFlags aFlags, uint32_t aInterfaceId, const char * aName, const char * aDomain)
{
    OnBrowse(mBrowseRef, aFlags, aInterfaceId, kDNSServiceErr_NoError, aName, kOperationalType, aDomain, this);
}
#endif

MTROperationalBrowser::~MTROperationalBrowser()
{
    assertChipStackLockedByCurrentThread();

    mIsDestroying = true;

    StopBrowse();
}
