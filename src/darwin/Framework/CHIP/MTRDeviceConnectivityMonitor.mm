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

#import "MTRDeviceConnectivityMonitor.h"
#import "MTRLogging_Internal.h"
#import "MTRUnfairLock.h"

#import <Network/Network.h>
#import <arpa/inet.h>
#import <dns_sd.h>
#import <net/if.h>
#import <os/lock.h>
#import <sys/socket.h>
#import <sys/stat.h>

#include <inet/IPAddress.h>
#include <lib/dnssd/ServiceNaming.h>
#include <lib/support/CodeUtils.h>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

@implementation MTRDeviceConnectivityMonitor {
    NSString * _instanceName;
    std::vector<DNSServiceRef> _resolvers;
    NSUInteger _resolversConnectionGeneration;
    NSMutableDictionary<NSString *, nw_connection_t> * _connectionsByHostname;
    uintptr_t _monitorID; // Unique ID for safe DNS-SD callback lookup

    MTRDeviceConnectivityMonitorHandler _monitorHandler;
    MTRDeviceConnectivityMonitorAddressesHandler _addressesHandler;
    dispatch_block_t _addressesStoppedHandler;
    dispatch_queue_t _handlerQueue;

    // Used only while watching addresses. Each resolved service (one per domain) maps to the host and port
    // its SRV record names. A host is in _addressesByHostName once its address resolve has started, with each
    // address mapped to the interfaces it was reported on, since the resolve covers every interface.
    std::map<std::string, std::pair<std::string, uint16_t>> _hostAndPortByServiceName;
    std::map<std::string, std::map<std::string, std::set<uint32_t>>> _addressesByHostName;
    // Hosts whose address resolve has not finished its first batch, each with the token of its wait. A report
    // waits for them, so a host still resolving cannot look like a host without the session peer.
    std::map<std::string, uint64_t> _hostsAwaitingFirstAddresses;
    uint64_t _nextAddressWaitToken;
    // A batch ended with kDNSServiceFlagsMoreComing; its report is queued for after the batch.
    BOOL _addressReportPending;
    // Hosts whose callbacks in the current batch ended with kDNSServiceFlagsMoreComing; their first batch is
    // over once the shared connection's batch ends.
    std::set<std::string> _hostsEndingAddressBatch;
}

namespace {
// How long a report waits for a host's first batch of addresses: an mDNS lookup of a host with no addresses
// may never answer.
constexpr int64_t kFirstAddressesWaitSeconds = 5;

constexpr const char * kResolveDomains[] = {
    "default.service.arpa.", // SRP
    "local.",
};
constexpr char kOperationalType[] = "_matter._tcp";
constexpr int64_t kSharedConnectionLingerIntervalSeconds = (10);
}

static os_unfair_lock sConnectivityMonitorLock = OS_UNFAIR_LOCK_INIT;

// Tracks number of currently active monitors. When this drops to zero, triggers timer
// to cleanup sSharedResolverConnection after kSharedConnectionLingerIntervalSeconds.
static NSUInteger sConnectivityMonitorCount;
// Incremented each time a monitor starts; linger timers capture the current value and
// only fire if it hasn't changed, preventing stale timers from freeing the shared
// connection while newer child resolvers are still pending cleanup.
static NSUInteger sSharedResolverLingerGeneration;
static DNSServiceRef sSharedResolverConnection;
static NSUInteger sSharedResolverConnectionGeneration;
static ino_t sSharedResolverConnectionSocketInode;
static dispatch_queue_t sSharedResolverQueue;

// Map table solution for DNS-SD callback safety:
// Instead of passing raw object pointers to DNS-SD callbacks (which creates use-after-free
// vulnerabilities), we assign each MTRDeviceConnectivityMonitor a unique numerical ID and
// pass that ID as the context. The callback then looks up the monitor object in this weak
// map table. If the object has been deallocated, the weak reference becomes nil and the
// callback is safely ignored. This completely eliminates race conditions between object
// deallocation and asynchronous DNS-SD callbacks.
static NSMapTable<NSNumber *, MTRDeviceConnectivityMonitor *> * sMonitorMap;
static uintptr_t sNextMonitorID = 1;

- (instancetype)initWithInstanceName:(NSString *)instanceName
{
    if (self = [super init]) {
        _instanceName = [instanceName copy];
        _connectionsByHostname = [NSMutableDictionary dictionary];

        // Initialize map table once
        static dispatch_once_t onceToken;
        dispatch_once(&onceToken, ^{
            sMonitorMap = [NSMapTable strongToWeakObjectsMapTable];
        });

        // Assign unique ID and register in map
        std::lock_guard lock(sConnectivityMonitorLock);

        // Mask to ensure monitor IDs fit within pointer size.
        // Casting UINTPTR_MAX through void* naturally truncates to pointer width.
        // If uintptr_t were somehow larger than void*, this mask ensures IDs
        // stay within the representable range when cast to void*.
        uintptr_t pointerSizeMask = (uintptr_t) (void *) (~(uintptr_t) 0);

        // Find an unused ID with bounded search to handle potential wrap-around
        uintptr_t candidateID = sNextMonitorID;
        uintptr_t attempts = 0;

        while ([sMonitorMap objectForKey:@(candidateID)] != nil) {
            attempts++;
            // Check against max pointer values, not UINTPTR_MAX
            NSAssert(attempts < pointerSizeMask, @"Exhausted all monitor IDs - this should never happen");

            candidateID = (candidateID + 1) & pointerSizeMask; // Wrap within pointer size
        }

        _monitorID = candidateID;
        sNextMonitorID = (candidateID + 1) & pointerSizeMask; // Ensure next ID also fits
        [sMonitorMap setObject:self forKey:@(_monitorID)];
    }
    return self;
}

- (instancetype)initWithCompressedFabricID:(NSNumber *)compressedFabricID nodeID:(NSNumber *)nodeID
{
    char instanceName[chip::Dnssd::kMaxOperationalServiceNameSize];
    chip::PeerId peerId(static_cast<chip::CompressedFabricId>(compressedFabricID.unsignedLongLongValue), static_cast<chip::NodeId>(nodeID.unsignedLongLongValue));
    CHIP_ERROR err = chip::Dnssd::MakeInstanceName(instanceName, sizeof(instanceName), peerId);
    if (err != CHIP_NO_ERROR) {
        MTR_LOG_ERROR("%@ could not make instance name", self);
        return nil;
    }

    return [self initWithInstanceName:[NSString stringWithUTF8String:instanceName]];
}

- (void)dealloc
{
    std::lock_guard lock(sConnectivityMonitorLock);

    // Remove from map first - this makes any in-flight DNS callbacks safe
    // because they'll find nil when looking up our ID
    [sMonitorMap removeObjectForKey:@(_monitorID)];

    // Clean up all monitoring state
    [self _stopMonitoring];
}

- (NSString *)description
{
    return [NSString stringWithFormat:@"<MTRDeviceConnectivityMonitor: %p %@>", self, _instanceName];
}

+ (DNSServiceRef)_sharedResolverConnection
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);

    if (!sSharedResolverConnection) {
        DNSServiceErrorType dnsError = DNSServiceCreateConnection(&sSharedResolverConnection);
        if (dnsError != kDNSServiceErr_NoError) {
            MTR_LOG_ERROR("MTRDeviceConnectivityMonitor: DNSServiceCreateConnection failed %" PRId32, dnsError);
            return NULL;
        }
        dnsError = DNSServiceSetDispatchQueue(sSharedResolverConnection, sSharedResolverQueue);
        if (dnsError != kDNSServiceErr_NoError) {
            MTR_LOG_ERROR("MTRDeviceConnectivityMonitor: cannot set dispatch queue on resolver connection: %" PRId32, dnsError);
            DNSServiceRefDeallocate(sSharedResolverConnection);
            sSharedResolverConnection = NULL;
            return NULL;
        }
        sSharedResolverConnectionGeneration++;
        struct stat socketStat = {};
        fstat(DNSServiceRefSockFD(sSharedResolverConnection), &socketStat);
        sSharedResolverConnectionSocketInode = socketStat.st_ino;
    }

    return sSharedResolverConnection;
}

// dns_sd closes the connection's socket when the daemon goes away, and the descriptor number can then be reused.
+ (BOOL)_sharedResolverConnectionSocketClosed
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);
    struct stat socketStat = {};
    return sSharedResolverConnection && (fstat(DNSServiceRefSockFD(sSharedResolverConnection), &socketStat) != 0 || socketStat.st_ino != sSharedResolverConnectionSocketInode);
}

+ (NSArray<MTRDeviceConnectivityMonitor *> *)_discardSharedResolverConnection
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);

    DNSServiceRef oldConnection = sSharedResolverConnection;
    sSharedResolverConnection = NULL;
    sConnectivityMonitorCount = 0;
    if (oldConnection) {
        dispatch_async(sSharedResolverQueue, ^{
            DNSServiceRefDeallocate(oldConnection);
        });
    }

    NSArray<MTRDeviceConnectivityMonitor *> * monitors = sMonitorMap.objectEnumerator.allObjects;
    for (MTRDeviceConnectivityMonitor * monitor in monitors) {
        if (monitor->_resolvers.size() == 0) {
            continue;
        }
        monitor->_resolvers.clear();
        [monitor _callHandler];
        dispatch_block_t stoppedHandler = monitor->_addressesStoppedHandler;
        if (stoppedHandler) {
            dispatch_async(monitor->_handlerQueue, stoppedHandler);
        }
        [monitor _stopMonitoring];
    }
    return monitors;
}

// dns_sd reports a lost daemon connection with either error.
static bool IsDaemonConnectionLost(DNSServiceErrorType error)
{
    return error == kDNSServiceErr_ServiceNotRunning || error == kDNSServiceErr_DefunctConnection;
}

- (BOOL)_isOnCurrentSharedConnection
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);
    return _resolvers.size() != 0 && sSharedResolverConnection && _resolversConnectionGeneration == sSharedResolverConnectionGeneration;
}

- (void)_callHandler
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);
    MTRDeviceConnectivityMonitorHandler handlerToCall = self->_monitorHandler;
    if (handlerToCall) {
        dispatch_async(self->_handlerQueue, handlerToCall);
    }
}

- (void)handleResolvedServiceName:(const char *)fullName hostname:(const char *)hostName port:(uint16_t)port error:(DNSServiceErrorType)error
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);

    // If we're stopped (resolvers cleared), ignore late callbacks
    if (_resolvers.size() == 0) {
        return;
    }

    if (hostName == NULL) {
        MTR_LOG_ERROR("%@ NULL host resolved, ignoring", self);
        return;
    }

    if (_addressesHandler) {
        if (error == kDNSServiceErr_NoError && fullName != NULL) {
            [self _watchAddressesOfService:fullName hostName:hostName port:ntohs(port)];
        }
        return;
    }

    // Create a nw_connection to monitor connectivity if the host name is not being monitored yet
    NSString * hostNameString = [NSString stringWithUTF8String:hostName];
    if (!_connectionsByHostname[hostNameString]) {
        char portString[6];
        snprintf(portString, sizeof(portString), "%d", ntohs(port));
        nw_endpoint_t endpoint = nw_endpoint_create_host(hostName, portString);
        if (!endpoint) {
            MTR_LOG_ERROR("%@ failed to create endpoint for %s:%s", self, hostName, portString);
            return;
        }
        nw_parameters_t params = nw_parameters_create_secure_udp(NW_PARAMETERS_DISABLE_PROTOCOL, NW_PARAMETERS_DEFAULT_CONFIGURATION);
        if (!params) {
            MTR_LOG_ERROR("%@ failed to create udp parameters", self);
            return;
        }
        nw_connection_t connection = nw_connection_create(endpoint, params);
        if (!connection) {
            MTR_LOG_ERROR("%@ failed to create connection for %s:%s", self, hostName, portString);
            return;
        }
        nw_connection_set_queue(connection, sSharedResolverQueue);
        mtr_weakify(self);
        nw_connection_set_path_changed_handler(connection, ^(nw_path_t _Nonnull path) {
            mtr_strongify(self);
            if (self) {
                nw_path_status_t status = nw_path_get_status(path);
                if (status == nw_path_status_satisfied) {
                    MTR_LOG("%@ path is satisfied", self);
                    std::lock_guard lock(sConnectivityMonitorLock);
                    [self _callHandler];
                }
            }
        });
        nw_connection_set_viability_changed_handler(connection, ^(bool viable) {
            mtr_strongify(self);
            if (self) {
                if (viable) {
                    MTR_LOG("%@ connectivity now viable", self);
                    std::lock_guard lock(sConnectivityMonitorLock);
                    [self _callHandler];
                }
            }
        });
        nw_connection_start(connection);

        _connectionsByHostname[hostNameString] = connection;
    }
}

static void ResolveCallback(
    DNSServiceRef sdRef,
    DNSServiceFlags flags,
    uint32_t interfaceIndex,
    DNSServiceErrorType errorCode,
    const char * fullName,
    const char * hostName,
    uint16_t port, /* In network byte order */
    uint16_t txtLen,
    const unsigned char * txtRecord,
    void * context)
{
    // Context contains monitor ID, to look up the monitor object
    uintptr_t monitorID = reinterpret_cast<uintptr_t>(context);

    MTRDeviceConnectivityMonitor * monitor;
    // Declared before the lock so the discarded monitors are released after it is unlocked.
    NSArray<MTRDeviceConnectivityMonitor *> * monitorsToRelease;
    std::lock_guard lock(sConnectivityMonitorLock);
    monitor = [sMonitorMap objectForKey:@(monitorID)];

    // If monitor is nil, object was deallocated - callback safely ignored
    if (!monitor) {
        return;
    }

    // dns_sd.h: must check and call deallocate if error is kDNSServiceErr_ServiceNotRunning
    if (IsDaemonConnectionLost(errorCode)) {
        if ([monitor _isOnCurrentSharedConnection]) {
            MTR_LOG_ERROR("%@ disconnected from dns-sd subsystem: %" PRId32 ", discarding shared resolver connection", monitor, errorCode);
            monitorsToRelease = [MTRDeviceConnectivityMonitor _discardSharedResolverConnection];
        }
        return;
    }

    [monitor handleResolvedServiceName:fullName hostname:hostName port:port error:errorCode];
}

- (void)handleAddress:(const struct sockaddr *)address ofHost:(const char *)hostName interfaceIndex:(uint32_t)interfaceIndex added:(BOOL)added moreComing:(BOOL)moreComing
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);

    auto hostAddresses = _addressesByHostName.find(hostName);
    if (_resolvers.size() == 0 || hostAddresses == _addressesByHostName.end()) {
        return;
    }

    chip::Inet::IPAddress ipAddress;
    if (chip::Inet::IPAddress::GetIPAddressFromSockAddr(*address, ipAddress) != CHIP_NO_ERROR) {
        return;
    }
    char addressString[chip::Inet::IPAddress::kMaxStringLength];
    ipAddress.ToString(addressString);
    std::string entry = addressString;
    char interfaceName[IF_NAMESIZE];
    if (ipAddress.IsIPv6LinkLocal() && if_indextoname(interfaceIndex, interfaceName) != NULL) {
        entry += '%';
        entry += interfaceName;
    }

    if (added) {
        hostAddresses->second[entry].insert(interfaceIndex);
    } else {
        auto interfaces = hostAddresses->second.find(entry);
        if (interfaces != hostAddresses->second.end()) {
            interfaces->second.erase(interfaceIndex);
            if (interfaces->second.empty()) {
                hostAddresses->second.erase(interfaces);
            }
        }
    }

    [self _endAddressBatchOfHost:hostName moreComing:moreComing];
}

// A batch of address callbacks on the shared connection can end with a callback for another monitor, so a
// batch that ends with kDNSServiceFlagsMoreComing here is reported once the shared queue has run the batch.
- (void)_endAddressBatchOfHost:(const char *)hostName moreComing:(BOOL)moreComing
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);

    _hostsEndingAddressBatch.insert(hostName);
    if (!moreComing) {
        // The shared connection has no more callbacks queued, for this host or any other.
        [self _finishAddressBatch];
        return;
    }
    VerifyOrReturn(!_addressReportPending);
    _addressReportPending = YES;
    __weak MTRDeviceConnectivityMonitor * weakSelf = self;
    dispatch_async(sSharedResolverQueue, ^{
        // Declared before the lock so the monitor is released after it is unlocked.
        MTRDeviceConnectivityMonitor * strongSelf;
        std::lock_guard lock(sConnectivityMonitorLock);
        strongSelf = weakSelf;
        VerifyOrReturn(strongSelf != nil && strongSelf->_addressReportPending && strongSelf->_resolvers.size() != 0);
        [strongSelf _finishAddressBatch];
    });
}

// Every host with callbacks in the batch that just ended has finished its first batch of addresses.
- (void)_finishAddressBatch
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);

    for (auto & host : _hostsEndingAddressBatch) {
        _hostsAwaitingFirstAddresses.erase(host);
    }
    _hostsEndingAddressBatch.clear();
    [self _reportAddresses];
}

- (void)_reportAddresses
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);

    _addressReportPending = NO;
    for (auto & [serviceName, hostAndPort] : _hostAndPortByServiceName) {
        if (_hostsAwaitingFirstAddresses.count(hostAndPort.first) != 0) {
            return;
        }
    }

    NSMutableSet<NSString *> * addresses = [NSMutableSet set];
    for (auto & [serviceName, hostAndPort] : _hostAndPortByServiceName) {
        auto hostAddresses = _addressesByHostName.find(hostAndPort.first);
        if (hostAddresses == _addressesByHostName.end()) {
            continue;
        }
        for (auto & [address, interfaces] : hostAddresses->second) {
            if (address.find(':') != std::string::npos) {
                [addresses addObject:[NSString stringWithFormat:@"[%s]:%u", address.c_str(), hostAndPort.second]];
            } else {
                [addresses addObject:[NSString stringWithFormat:@"%s:%u", address.c_str(), hostAndPort.second]];
            }
        }
    }

    MTRDeviceConnectivityMonitorAddressesHandler handler = _addressesHandler;
    NSArray<NSString *> * addressList = addresses.allObjects;
    dispatch_async(_handlerQueue, ^{
        handler(addressList);
    });
}

- (DNSServiceErrorType)_createResolvers
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);

    auto sharedConnection = [MTRDeviceConnectivityMonitor _sharedResolverConnection];
    if (!sharedConnection) {
        MTR_LOG_ERROR("%@ failed to get shared resolver connection", self);
        return kDNSServiceErr_Unknown;
    }

    DNSServiceErrorType result = kDNSServiceErr_NoError;
    // We're already on the connection's dispatch queue, so call DNSServiceResolve directly
    for (auto domain : kResolveDomains) {
        DNSServiceRef resolver = sharedConnection;
        DNSServiceErrorType dnsError = DNSServiceResolve(&resolver,
            kDNSServiceFlagsShareConnection,
            kDNSServiceInterfaceIndexAny,
            _instanceName.UTF8String,
            kOperationalType,
            domain,
            ResolveCallback,
            reinterpret_cast<void *>(_monitorID)); // Pass ID as context, not object pointer
        if (dnsError == kDNSServiceErr_NoError) {
            _resolvers.emplace_back(std::move(resolver));
        } else {
            MTR_LOG_ERROR("%@ failed to create resolver for \"%s\" domain: %" PRId32, self, StringOrNullMarker(domain), dnsError);
            if (!IsDaemonConnectionLost(result)) {
                result = dnsError;
            }
        }
    }

    if (IsDaemonConnectionLost(result)) {
        for (auto & resolver : _resolvers) {
            DNSServiceRefDeallocate(resolver);
        }
        _resolvers.clear();
    }
    if (_resolvers.size() != 0) {
        _resolversConnectionGeneration = sSharedResolverConnectionGeneration;
        sConnectivityMonitorCount++;
        sSharedResolverLingerGeneration++;
    }
    return result;
}

static void AddressCallback(
    DNSServiceRef sdRef,
    DNSServiceFlags flags,
    uint32_t interfaceIndex,
    DNSServiceErrorType errorCode,
    const char * hostName,
    const struct sockaddr * address,
    uint32_t ttl,
    void * context)
{
    uintptr_t monitorID = reinterpret_cast<uintptr_t>(context);

    // Declared before the lock so the monitor and the discarded monitors are released after it is unlocked.
    MTRDeviceConnectivityMonitor * monitor;
    NSArray<MTRDeviceConnectivityMonitor *> * monitorsToRelease;
    std::lock_guard lock(sConnectivityMonitorLock);
    monitor = [sMonitorMap objectForKey:@(monitorID)];
    if (!monitor) {
        return;
    }

    if (IsDaemonConnectionLost(errorCode)) {
        if ([monitor _isOnCurrentSharedConnection]) {
            MTR_LOG_ERROR("%@ disconnected from dns-sd subsystem: %" PRId32 ", discarding shared resolver connection", monitor, errorCode);
            monitorsToRelease = [MTRDeviceConnectivityMonitor _discardSharedResolverConnection];
        }
        return;
    }

    if (hostName == NULL) {
        return;
    }
    if (errorCode != kDNSServiceErr_NoError || address == NULL) {
        // A negative answer (no records of one address family) or an error still ends the host's batch.
        [monitor handleAddressLookupEndOfHost:hostName moreComing:((flags & kDNSServiceFlagsMoreComing) != 0)];
        return;
    }

    [monitor handleAddress:address ofHost:hostName interfaceIndex:interfaceIndex added:((flags & kDNSServiceFlagsAdd) != 0) moreComing:((flags & kDNSServiceFlagsMoreComing) != 0)];
}

- (void)handleAddressLookupEndOfHost:(const char *)hostName moreComing:(BOOL)moreComing
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);
    VerifyOrReturn(_resolvers.size() != 0 && _addressesByHostName.find(hostName) != _addressesByHostName.end());
    [self _endAddressBatchOfHost:hostName moreComing:moreComing];
}

- (void)_watchAddressesOfService:(const char *)fullName hostName:(const char *)hostName port:(uint16_t)port
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);
    VerifyOrReturn([self _isOnCurrentSharedConnection]);

    _hostAndPortByServiceName[fullName] = { hostName, port };
    if (_addressesByHostName.find(hostName) == _addressesByHostName.end()) {
        DNSServiceRef addressResolver = sSharedResolverConnection;
        DNSServiceErrorType dnsError = DNSServiceGetAddrInfo(&addressResolver,
            kDNSServiceFlagsShareConnection,
            kDNSServiceInterfaceIndexAny,
            kDNSServiceProtocol_IPv4 | kDNSServiceProtocol_IPv6,
            hostName,
            AddressCallback,
            reinterpret_cast<void *>(_monitorID));
        if (dnsError != kDNSServiceErr_NoError) {
            MTR_LOG_ERROR("%@ failed to resolve addresses of %s: %" PRId32, self, hostName, dnsError);
            return;
        }
        // _stopMonitoring deallocates it with the service resolvers.
        _resolvers.emplace_back(addressResolver);
        _addressesByHostName[hostName];

        std::string host = hostName;
        uint64_t token = ++_nextAddressWaitToken;
        _hostsAwaitingFirstAddresses[host] = token;
        __weak MTRDeviceConnectivityMonitor * weakSelf = self;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, kFirstAddressesWaitSeconds * NSEC_PER_SEC), sSharedResolverQueue, ^{
            // Declared before the lock so the monitor is released after it is unlocked.
            MTRDeviceConnectivityMonitor * strongSelf;
            std::lock_guard lock(sConnectivityMonitorLock);
            strongSelf = weakSelf;
            VerifyOrReturn(strongSelf != nil && strongSelf->_resolvers.size() != 0);
            auto waiting = strongSelf->_hostsAwaitingFirstAddresses.find(host);
            VerifyOrReturn(waiting != strongSelf->_hostsAwaitingFirstAddresses.end() && waiting->second == token);
            MTR_LOG("%@ no addresses resolved for %s within %llds, reporting without it", strongSelf, host.c_str(), static_cast<long long>(kFirstAddressesWaitSeconds));
            strongSelf->_hostsAwaitingFirstAddresses.erase(waiting);
            [strongSelf _reportAddresses];
        });
    }
    [self _reportAddresses];
}

- (BOOL)startMonitoringWithHandler:(MTRDeviceConnectivityMonitorHandler)handler queue:(dispatch_queue_t)queue
{
    return [self _startWithHandler:handler addressesHandler:nil addressesStoppedHandler:nil queue:queue];
}

- (BOOL)startWatchingAddressesWithHandler:(MTRDeviceConnectivityMonitorAddressesHandler)handler stoppedHandler:(dispatch_block_t)stoppedHandler queue:(dispatch_queue_t)queue
{
    return [self _startWithHandler:nil addressesHandler:handler addressesStoppedHandler:stoppedHandler queue:queue];
}

- (BOOL)_startWithHandler:(MTRDeviceConnectivityMonitorHandler _Nullable)handler addressesHandler:(MTRDeviceConnectivityMonitorAddressesHandler _Nullable)addressesHandler addressesStoppedHandler:(dispatch_block_t _Nullable)addressesStoppedHandler queue:(dispatch_queue_t)queue
{
    // Initialize sSharedResolverQueue on first use
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        sSharedResolverQueue = dispatch_queue_create("MTRDeviceConnectivityMonitor", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    });

    __block BOOL result = NO;

    // Run entire function on sSharedResolverQueue to maintain lock ordering (queue → lock)
    // and avoid deadlocks with callbacks that also use this pattern.
    dispatch_sync(sSharedResolverQueue, ^{
        // Declared before the lock so the discarded monitors are released after it is unlocked.
        NSArray<MTRDeviceConnectivityMonitor *> * monitorsToRelease;
        std::lock_guard lock(sConnectivityMonitorLock);

        _monitorHandler = handler;
        _addressesHandler = addressesHandler;
        _addressesStoppedHandler = addressesStoppedHandler;
        _handlerQueue = queue;

        MTR_LOG("%@ start connectivity monitoring for %@ (current monitoring objects: %lu)", self, _instanceName, static_cast<unsigned long>(sConnectivityMonitorCount));

        // If there's already a resolver running, just return
        if (_resolvers.size() != 0) {
            MTR_LOG("%@ connectivity monitor already running", self);
            result = YES;
            return;
        }

        if ([MTRDeviceConnectivityMonitor _sharedResolverConnectionSocketClosed] || IsDaemonConnectionLost([self _createResolvers])) {
            MTR_LOG_ERROR("%@ shared resolver connection lost its dns-sd daemon, discarding it", self);
            monitorsToRelease = [MTRDeviceConnectivityMonitor _discardSharedResolverConnection];
            [self _createResolvers];
        }

        if (_resolvers.size() != 0) {
            result = YES;
            return;
        }

        // No resolvers created - clear handler and return failure
        MTR_LOG_ERROR("%@ failed to create any resolvers for %@", self, _instanceName);
        _monitorHandler = nil;
        _addressesHandler = nil;
        _addressesStoppedHandler = nil;
        _handlerQueue = nil;
        result = NO;
    });

    return result;
}

- (void)_clearResolvers:(std::vector<DNSServiceRef>)resolversToCleanUp
{
    if (resolversToCleanUp.empty()) {
        return;
    }

    // Deallocate DNS resources on correct queue
    dispatch_async(sSharedResolverQueue, ^{
        for (auto & resolver : resolversToCleanUp) {
            DNSServiceRefDeallocate(resolver);
        }

        // Check if we should do linger cleanup
        std::lock_guard lock(sConnectivityMonitorLock);
        if (!sConnectivityMonitorCount) {
            NSUInteger generationAtSchedule = sSharedResolverLingerGeneration;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, kSharedConnectionLingerIntervalSeconds * NSEC_PER_SEC), sSharedResolverQueue, ^{
                std::lock_guard lock(sConnectivityMonitorLock);
                if (!sConnectivityMonitorCount && sSharedResolverConnection && sSharedResolverLingerGeneration == generationAtSchedule) {
                    MTR_LOG("MTRDeviceConnectivityMonitor: Closing shared resolver connection");
                    DNSServiceRefDeallocate(sSharedResolverConnection);
                    sSharedResolverConnection = NULL;
                }
            });
        }
    });
}

- (void)_stopMonitoring
{
    os_unfair_lock_assert_owner(&sConnectivityMonitorLock);

    for (NSString * hostName in _connectionsByHostname) {
        nw_connection_cancel(_connectionsByHostname[hostName]);
    }
    [_connectionsByHostname removeAllObjects];

    _monitorHandler = nil;
    _addressesHandler = nil;
    _addressesStoppedHandler = nil;
    _handlerQueue = nil;
    _hostAndPortByServiceName.clear();
    _addressesByHostName.clear();
    _hostsAwaitingFirstAddresses.clear();
    _hostsEndingAddressBatch.clear();
    _addressReportPending = NO;

    if ([self _isOnCurrentSharedConnection]) {
        sConnectivityMonitorCount--;
        auto resolversToCleanUp = std::move(_resolvers);
        [self _clearResolvers:resolversToCleanUp]; // Async DNS cleanup
    }
    // Resolvers on a discarded connection are freed along with it.
    _resolvers.clear();
}

- (void)stopMonitoring
{
    MTR_LOG("%@ stop connectivity monitoring for %@", self, self->_instanceName);
    std::lock_guard lock(sConnectivityMonitorLock);
    [self _stopMonitoring]; // Now fully synchronous state clearing
}

#pragma mark - Testing Support

- (uintptr_t)monitorID
{
    return _monitorID;
}

#ifdef DEBUG
+ (BOOL)unitTestHasActiveSharedConnection
{
    std::lock_guard lock(sConnectivityMonitorLock);
    return sSharedResolverConnection != NULL;
}

+ (NSUInteger)unitTestActiveMonitorCount
{
    std::lock_guard lock(sConnectivityMonitorLock);
    return sConnectivityMonitorCount;
}

+ (NSUInteger)unitTestSharedConnectionGeneration
{
    std::lock_guard lock(sConnectivityMonitorLock);
    return sSharedResolverConnection ? sSharedResolverConnectionGeneration : 0;
}

+ (int)unitTestSharedConnectionSocket
{
    std::lock_guard lock(sConnectivityMonitorLock);
    return sSharedResolverConnection ? DNSServiceRefSockFD(sSharedResolverConnection) : -1;
}

+ (void)unitTestDisconnectSharedConnectionFromDaemon
{
    std::lock_guard lock(sConnectivityMonitorLock);
    if (sSharedResolverConnection) {
        shutdown(DNSServiceRefSockFD(sSharedResolverConnection), SHUT_RDWR);
    }
}

- (NSArray<NSString *> *)unitTestWatchedHostNames
{
    std::lock_guard lock(sConnectivityMonitorLock);
    NSMutableArray<NSString *> * hostNames = [NSMutableArray array];
    for (auto & [hostName, addresses] : _addressesByHostName) {
        [hostNames addObject:[NSString stringWithUTF8String:hostName.c_str()]];
    }
    return hostNames;
}

- (void)unitTestWatchService:(NSString *)serviceName hostName:(NSString *)hostName port:(uint16_t)port
{
    std::lock_guard lock(sConnectivityMonitorLock);
    [self _watchAddressesOfService:serviceName.UTF8String hostName:hostName.UTF8String port:port];
}

- (void)unitTestHandleIPv6Address:(NSString *)address ofHost:(NSString *)hostName interfaceIndex:(uint32_t)interfaceIndex added:(BOOL)added moreComing:(BOOL)moreComing
{
    struct sockaddr_in6 sockAddress = {};
    sockAddress.sin6_len = sizeof(sockAddress);
    sockAddress.sin6_family = AF_INET6;
    VerifyOrDie(inet_pton(AF_INET6, address.UTF8String, &sockAddress.sin6_addr) == 1);
    std::lock_guard lock(sConnectivityMonitorLock);
    [self handleAddress:reinterpret_cast<const struct sockaddr *>(&sockAddress) ofHost:hostName.UTF8String interfaceIndex:interfaceIndex added:added moreComing:moreComing];
}

+ (void)unitTestCloseIdleSharedConnection
{
    if (!sSharedResolverQueue) {
        return;
    }
    dispatch_sync(sSharedResolverQueue, ^{
        std::lock_guard lock(sConnectivityMonitorLock);
        if (sSharedResolverConnection && !sConnectivityMonitorCount) {
            DNSServiceRefDeallocate(sSharedResolverConnection);
            sSharedResolverConnection = NULL;
        }
    });
}
#endif

@end
