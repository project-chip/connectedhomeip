#include <protocols/user_directed_commissioning/UserDirectedCommissioning.h>

#include <pw_unit_test/framework.h>

#include <lib/core/CHIPSafeCasts.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/dnssd/TxtFields.h>
#include <lib/support/BufferWriter.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CHIPMemString.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <transport/TransportMgr.h>
#include <transport/raw/MessageHeader.h>
#include <transport/raw/UDP.h>

#include <limits>

using namespace chip;
using namespace chip::Protocols::UserDirectedCommissioning;
using namespace chip::Dnssd;
using namespace chip::Dnssd::Internal;

struct TestUdcMessages : public ::testing::Test
{

    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }
};

ByteSpan GetSpan(char * key)
{
    size_t len = strlen(key);
    // Stop the string from being null terminated to ensure the code makes no assumptions.
    key[len] = '1';
    return ByteSpan(Uint8::from_char(key), len);
}

CHIP_ERROR EncodeIdentificationDeclaration(IdentificationDeclaration & id, System::PacketBufferHandle & payload)
{
    uint8_t idBuffer[IdentificationDeclaration::kUdcTLVDataMaxBytes];
    uint32_t length = id.WritePayload(idBuffer, sizeof(idBuffer));
    VerifyOrReturnError(length != 0, CHIP_ERROR_INTERNAL);

    payload = MessagePacketBuffer::NewWithData(idBuffer, length);
    VerifyOrReturnError(!payload.IsNull(), CHIP_ERROR_NO_MEMORY);

    UserDirectedCommissioningClient client;
    return client.EncodeUDCMessage(payload);
}

class DLL_EXPORT TestCallback : public UserConfirmationProvider, public InstanceNameResolver
{
public:
    void OnUserDirectedCommissioningRequest(UDCClientState state)
    {
        mOnUserDirectedCommissioningRequestCalled = true;
        mState                                    = state;
    }

    void OnCancel(UDCClientState state) {}

    void OnCommissionerPasscodeReady(UDCClientState state) {}

    void OnFixedPasscodeCommissioningReady(UDCClientState state)
    {
        mOnFixedPasscodeCommissioningReadyCalled = true;
        mState                                   = state;
    }

    void FindCommissionableNode(const char * instanceName)
    {
        mFindCommissionableNodeCalled = true;
        mInstanceName                 = instanceName;
    }

    // virtual ~UserConfirmationProvider() = default;
    UDCClientState mState;
    const char * mInstanceName = nullptr;

    bool mOnUserDirectedCommissioningRequestCalled = false;
    bool mOnFixedPasscodeCommissioningReadyCalled  = false;
    bool mFindCommissionableNodeCalled             = false;
};

using DeviceTransportMgr = TransportMgr<Transport::UDP>;

TEST_F(TestUdcMessages, TestUDCServerClients)
{
    UserDirectedCommissioningServer udcServer;
    const char * instanceName1 = "servertest1";

    // test setting UDC Clients
    EXPECT_EQ(nullptr, udcServer.GetUDCClients().FindUDCClientState(instanceName1));
    udcServer.SetUDCClientProcessingState((char *) instanceName1, UDCClientProcessingState::kUserDeclined);
    UDCClientState * state = udcServer.GetUDCClients().FindUDCClientState(instanceName1);
    ASSERT_NE(nullptr, state);
    EXPECT_EQ(UDCClientProcessingState::kUserDeclined, state->GetUDCClientProcessingState());
}

TEST_F(TestUdcMessages, TestUDCServerUserConfirmationProvider)
{
    UserDirectedCommissioningServer udcServer;
    TestCallback testCallback;
    const char * instanceName1 = "servertest1";
    const char * instanceName2 = "servertest2";
    const char * deviceName2   = "device1";
    uint16_t disc2             = 1234;
    UDCClientState * state;

    chip::Inet::IPAddress address;
    chip::Inet::IPAddress::FromString("127.0.0.1", address); // need to populate with something

    // setup for tests
    udcServer.SetUDCClientProcessingState((char *) instanceName1, UDCClientProcessingState::kUserDeclined);

    Dnssd::DiscoveredNodeData discNodeData1;
    discNodeData1.Set<CommissionNodeData>();
    Dnssd::CommissionNodeData & nodeData1 = discNodeData1.Get<CommissionNodeData>();
    nodeData1.port                        = 5540;
    nodeData1.ipAddress[0]                = address;
    nodeData1.numIPs                      = 1;
    Platform::CopyString(nodeData1.instanceName, instanceName1);

    Dnssd::DiscoveredNodeData discNodeData2;
    discNodeData2.Set<CommissionNodeData>();
    Dnssd::CommissionNodeData & nodeData2 = discNodeData2.Get<CommissionNodeData>();
    nodeData2.port                        = 5540;
    nodeData2.ipAddress[0]                = address;
    nodeData2.numIPs                      = 1;
    nodeData2.longDiscriminator           = disc2;
    Platform::CopyString(nodeData2.instanceName, instanceName2);
    Platform::CopyString(nodeData2.deviceName, deviceName2);

    // test empty UserConfirmationProvider
    udcServer.OnCommissionableNodeFound(discNodeData2);
    udcServer.OnCommissionableNodeFound(discNodeData1);
    state = udcServer.GetUDCClients().FindUDCClientState(instanceName1);
    ASSERT_NE(nullptr, state);
    EXPECT_EQ(UDCClientProcessingState::kUserDeclined, state->GetUDCClientProcessingState());
    // test other fields on UDCClientState
    EXPECT_STREQ(state->GetInstanceName(), instanceName1);
    // check that instance2 was found
    state = udcServer.GetUDCClients().FindUDCClientState(instanceName2);
    EXPECT_EQ(nullptr, state);

    // test current state check
    udcServer.SetUDCClientProcessingState((char *) instanceName1, UDCClientProcessingState::kUserDeclined);
    udcServer.SetUDCClientProcessingState((char *) instanceName2, UDCClientProcessingState::kDiscoveringNode);
    udcServer.OnCommissionableNodeFound(discNodeData2);
    udcServer.OnCommissionableNodeFound(discNodeData1);
    state = udcServer.GetUDCClients().FindUDCClientState(instanceName1);
    ASSERT_NE(nullptr, state);
    EXPECT_EQ(UDCClientProcessingState::kUserDeclined, state->GetUDCClientProcessingState());
    state = udcServer.GetUDCClients().FindUDCClientState(instanceName2);
    ASSERT_NE(nullptr, state);
    EXPECT_EQ(UDCClientProcessingState::kPromptingUser, state->GetUDCClientProcessingState());
    // test other fields on UDCClientState
    EXPECT_STREQ(state->GetInstanceName(), instanceName2);
    EXPECT_STREQ(state->GetDeviceName(), deviceName2);
    EXPECT_EQ(state->GetLongDiscriminator(), disc2);
    EXPECT_EQ(state->GetCdPort(), nodeData2.port);
    EXPECT_EQ(state->GetPeerAddress().GetPort(), nodeData2.port);

    // test non-empty UserConfirmationProvider
    udcServer.SetUserConfirmationProvider(&testCallback);
    udcServer.SetUDCClientProcessingState((char *) instanceName1, UDCClientProcessingState::kUserDeclined);
    udcServer.SetUDCClientProcessingState((char *) instanceName2, UDCClientProcessingState::kDiscoveringNode);
    udcServer.OnCommissionableNodeFound(discNodeData1);
    EXPECT_FALSE(testCallback.mOnUserDirectedCommissioningRequestCalled);
    udcServer.OnCommissionableNodeFound(discNodeData2);
    EXPECT_TRUE(testCallback.mOnUserDirectedCommissioningRequestCalled);
    EXPECT_STREQ(testCallback.mState.GetInstanceName(), instanceName2);
}

TEST_F(TestUdcMessages, TestFixedPasscodeReadyRequiresMatchingSource)
{
    UserDirectedCommissioningServer udcServer;
    TestCallback testCallback;
    DeviceTransportMgr transportMgr;
    const char * instanceName = "fixed-ready";

    Inet::IPAddress expectedAddress;
    Inet::IPAddress mismatchedAddress;
    ASSERT_TRUE(Inet::IPAddress::FromString("fd00::1", expectedAddress));
    ASSERT_TRUE(Inet::IPAddress::FromString("fd00::2", mismatchedAddress));

    udcServer.SetUserConfirmationProvider(&testCallback);
    udcServer.SetUDCClientProcessingState(const_cast<char *>(instanceName),
                                          UDCClientProcessingState::kWaitingForFixedPasscodeCommissioningReady);
    UDCClientState * state = udcServer.GetUDCClients().FindUDCClientState(instanceName);
    ASSERT_NE(nullptr, state);

    constexpr uint16_t kOriginalPasePort = 5540;
    constexpr uint16_t kReadyPasePort    = 5550;
    state->SetPeerAddress(Transport::PeerAddress::UDP(expectedAddress, kOriginalPasePort));

    IdentificationDeclaration id;
    id.SetInstanceName(instanceName);
    id.SetFixedPasscodeCommissioningReady(true);
    id.SetCdPort(kReadyPasePort);

    transportMgr.SetSessionManager(&udcServer);

    System::PacketBufferHandle payload;
    ASSERT_EQ(CHIP_NO_ERROR, EncodeIdentificationDeclaration(id, payload));
    transportMgr.HandleMessageReceived(Transport::PeerAddress::UDP(mismatchedAddress, 11100), std::move(payload));

    EXPECT_FALSE(testCallback.mOnFixedPasscodeCommissioningReadyCalled);
    EXPECT_EQ(UDCClientProcessingState::kWaitingForFixedPasscodeCommissioningReady, state->GetUDCClientProcessingState());
    EXPECT_EQ(kOriginalPasePort, state->GetPeerAddress().GetPort());

    ASSERT_EQ(CHIP_NO_ERROR, EncodeIdentificationDeclaration(id, payload));
    transportMgr.HandleMessageReceived(Transport::PeerAddress::UDP(expectedAddress, 11100), std::move(payload));

    EXPECT_TRUE(testCallback.mOnFixedPasscodeCommissioningReadyCalled);
    EXPECT_EQ(UDCClientProcessingState::kObtainingOnboardingPayload, state->GetUDCClientProcessingState());
    EXPECT_EQ(kReadyPasePort, state->GetPeerAddress().GetPort());
}

#if 0
// TODO Fix test below
// the following test case is not reliable (fails on mac, clang platforms for example)
TEST_F(TestUdcMessages, TestUDCServerInstanceNameResolver)
{
    UserDirectedCommissioningServer udcServer;
    UserDirectedCommissioningClient udcClient;
    TestCallback testCallback;
    UDCClientState * state;
    const char * instanceName1 = "servertest1";

    // setup for tests
    auto mUdcTransportMgr = chip::Platform::MakeUnique<DeviceTransportMgr>();
    mUdcTransportMgr->SetSessionManager(&udcServer);
    udcServer.SetInstanceNameResolver(&testCallback);

    // set state for instance1
    udcServer.SetUDCClientProcessingState((char *) instanceName1, UDCClientProcessingState::kUserDeclined);

    // encode our client message
    char nameBuffer[Dnssd::Commission::kInstanceNameMaxLength + 1] = "Chris";
    System::PacketBufferHandle payloadBuf = MessagePacketBuffer::NewWithData(nameBuffer, strlen(nameBuffer));
    udcClient.EncodeUDCMessage(payloadBuf);

    // prepare peerAddress for handleMessage
    Inet::IPAddress commissioner;
    Inet::IPAddress::FromString("127.0.0.1", commissioner);
    uint16_t port                      = 11100;
    Transport::PeerAddress peerAddress = Transport::PeerAddress::UDP(commissioner, port);

    // test OnMessageReceived
    mUdcTransportMgr->HandleMessageReceived(peerAddress, std::move(payloadBuf));

    // check if the state is set for the instance name sent
    state = udcServer.GetUDCClients().FindUDCClientState(nameBuffer);
    ASSERT_NE(nullptr, state);
    EXPECT_EQ(UDCClientProcessingState::kDiscoveringNode, state->GetUDCClientProcessingState());

    // check if a callback happened
    EXPECT_TRUE(testCallback.mFindCommissionableNodeCalled);

    // reset callback tracker so we can confirm that when the
    // same instance name is received, there is no callback
    testCallback.mFindCommissionableNodeCalled = false;

    payloadBuf = MessagePacketBuffer::NewWithData(nameBuffer, strlen(nameBuffer));

    // reset the UDC message
    udcClient.EncodeUDCMessage(payloadBuf);

    // test OnMessageReceived again
    mUdcTransportMgr->HandleMessageReceived(peerAddress, std::move(payloadBuf));

    // verify it was not called
    EXPECT_FALSE(testCallback.mFindCommissionableNodeCalled);

    // next, reset the cache state and confirm the callback
    udcServer.ResetUDCClientProcessingStates();

    payloadBuf = MessagePacketBuffer::NewWithData(nameBuffer, strlen(nameBuffer));

    // reset the UDC message
    udcClient.EncodeUDCMessage(payloadBuf);

    // test OnMessageReceived again
    mUdcTransportMgr->HandleMessageReceived(peerAddress, std::move(payloadBuf));

    // verify it was called
    EXPECT_TRUE(testCallback.mFindCommissionableNodeCalled);
}

#endif

TEST_F(TestUdcMessages, TestUserDirectedCommissioningClientMessage)
{
    char nameBuffer[Dnssd::Commission::kInstanceNameMaxLength + 1] = "Chris";
    System::PacketBufferHandle payloadBuf = MessagePacketBuffer::NewWithData(nameBuffer, strlen(nameBuffer));
    UserDirectedCommissioningClient udcClient;

    // obtain the UDC message
    EXPECT_SUCCESS(udcClient.EncodeUDCMessage(payloadBuf));

    // check the packet header fields
    PacketHeader packetHeader;
    EXPECT_SUCCESS(packetHeader.DecodeAndConsume(payloadBuf));
    EXPECT_FALSE(packetHeader.IsEncrypted());

    // check the payload header fields
    PayloadHeader payloadHeader;
    EXPECT_SUCCESS(payloadHeader.DecodeAndConsume(payloadBuf));
    EXPECT_EQ(payloadHeader.GetMessageType(), to_underlying(MsgType::IdentificationDeclaration));
    EXPECT_EQ(payloadHeader.GetProtocolID(), Protocols::UserDirectedCommissioning::Id);
    EXPECT_FALSE(payloadHeader.NeedsAck());
    EXPECT_TRUE(payloadHeader.IsInitiator());

    // check the payload
    char instanceName[Dnssd::Commission::kInstanceNameMaxLength + 1];
    size_t instanceNameLength = std::min<size_t>(payloadBuf->DataLength(), Dnssd::Commission::kInstanceNameMaxLength);
    EXPECT_SUCCESS(payloadBuf->Read(Uint8::from_char(instanceName), instanceNameLength));
    instanceName[instanceNameLength] = '\0';
    ChipLogProgress(Inet, "UDC instance=%s", instanceName);
    EXPECT_STREQ(instanceName, nameBuffer);
}

TEST_F(TestUdcMessages, TestUDCClients)
{
    UDCClients<3> mUdcClients;
    const char * instanceName1 = "test1";
    const char * instanceName2 = "test2";
    const char * instanceName3 = "test3";
    const char * instanceName4 = "test4";

    // test base case
    UDCClientState * state = mUdcClients.FindUDCClientState(instanceName1);
    ASSERT_EQ(state, nullptr);

    // test max size
    EXPECT_EQ(CHIP_NO_ERROR, mUdcClients.CreateNewUDCClientState(instanceName1, &state));
    EXPECT_EQ(CHIP_NO_ERROR, mUdcClients.CreateNewUDCClientState(instanceName2, &state));
    EXPECT_EQ(CHIP_NO_ERROR, mUdcClients.CreateNewUDCClientState(instanceName3, &state));
    EXPECT_EQ(CHIP_ERROR_NO_MEMORY, mUdcClients.CreateNewUDCClientState(instanceName4, &state));

    // test reset
    mUdcClients.ResetUDCClientStates();
    EXPECT_EQ(CHIP_NO_ERROR, mUdcClients.CreateNewUDCClientState(instanceName4, &state));

    // test find
    EXPECT_EQ(nullptr, mUdcClients.FindUDCClientState(instanceName1));
    EXPECT_EQ(nullptr, mUdcClients.FindUDCClientState(instanceName2));
    EXPECT_EQ(nullptr, mUdcClients.FindUDCClientState(instanceName3));
    state = mUdcClients.FindUDCClientState(instanceName4);
    ASSERT_NE(nullptr, state);

    // test expiry
    state->Reset();
    EXPECT_EQ(nullptr, mUdcClients.FindUDCClientState(instanceName4));

    // test re-activation
    ASSERT_EQ(CHIP_NO_ERROR, mUdcClients.CreateNewUDCClientState(instanceName4, &state));
    System::Clock::Timestamp expirationTime = state->GetExpirationTime();
    state->SetExpirationTime(expirationTime - System::Clock::Milliseconds64(1));
    EXPECT_EQ((expirationTime - System::Clock::Milliseconds64(1)), state->GetExpirationTime());
    mUdcClients.MarkUDCClientActive(state);
    EXPECT_LT((expirationTime - System::Clock::Milliseconds64(1)), state->GetExpirationTime());
}

TEST_F(TestUdcMessages, TestUDCClientState)
{
    UDCClients<3> mUdcClients;
    const char * instanceName1 = "test1";
    Inet::IPAddress address;
    Inet::IPAddress::FromString("127.0.0.1", address);
    uint16_t port              = 333;
    uint16_t longDiscriminator = 1234;
    uint16_t vendorId          = 1111;
    uint16_t productId         = 2222;
    const char * deviceName    = "test name";

    // Rotating ID is given as up to 50 hex bytes
    char rotatingIdString[chip::Dnssd::kMaxRotatingIdLen * 2 + 1];
    uint8_t rotatingId[chip::Dnssd::kMaxRotatingIdLen];
    size_t rotatingIdLen;
    strcpy(rotatingIdString, "92873498273948734534");
    GetRotatingDeviceId(GetSpan(rotatingIdString), rotatingId, &rotatingIdLen);

    // create a Rotating ID longer than kMaxRotatingIdLen
    char rotatingIdLongString[chip::Dnssd::kMaxRotatingIdLen * 4 + 1];
    uint8_t rotatingIdLong[chip::Dnssd::kMaxRotatingIdLen * 2];
    size_t rotatingIdLongLen;
    strcpy(
        rotatingIdLongString,
        "123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890");

    const ByteSpan & value = GetSpan(rotatingIdLongString);
    rotatingIdLongLen      = Encoding::HexToBytes(reinterpret_cast<const char *>(value.data()), value.size(), rotatingIdLong,
                                                  chip::Dnssd::kMaxRotatingIdLen * 2);

    EXPECT_GT(rotatingIdLongLen, chip::Dnssd::kMaxRotatingIdLen);

    // test base case
    UDCClientState * state = mUdcClients.FindUDCClientState(instanceName1);
    ASSERT_EQ(state, nullptr);

    // add a default state
    EXPECT_EQ(CHIP_NO_ERROR, mUdcClients.CreateNewUDCClientState(instanceName1, &state));

    // get the state
    state = mUdcClients.FindUDCClientState(instanceName1);
    ASSERT_NE(nullptr, state);
    EXPECT_STREQ(state->GetInstanceName(), instanceName1);

    state->SetPeerAddress(chip::Transport::PeerAddress::UDP(address, port));
    EXPECT_EQ(port, state->GetPeerAddress().GetPort());

    state->SetDeviceName(deviceName);
    EXPECT_STREQ(state->GetDeviceName(), deviceName);

    state->SetLongDiscriminator(longDiscriminator);
    EXPECT_EQ(longDiscriminator, state->GetLongDiscriminator());

    state->SetVendorId(vendorId);
    EXPECT_EQ(vendorId, state->GetVendorId());

    state->SetProductId(productId);
    EXPECT_EQ(productId, state->GetProductId());

    state->SetRotatingId(rotatingId, rotatingIdLen);
    EXPECT_EQ(rotatingIdLen, state->GetRotatingIdLength());

    const uint8_t * testRotatingId = state->GetRotatingId();
    for (size_t i = 0; i < rotatingIdLen; i++)
    {
        EXPECT_EQ(testRotatingId[i], rotatingId[i]);
    }

    state->SetRotatingId(rotatingIdLong, rotatingIdLongLen);

    EXPECT_EQ(chip::Dnssd::kMaxRotatingIdLen, state->GetRotatingIdLength());

    const uint8_t * testRotatingIdLong = state->GetRotatingId();
    for (size_t i = 0; i < chip::Dnssd::kMaxRotatingIdLen; i++)
    {
        EXPECT_EQ(testRotatingIdLong[i], rotatingIdLong[i]);
    }
}

TEST_F(TestUdcMessages, TestUDCIdentificationDeclaration)
{
    IdentificationDeclaration id;
    IdentificationDeclaration idOut;

    const char * instanceName = "servertest1";
    uint16_t vendorId         = 1111;
    uint16_t productId        = 2222;
    uint16_t port             = 123;
    const char * deviceName   = "device1";
    uint16_t pairingHint      = 33;
    const char * pairingInst  = "Read 6 digit code from screen";
    uint8_t passcodeLength    = 6;

    TargetAppInfo appInfo;

    // Rotating ID is given as up to 50 hex bytes
    char rotatingIdString[chip::Dnssd::kMaxRotatingIdLen * 2 + 1];
    uint8_t rotatingId[chip::Dnssd::kMaxRotatingIdLen];
    size_t rotatingIdLen;
    strcpy(rotatingIdString, "92873498273948734534");
    GetRotatingDeviceId(GetSpan(rotatingIdString), rotatingId, &rotatingIdLen);

    id.SetInstanceName(instanceName);
    id.SetVendorId(vendorId);
    id.SetProductId(productId);
    id.SetDeviceName(deviceName);
    id.SetPairingInst(pairingInst);
    id.SetPairingHint(pairingHint);
    id.SetRotatingId(rotatingId, rotatingIdLen);
    id.SetCdPort(port);

    id.SetNoPasscode(true);

    appInfo.vendorId  = 1;
    appInfo.productId = 9;
    id.AddTargetAppInfo(appInfo);

    appInfo.vendorId  = 2;
    appInfo.productId = 8;
    id.AddTargetAppInfo(appInfo);

    appInfo.vendorId  = 3;
    appInfo.productId = 7;
    id.AddTargetAppInfo(appInfo);

    id.SetCdUponPasscodeDialog(true);
    id.SetCommissionerPasscode(true);
    id.SetCommissionerPasscodeReady(true);
    id.SetPasscodeLength(passcodeLength);
    id.SetFixedPasscodeCommissioningSupported(true);
    id.SetFixedPasscodeCommissioningReady(true);

    EXPECT_TRUE(id.HasDiscoveryInfo());
    EXPECT_STREQ(id.GetInstanceName(), instanceName);
    EXPECT_EQ(vendorId, id.GetVendorId());
    EXPECT_EQ(productId, id.GetProductId());
    EXPECT_EQ(port, id.GetCdPort());
    EXPECT_STREQ(id.GetDeviceName(), deviceName);
    EXPECT_EQ(rotatingIdLen, id.GetRotatingIdLength());
    EXPECT_EQ(memcmp(id.GetRotatingId(), rotatingId, rotatingIdLen), 0);
    EXPECT_EQ(pairingHint, id.GetPairingHint());
    EXPECT_STREQ(id.GetPairingInst(), pairingInst);

    EXPECT_EQ(id.GetNumTargetAppInfos(), 3);
    EXPECT_TRUE(id.GetTargetAppInfo(0, appInfo) && appInfo.vendorId == 1 && appInfo.productId == 9);
    EXPECT_TRUE(id.GetTargetAppInfo(1, appInfo) && appInfo.vendorId == 2 && appInfo.productId == 8);
    EXPECT_TRUE(id.GetTargetAppInfo(2, appInfo) && appInfo.vendorId == 3 && appInfo.productId == 7);
    EXPECT_EQ(id.GetNoPasscode(), true);
    EXPECT_EQ(id.GetCdUponPasscodeDialog(), true);
    EXPECT_EQ(id.GetCommissionerPasscode(), true);
    EXPECT_EQ(id.GetCommissionerPasscodeReady(), true);
    EXPECT_EQ(id.GetPasscodeLength(), passcodeLength);
    EXPECT_TRUE(id.GetFixedPasscodeCommissioningSupported());
    EXPECT_TRUE(id.GetFixedPasscodeCommissioningReady());

    // TODO: add an ip

    uint8_t idBuffer[500];
    id.WritePayload(idBuffer, sizeof(idBuffer));

    // next, parse this object
    EXPECT_SUCCESS(idOut.ReadPayload(idBuffer, sizeof(idBuffer)));

    EXPECT_TRUE(idOut.HasDiscoveryInfo());
    EXPECT_STREQ(idOut.GetInstanceName(), instanceName);
    EXPECT_EQ(vendorId, idOut.GetVendorId());
    EXPECT_EQ(productId, idOut.GetProductId());
    EXPECT_EQ(port, idOut.GetCdPort());
    EXPECT_STREQ(idOut.GetDeviceName(), deviceName);
    EXPECT_EQ(rotatingIdLen, idOut.GetRotatingIdLength());
    EXPECT_EQ(memcmp(idOut.GetRotatingId(), rotatingId, rotatingIdLen), 0);
    EXPECT_STREQ(idOut.GetPairingInst(), pairingInst);
    EXPECT_EQ(pairingHint, idOut.GetPairingHint());

    EXPECT_EQ(id.GetNumTargetAppInfos(), idOut.GetNumTargetAppInfos());
    EXPECT_TRUE(idOut.GetTargetAppInfo(0, appInfo) && appInfo.vendorId == 1 && appInfo.productId == 9);
    EXPECT_TRUE(idOut.GetTargetAppInfo(1, appInfo) && appInfo.vendorId == 2 && appInfo.productId == 8);
    EXPECT_TRUE(idOut.GetTargetAppInfo(2, appInfo) && appInfo.vendorId == 3 && appInfo.productId == 7);

    EXPECT_EQ(id.GetNoPasscode(), idOut.GetNoPasscode());
    EXPECT_EQ(id.GetCdUponPasscodeDialog(), idOut.GetCdUponPasscodeDialog());
    EXPECT_EQ(id.GetCommissionerPasscode(), idOut.GetCommissionerPasscode());
    EXPECT_EQ(id.GetCommissionerPasscodeReady(), idOut.GetCommissionerPasscodeReady());
    EXPECT_EQ(id.GetPasscodeLength(), idOut.GetPasscodeLength());
    EXPECT_EQ(id.GetFixedPasscodeCommissioningSupported(), idOut.GetFixedPasscodeCommissioningSupported());
    EXPECT_EQ(id.GetFixedPasscodeCommissioningReady(), idOut.GetFixedPasscodeCommissioningReady());

    // TODO: remove following "force-fail" debug line
    // NL_TEST_ASSERT(inSuite, rotatingIdLen != id.GetRotatingIdLength());
}

TEST_F(TestUdcMessages, TestUDCIdentificationDeclarationOversizedRotatingId)
{
    IdentificationDeclaration idOut;
    const char * instanceName = "servertest1";

    uint8_t idBuffer[500] = {};
    Platform::CopyString(reinterpret_cast<char *>(idBuffer), Dnssd::Commission::kInstanceNameMaxLength + 1, instanceName);

    size_t offset = Dnssd::Commission::kInstanceNameMaxLength + 1;
    TLV::TLVWriter writer;
    writer.Init(idBuffer + offset, sizeof(idBuffer) - offset);

    TLV::TLVType outerContainerType = TLV::kTLVType_Structure;
    EXPECT_SUCCESS(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerContainerType));

    uint8_t oversizedId[60] = {};
    memset(oversizedId, 0xAB, sizeof(oversizedId));
    EXPECT_SUCCESS(writer.PutBytes(TLV::ContextTag(7), oversizedId, sizeof(oversizedId)));

    EXPECT_SUCCESS(writer.EndContainer(outerContainerType));
    EXPECT_SUCCESS(writer.Finalize());

    size_t totalLen = offset + writer.GetLengthWritten();

    EXPECT_NE(idOut.ReadPayload(idBuffer, totalLen), CHIP_NO_ERROR);
    EXPECT_EQ(idOut.GetRotatingIdLength(), 0u);
}

TEST_F(TestUdcMessages, TestUDCIdentificationDeclarationTruncatedPayload)
{
    IdentificationDeclaration idOut;
    uint8_t idBuffer[5] = { 't', 'e', 's', 't', '\0' };

    EXPECT_EQ(idOut.ReadPayload(idBuffer, sizeof(idBuffer)), CHIP_ERROR_INVALID_MESSAGE_LENGTH);
}

TEST_F(TestUdcMessages, TestUDCIdentificationDeclarationPureHeader)
{
    IdentificationDeclaration idOut;
    const char * instanceName                                       = "servertest1";
    uint8_t idBuffer[Dnssd::Commission::kInstanceNameMaxLength + 1] = {};
    Platform::CopyString(reinterpret_cast<char *>(idBuffer), sizeof(idBuffer), instanceName);

    EXPECT_EQ(idOut.ReadPayload(idBuffer, sizeof(idBuffer)), CHIP_NO_ERROR);
    EXPECT_STREQ(idOut.GetInstanceName(), instanceName);
}

TEST_F(TestUdcMessages, TestUDCIdentificationDeclarationOob)
{
    IdentificationDeclaration idOut;
    uint8_t idBuffer[Dnssd::Commission::kInstanceNameMaxLength + 1];
    memset(idBuffer, 'A', sizeof(idBuffer));

    const char * deviceName = "test-device";
    idOut.SetDeviceName(deviceName);
    EXPECT_STREQ(idOut.GetDeviceName(), deviceName);

    EXPECT_EQ(idOut.ReadPayload(idBuffer, sizeof(idBuffer)), CHIP_NO_ERROR);

    EXPECT_STREQ(idOut.GetDeviceName(), deviceName);

    char expectedInstanceName[Dnssd::Commission::kInstanceNameMaxLength + 1];
    memset(expectedInstanceName, 'A', Dnssd::Commission::kInstanceNameMaxLength);
    expectedInstanceName[Dnssd::Commission::kInstanceNameMaxLength] = '\0';
    EXPECT_STREQ(idOut.GetInstanceName(), expectedInstanceName);
}

TEST_F(TestUdcMessages, TestUDCIdentificationDeclarationTargetAppInfoOverflow)
{
    IdentificationDeclaration id;

    // Add far more target app infos than the fixed array can hold. AddTargetAppInfo must
    // reject the extras instead of writing past the end of mTargetAppInfos.
    uint8_t accepted = 0;
    for (uint16_t i = 0; i < 64; i++)
    {
        TargetAppInfo appInfo;
        appInfo.vendorId  = static_cast<uint16_t>(i + 1);
        appInfo.productId = static_cast<uint16_t>(i + 100);
        if (id.AddTargetAppInfo(appInfo))
        {
            accepted++;
        }
    }

    // The count must be capped and every stored entry must be retrievable.
    EXPECT_EQ(id.GetNumTargetAppInfos(), accepted);
    EXPECT_LT(id.GetNumTargetAppInfos(), 64);
    for (uint8_t i = 0; i < id.GetNumTargetAppInfos(); i++)
    {
        TargetAppInfo appInfo;
        EXPECT_TRUE(id.GetTargetAppInfo(i, appInfo));
        EXPECT_EQ(appInfo.vendorId, static_cast<uint16_t>(i + 1));
        EXPECT_EQ(appInfo.productId, static_cast<uint16_t>(i + 100));
    }
}

// Mirrors IdentificationDeclaration::IdentificationDeclarationTLVTag, which is private.
// Values are positional starting at 1; see UserDirectedCommissioning.h.
namespace {
constexpr uint8_t kTestTargetAppListTag = 9;
constexpr uint8_t kTestTargetAppTag     = 10;
constexpr uint8_t kTestAppVendorIdTag   = 11;
constexpr uint8_t kTestAppProductIdTag  = 12;

// Mirrors IdentificationDeclaration::kMaxTargetAppInfos, which is also private.
constexpr uint8_t kTestMaxTargetAppInfos = 10;
} // namespace

// A TargetAppList carrying more entries than the fixed array holds must be capped by
// ReadPayload rather than stored past the end of mTargetAppInfos. The loop writes into
// mTargetAppInfos directly instead of calling AddTargetAppInfo, so that helper's own
// bound does not cover this path.
TEST_F(TestUdcMessages, TestUDCIdentificationDeclarationTargetAppListOverflow)
{
    constexpr size_t kHeaderLen = Dnssd::Commission::kInstanceNameMaxLength + 1;
    // Comfortably more entries than the array holds.
    constexpr uint16_t kEntries = 14;

    uint8_t payload[kHeaderLen + 512];
    memset(payload, 0, sizeof(payload));
    Platform::CopyString(reinterpret_cast<char *>(payload), kHeaderLen, "instance-name");

    TLV::TLVWriter writer;
    writer.Init(payload + kHeaderLen, sizeof(payload) - kHeaderLen);

    // ReadPayload expects an anonymous structure envelope before any context-tagged element.
    TLV::TLVType envelopeType;
    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, envelopeType), CHIP_NO_ERROR);

    TLV::TLVType listType;
    ASSERT_EQ(writer.StartContainer(TLV::ContextTag(kTestTargetAppListTag), TLV::kTLVType_List, listType), CHIP_NO_ERROR);
    for (uint16_t i = 0; i < kEntries; i++)
    {
        TLV::TLVType structType;
        ASSERT_EQ(writer.StartContainer(TLV::ContextTag(kTestTargetAppTag), TLV::kTLVType_Structure, structType), CHIP_NO_ERROR);
        ASSERT_EQ(writer.Put(TLV::ContextTag(kTestAppVendorIdTag), static_cast<uint16_t>(i + 1)), CHIP_NO_ERROR);
        ASSERT_EQ(writer.Put(TLV::ContextTag(kTestAppProductIdTag), static_cast<uint16_t>(i + 100)), CHIP_NO_ERROR);
        ASSERT_EQ(writer.EndContainer(structType), CHIP_NO_ERROR);
    }
    ASSERT_EQ(writer.EndContainer(listType), CHIP_NO_ERROR);

    ASSERT_EQ(writer.EndContainer(envelopeType), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    IdentificationDeclaration idOut;
    // The parse loop stops consuming the list once the array is full, leaving the remaining
    // entries to be reported as unrecognized tags. The returned status is therefore not the
    // contract under test; the stored count is.
    [[maybe_unused]] CHIP_ERROR err = idOut.ReadPayload(payload, kHeaderLen + writer.GetLengthWritten());

    // The parser must fill the array to capacity and stop there. Asserting equality rather
    // than an upper bound also fails if the list was not parsed at all, which would otherwise
    // satisfy a bound check and skip the verification loop below.
    EXPECT_EQ(idOut.GetNumTargetAppInfos(), kTestMaxTargetAppInfos);

    // Every entry the parser claims to have stored must be readable and correct.
    for (uint8_t i = 0; i < idOut.GetNumTargetAppInfos(); i++)
    {
        TargetAppInfo info;
        EXPECT_TRUE(idOut.GetTargetAppInfo(i, info));
        EXPECT_EQ(info.vendorId, static_cast<uint16_t>(i + 1));
        EXPECT_EQ(info.productId, static_cast<uint16_t>(i + 100));
    }
}

TEST_F(TestUdcMessages, TestUDCCommissionerDeclaration)
{
    CommissionerDeclaration id;
    CommissionerDeclaration idOut;

    CommissionerDeclaration::CdError errorCode = CommissionerDeclaration::CdError::kCaseConnectionFailed;

    id.SetErrorCode(errorCode);
    id.SetNeedsPasscode(true);
    id.SetNoAppsFound(true);
    id.SetPasscodeDialogDisplayed(true);
    id.SetCommissionerPasscode(true);
    id.SetQRCodeDisplayed(true);
    id.SetPasscodeLength(8);
    id.SetFixedPasscodeCommissioningSelected(true);

    EXPECT_EQ(errorCode, id.GetErrorCode());
    EXPECT_EQ(id.GetNeedsPasscode(), true);
    EXPECT_EQ(id.GetNoAppsFound(), true);
    EXPECT_EQ(id.GetPasscodeDialogDisplayed(), true);
    EXPECT_EQ(id.GetCommissionerPasscode(), true);
    EXPECT_EQ(id.GetQRCodeDisplayed(), true);
    EXPECT_EQ(id.GetPasscodeLength(), 8);
    EXPECT_TRUE(id.GetFixedPasscodeCommissioningSelected());

    uint8_t idBuffer[500];
    id.WritePayload(idBuffer, sizeof(idBuffer));

    // next, parse this object
    EXPECT_SUCCESS(idOut.ReadPayload(idBuffer, sizeof(idBuffer)));

    EXPECT_EQ(errorCode, idOut.GetErrorCode());
    EXPECT_EQ(id.GetNeedsPasscode(), idOut.GetNeedsPasscode());
    EXPECT_EQ(id.GetNoAppsFound(), idOut.GetNoAppsFound());
    EXPECT_EQ(id.GetPasscodeDialogDisplayed(), idOut.GetPasscodeDialogDisplayed());
    EXPECT_EQ(id.GetCommissionerPasscode(), idOut.GetCommissionerPasscode());
    EXPECT_EQ(id.GetQRCodeDisplayed(), idOut.GetQRCodeDisplayed());
    EXPECT_EQ(id.GetPasscodeLength(), idOut.GetPasscodeLength());
    EXPECT_EQ(id.GetFixedPasscodeCommissioningSelected(), idOut.GetFixedPasscodeCommissioningSelected());
}

namespace {
// Mirrors CommissionerDeclaration::CommissionerDeclarationTLVTag::kNeedsPasscodeTag, which is private.
constexpr uint8_t kTestCdNeedsPasscodeTag = 2;
} // namespace

TEST_F(TestUdcMessages, TestUDCCommissionerDeclarationWrongFieldType)
{
    uint8_t payload[64];
    TLV::TLVWriter writer;
    writer.Init(payload);

    TLV::TLVType envelopeType;
    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, envelopeType), CHIP_NO_ERROR);
    // NeedsPasscode is a boolean; a string in its place must fail the parse.
    ASSERT_EQ(writer.PutString(TLV::ContextTag(kTestCdNeedsPasscodeTag), "x"), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(envelopeType), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    CommissionerDeclaration cdOut;
    EXPECT_NE(cdOut.ReadPayload(payload, writer.GetLengthWritten()), CHIP_NO_ERROR);
}

TEST_F(TestUdcMessages, TestUDCCommissionerDeclarationTruncatedPayload)
{
    uint8_t payload[64];
    TLV::TLVWriter writer;
    writer.Init(payload);

    TLV::TLVType envelopeType;
    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, envelopeType), CHIP_NO_ERROR);
    ASSERT_EQ(writer.PutBoolean(TLV::ContextTag(kTestCdNeedsPasscodeTag), true), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(envelopeType), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    // Drop the end-of-container marker.
    CommissionerDeclaration cdOut;
    EXPECT_NE(cdOut.ReadPayload(payload, writer.GetLengthWritten() - 1), CHIP_NO_ERROR);

    // Also drop the boolean's tag byte, so the cut lands inside an element and the loop itself ends on an error.
    EXPECT_EQ(cdOut.ReadPayload(payload, writer.GetLengthWritten() - 2), CHIP_ERROR_TLV_UNDERRUN);
}
