/*
 *
 *    Copyright (c) 2022 Project CHIP Authors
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

#include <app/clusters/bindings/PendingNotificationMap.h>
#include <app/clusters/bindings/binding-table.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/Defer.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <pw_unit_test/framework.h>

using namespace chip;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::Binding;

namespace {

class TestPendingNotificationMap : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        static chip::TestPersistentStorageDelegate storage;
        Binding::Table::GetInstance().SetPersistentStorage(&storage);
    }
};

void ClearBindingTable(Binding::Table & table)
{
    auto iter = table.begin();
    while (iter != table.end())
    {
        EXPECT_SUCCESS(table.RemoveAt(iter));
    }
}

void CreateDefaultFullBindingTable(Binding::Table & table)
{
    for (uint8_t i = 0; i < Binding::Table::kMaxBindingEntries; i++)
    {
        EXPECT_SUCCESS(table.Add(Binding::TableEntry(i / 10, i % 5, 0, 0, std::make_optional<ClusterId>(i))));
    }
}

TEST_F(TestPendingNotificationMap, ShutdownReleasesSharedContextOnceAndRejectsReentrantAdds)
{
    Table table;
    struct Record
    {
        PendingNotificationMap * map = nullptr;
        int releases                 = 0;
    } record;
    PendingNotificationMap map(table);
    record.map = &map;
    map.RegisterPendingNotificationContextReleaseHandler([](void * context) {
        auto & result = *static_cast<Record *>(context);
        ++result.releases;
        result.map->Shutdown();
        Platform::UniquePtr<PendingNotificationContext> next(result.map->NewPendingNotificationContext(context));
        ASSERT_NE(next, nullptr);
        EXPECT_EQ(result.map->AddPendingNotification(0, next.get()), CHIP_ERROR_INCORRECT_STATE);
    });
    auto * context = map.NewPendingNotificationContext(&record);
    ASSERT_NE(context, nullptr);
    ASSERT_SUCCESS(map.AddPendingNotification(0, context));
    ASSERT_SUCCESS(map.AddPendingNotification(1, context));
    map.Shutdown();
    map.Shutdown();
    EXPECT_EQ(record.releases, 1);
    EXPECT_EQ(map.begin(), map.end());
}

TEST_F(TestPendingNotificationMap, BulkRemovalDetachesEntriesBeforeReleaseCallbacks)
{
    for (bool byFabric : { false, true })
    {
        TestPersistentStorageDelegate storage;
        Table table;
        table.SetPersistentStorage(&storage);
        ASSERT_SUCCESS(table.Add(TableEntry::ForNode(1, 111, 1, 1, 6)));
        ASSERT_SUCCESS(table.Add(TableEntry::ForNode(1, 111, 1, 2, 6)));
        ASSERT_SUCCESS(table.Add(TableEntry::ForNode(2, 222, 1, 3, 6)));
        struct Record
        {
            PendingNotificationMap * map = nullptr;
            int releases                 = 0;
            static void Released(void * context)
            {
                auto & result = *static_cast<Record *>(context);
                if (++result.releases == 1)
                {
                    result.map->RemoveAllEntriesForNode(ScopedNodeId(222, 2));
                    auto * next = result.map->NewPendingNotificationContext(context);
                    ASSERT_NE(next, nullptr);
                    ASSERT_SUCCESS(result.map->AddPendingNotification(0, next));
                }
            }
        } record;
        PendingNotificationMap map(table);
        record.map = &map;
        map.RegisterPendingNotificationContextReleaseHandler(Record::Released);
        for (uint8_t i = 0; i < 3; ++i)
        {
            auto * context = map.NewPendingNotificationContext(&record);
            ASSERT_NE(context, nullptr);
            ASSERT_SUCCESS(map.AddPendingNotification(i, context));
        }
        if (byFabric)
        {
            map.RemoveAllEntriesForFabric(1);
        }
        else
        {
            map.RemoveAllEntriesForNode(ScopedNodeId(111, 1));
        }
        EXPECT_EQ(record.releases, 3);
        auto it = map.begin();
        ASSERT_NE(it, map.end());
        EXPECT_EQ((*it).mBindingEntryId, 0);
        EXPECT_EQ(++it, map.end());
        map.Shutdown();
        EXPECT_EQ(record.releases, 4);
    }
}

TEST_F(TestPendingNotificationMap, ReentrantInsertionDuringReplacementRejectsTheOuterContext)
{
    Table table;
    struct Record
    {
        PendingNotificationMap * map        = nullptr;
        PendingNotificationContext * nested = nullptr;
        int releases                        = 0;
    } record;
    PendingNotificationMap map(table);
    record.map = &map;
    map.RegisterPendingNotificationContextReleaseHandler([](void * context) {
        auto & result = *static_cast<Record *>(context);
        if (++result.releases == 1)
        {
            Platform::UniquePtr<PendingNotificationContext> nested(result.map->NewPendingNotificationContext(context));
            ASSERT_NE(nested, nullptr);
            ASSERT_SUCCESS(result.map->AddPendingNotification(0, nested.get()));
            result.nested = nested.release();
        }
    });
    auto * original = map.NewPendingNotificationContext(&record);
    ASSERT_NE(original, nullptr);
    ASSERT_SUCCESS(map.AddPendingNotification(0, original));
    {
        auto * replacement = map.NewPendingNotificationContext(&record);
        ASSERT_NE(replacement, nullptr);
        replacement->IncrementConsumersNumber();
        auto release = MakeDefer([&] { replacement->DecrementConsumersNumber(); });
        EXPECT_EQ(map.AddPendingNotification(0, replacement), CHIP_ERROR_INCORRECT_STATE);
        EXPECT_EQ(replacement->GetConsumersNumber(), 1u);
        EXPECT_EQ(record.releases, 1);
        auto it = map.begin();
        ASSERT_NE(it, map.end());
        EXPECT_EQ((*it).mBindingEntryId, 0);
        EXPECT_EQ((*it).mContext, record.nested);
        EXPECT_EQ(++it, map.end());
        map.RemoveEntry(0);
        EXPECT_EQ(map.begin(), map.end());
        EXPECT_EQ(record.releases, 2);
        map.Shutdown();
        EXPECT_EQ(record.releases, 2);
    }
    EXPECT_EQ(record.releases, 3);
}

TEST_F(TestPendingNotificationMap, ReplacementRequiresTheOriginalBindingToRemainLive)
{
    enum class Mutation
    {
        None,
        RemoveOther,
        RemoveOriginal,
        ReuseWithDifferentValues,
        ReuseWithIdenticalValues,
    };
    for (auto mutation : { Mutation::None, Mutation::RemoveOther, Mutation::RemoveOriginal, Mutation::ReuseWithDifferentValues,
                           Mutation::ReuseWithIdenticalValues })
    {
        TestPersistentStorageDelegate storage;
        Table table;
        table.SetPersistentStorage(&storage);
        const auto originalBinding = TableEntry::ForNode(1, 111, 1, 2, 6);
        ASSERT_SUCCESS(table.Add(originalBinding));
        ASSERT_SUCCESS(table.Add(TableEntry::ForNode(2, 222, 3, 4, 6)));
        struct Record
        {
            Table & table;
            TableEntry original;
            Mutation mutation;
            int releases = 0;
        } record{ table, originalBinding, mutation };
        PendingNotificationMap map(table);
        map.RegisterPendingNotificationContextReleaseHandler([](void * context) {
            auto & result = *static_cast<Record *>(context);
            if (++result.releases != 1 || result.mutation == Mutation::None)
            {
                return;
            }
            auto it = result.table.begin();
            if (result.mutation == Mutation::RemoveOther)
            {
                ++it;
            }
            ASSERT_SUCCESS(result.table.RemoveAt(it));
            if (result.mutation == Mutation::ReuseWithIdenticalValues)
            {
                ASSERT_SUCCESS(result.table.Add(result.original));
            }
            else if (result.mutation == Mutation::ReuseWithDifferentValues)
            {
                ASSERT_SUCCESS(result.table.Add(TableEntry::ForNode(3, 333, 5, 6, 8)));
            }
        });
        const uint8_t index = table.begin().GetIndex();
        auto * original     = map.NewPendingNotificationContext(&record);
        ASSERT_NE(original, nullptr);
        ASSERT_SUCCESS(map.AddPendingNotification(index, original));
        auto * replacement = map.NewPendingNotificationContext(&record);
        ASSERT_NE(replacement, nullptr);
        replacement->IncrementConsumersNumber();
        auto release         = MakeDefer([&] { replacement->DecrementConsumersNumber(); });
        const bool stillLive = mutation == Mutation::None || mutation == Mutation::RemoveOther;
        EXPECT_EQ(map.AddPendingNotification(index, replacement), stillLive ? CHIP_NO_ERROR : CHIP_ERROR_INCORRECT_STATE);
        EXPECT_EQ(replacement->GetConsumersNumber(), stillLive ? 2u : 1u);
        EXPECT_EQ(record.releases, 1);
        if (stillLive)
        {
            auto it = map.begin();
            ASSERT_NE(it, map.end());
            EXPECT_EQ((*it).mContext, replacement);
            EXPECT_EQ(++it, map.end());
        }
        else
        {
            EXPECT_EQ(map.begin(), map.end());
        }
        map.Shutdown();
        EXPECT_EQ(record.releases, 1);
    }
}

TEST_F(TestPendingNotificationMap, ReentrantShutdownDuringReplacementRejectsTheNewContext)
{
    Table table;
    struct Record
    {
        PendingNotificationMap * map = nullptr;
        int releases                 = 0;
    } record;
    PendingNotificationMap map(table);
    record.map = &map;
    map.RegisterPendingNotificationContextReleaseHandler([](void * context) {
        auto & result = *static_cast<Record *>(context);
        ++result.releases;
        result.map->Shutdown();
    });
    auto * original = map.NewPendingNotificationContext(&record);
    ASSERT_NE(original, nullptr);
    ASSERT_SUCCESS(map.AddPendingNotification(0, original));
    Platform::UniquePtr<PendingNotificationContext> replacement(map.NewPendingNotificationContext(&record));
    ASSERT_NE(replacement, nullptr);
    EXPECT_EQ(map.AddPendingNotification(0, replacement.get()), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(record.releases, 1);
    EXPECT_EQ(map.begin(), map.end());
}

TEST_F(TestPendingNotificationMap, TestEmptyMap)
{
    PendingNotificationMap pendingMap(Binding::Table::GetInstance());
    EXPECT_EQ(pendingMap.begin(), pendingMap.end());
    chip::ScopedNodeId peer;
    EXPECT_EQ(pendingMap.FindLRUConnectPeer(peer), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestPendingNotificationMap, TestAddRemove)
{
    PendingNotificationMap pendingMap(Binding::Table::GetInstance());
    ClearBindingTable(Binding::Table::GetInstance());
    CreateDefaultFullBindingTable(Binding::Table::GetInstance());
    for (uint8_t i = 0; i < Binding::Table::kMaxBindingEntries; i++)
    {
        EXPECT_EQ(pendingMap.AddPendingNotification(i, nullptr), CHIP_NO_ERROR);
    }
    // Confirm adding in one more element fails
    EXPECT_EQ(pendingMap.AddPendingNotification(Binding::Table::kMaxBindingEntries, nullptr), CHIP_ERROR_NO_MEMORY);

    auto iter = pendingMap.begin();
    for (uint8_t i = 0; i < Binding::Table::kMaxBindingEntries; i++)
    {
        PendingNotificationEntry entry = *iter;
        EXPECT_EQ(entry.mBindingEntryId, i);
        ++iter;
    }
    EXPECT_EQ(iter, pendingMap.end());
    pendingMap.RemoveAllEntriesForNode(chip::ScopedNodeId());
    size_t pendingMapCount = 0;
    for (iter = pendingMap.begin(); iter != pendingMap.end(); ++iter)
    {
        PendingNotificationEntry entry   = *iter;
        Binding::TableEntry bindingEntry = Binding::Table::GetInstance().GetAt(entry.mBindingEntryId);
        pendingMapCount++;
        EXPECT_NE(chip::ScopedNodeId(bindingEntry.nodeId, bindingEntry.fabricIndex), chip::ScopedNodeId());
    }
    EXPECT_EQ(pendingMapCount, Binding::Table::kMaxBindingEntries - 2);
    pendingMap.RemoveAllEntriesForFabric(0);
    pendingMapCount = 0;
    for (iter = pendingMap.begin(); iter != pendingMap.end(); ++iter)
    {
        PendingNotificationEntry entry   = *iter;
        Binding::TableEntry bindingEntry = Binding::Table::GetInstance().GetAt(entry.mBindingEntryId);
        pendingMapCount++;
        EXPECT_NE(bindingEntry.fabricIndex, 0);
    }
    EXPECT_EQ(pendingMapCount, Binding::Table::kMaxBindingEntries - 10);
    const FabricIndex maxFabricIndex = static_cast<FabricIndex>(Binding::Table::kMaxBindingEntries / 10);
    for (FabricIndex index = 1; index <= maxFabricIndex; index++)
    {
        pendingMap.RemoveAllEntriesForFabric(index);
    }
    EXPECT_EQ(pendingMap.begin(), pendingMap.end());
}

TEST_F(TestPendingNotificationMap, TestLRUEntry)
{
    PendingNotificationMap pendingMap(Binding::Table::GetInstance());
    ClearBindingTable(Binding::Table::GetInstance());
    CreateDefaultFullBindingTable(Binding::Table::GetInstance());
    EXPECT_EQ(pendingMap.AddPendingNotification(0, nullptr), CHIP_NO_ERROR);
    EXPECT_EQ(pendingMap.AddPendingNotification(1, nullptr), CHIP_NO_ERROR);
    EXPECT_EQ(pendingMap.AddPendingNotification(5, nullptr), CHIP_NO_ERROR);
    EXPECT_EQ(pendingMap.AddPendingNotification(7, nullptr), CHIP_NO_ERROR);
    EXPECT_EQ(pendingMap.AddPendingNotification(11, nullptr), CHIP_NO_ERROR);

    chip::ScopedNodeId node;

    EXPECT_EQ(pendingMap.FindLRUConnectPeer(node), CHIP_NO_ERROR);
    EXPECT_EQ(node.GetFabricIndex(), 0u);
    EXPECT_EQ(node.GetNodeId(), 1u);

    pendingMap.RemoveEntry(1);
    EXPECT_EQ(pendingMap.FindLRUConnectPeer(node), CHIP_NO_ERROR);
    EXPECT_EQ(node.GetFabricIndex(), 0u);
    EXPECT_EQ(node.GetNodeId(), 0u);

    pendingMap.RemoveAllEntriesForFabric(0);
    EXPECT_EQ(pendingMap.FindLRUConnectPeer(node), CHIP_NO_ERROR);
    EXPECT_EQ(node.GetFabricIndex(), 1u);
    EXPECT_EQ(node.GetNodeId(), 1u);
}

} // namespace
