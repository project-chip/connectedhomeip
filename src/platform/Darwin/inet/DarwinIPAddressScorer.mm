/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

#include "DarwinIPAddressScorer.h"

#include <dispatch/dispatch.h>

#include <inet/IPAddress.h>
#include <inet/RouteLookup.h>
#include <lib/dnssd/IPAddressSorter.h>
#include <lib/dnssd/RFC6724IPAddressScorer.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip {
namespace DeviceLayer {
    namespace Internal {

        namespace {

            class DarwinIPAddressScorer final : public Dnssd::IPAddressSorter::RFC6724IPAddressScorer {
            public:
                PrecedenceValue Precedence(const Inet::IPAddress & address, const Inet::RouteLookupResult & route) override
                {
                    // Ranking by the transport of the interface in `route`
                    // needs a public API that gives an interface's transport
                    // from its index or name.
                    return RFC6724IPAddressScorer::Precedence(address, route);
                }
            };

        } // namespace

        void InstallDarwinIPAddressScorer()
        {
            static dispatch_once_t sOnceToken;
            dispatch_once(&sOnceToken, ^{
                Dnssd::IPAddressSorter::SetIPAddressScorer(new DarwinIPAddressScorer());
                ChipLogProgress(Inet, "Darwin IP address scorer installed");
            });
        }

    } // namespace Internal
} // namespace DeviceLayer
} // namespace chip
