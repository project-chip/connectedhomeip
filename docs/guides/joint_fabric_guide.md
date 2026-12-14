# Joint Fabric Guide

-   [Joint Fabric Guide](#joint-fabric-guide)
    -   [Joint Fabric Example Applications](#joint-fabric-example-applications)
        -   [Building the Example Application](#building-the-example-application)
        -   [JF Datastore Node List Persistence](#jf-datastore-node-list-persistence)
    -   [JCM Architecture](#jcm-architecture)
        -   [Components](#components)
        -   [jf-control-app to jf-admin-app RPC Interface](#jf-control-app-to-jf-admin-app-rpc-interface)
        -   [JCM Sequence](#jcm-sequence)
        -   [Device Migration](#device-migration)
        -   [Failure Handling](#failure-handling)
    -   [Bootstrap Joint Fabric Demo on Linux](#bootstrap-joint-fabric-demo-on-linux)
        -   [Initialize Ecosystem A (Vendor ID = 0xFFF1)](#initialize-ecosystem-a-vendor-id--0xfff1)
        -   [Initialize Ecosystem B (Vendor ID = 0xFFF2)](#initialize-ecosystem-b-vendor-id--0xfff2)
    -   [Manually Testing JCM (Joint Commissioning Method)](#manually-testing-jcm-joint-commissioning-method)
        -   [Verify the Joint Fabric after JCM](#verify-the-joint-fabric-after-jcm)
    -   [Unit Testing Joint Fabric](#unit-testing-joint-fabric)

## Joint Fabric Example Applications

jf-control-app and jf-admin-app example applications are provided to demonstrate
the Joint Fabric feature. You can find them in the examples folder.

![matter_joint_fabric](images/matter_joint_fabric.png)

jf-control-app acts as a commissioner and control plane for jf-admin-app. It
also acts as a PKI provider. jf-admin-app acts as an administrator and it holds
an instance of the JF Administrator Cluster and of the JF Datastore Cluster.

First app commissioned by jf-control-app has to be the jf-admin-app (`--anchor`
parameter set to `true` has to be used in the `pairing` command). jf-control-app
will set the `CaseAdminSubject` field of the `AddNOC()` commands to its
Administrator CAT (initial version for this CAT is configurable from
CHIPProjectAppConfig.h). There is only one exception to this rule and that is
when the `jf` parameter is used in the `pairing` command; in this case the
`CaseAdminSubject` field is set to the `Anchor CAT` of the jf-admin-app (for
more details, please refer to the Matter specification, Joint Commissioning
Method (JCM) chapter).

When jf-admin-app is commissioned for the first time by the jf-control-app it is
issued a NOC containing the Administrator CAT and the Anchor CAT. Initial
version of these CATs is configurable (see CHIPProjectAppConfig.h)

Once the jf-admin-app has been commissioned, following `pairing` commands on
jf-control-app will execute only the commissioning subset of steps (e.g.:
through NOC issuance), then the ownership is transferred through RPC to the
jf-admin-app that finalizes the commissioning.

### Building the Example Application

-   Building the Joint Fabric Control Application

    [jf-control-app](https://github.com/project-chip/connectedhomeip/tree/master/examples/jf-control-app/README.md)

-   Building the Joint Fabric Admin Application

    [jf-admin-app](https://github.com/project-chip/connectedhomeip/tree/master/examples/jf-admin-app/linux/README.md)

### JF Datastore Node List Persistence

jf-admin-app keeps the node list of the JF Datastore Cluster in persistent
storage, so the list is restored after a reboot. During standard (non-JCM)
commissioning, jf-admin-app adds the commissionee to the node list as `Pending`.
After `CommissioningComplete` succeeds, jf-admin-app refreshes the node. If
commissioning fails, jf-admin-app removes the node.

The node list is stored as a linked list, with one TLV-encoded storage entry per
node:

| Storage key         | Content                                                                    |
| ------------------- | -------------------------------------------------------------------------- |
| `g/jfds/nl`         | Node ID of the first node in the list                                      |
| `g/jfds/n/<NodeId>` | Node entry (node ID, friendly name, commissioning status) and next node ID |

`<NodeId>` is the 64-bit node ID written as 16 uppercase hex digits. On Linux,
these keys are stored in the file passed with `--KVS` (for example `jfa_a_kvs`).
Deleting that file clears the node list. It also deletes the admin app's fabric
entries, so the admin app must be commissioned again.

## JCM Architecture

The Joint Commissioning Method (JCM) joins two ecosystems into one Joint Fabric.
In the demo, Ecosystem A (Fabric A) is the anchor and Ecosystem B (Fabric B)
joins it: the administrator of Ecosystem B is commissioned into Fabric A, its
ICAC is cross-signed by Ecosystem A, and the devices of Ecosystem B are then
migrated into Fabric A.

### Components

Each ecosystem runs one jf-control-app (JFC) and one jf-admin-app (JFA):

```
        Ecosystem A (anchor, Fabric A)          Ecosystem B (Fabric B)

        +-----------+                            +-----------+
        |   JFC-A   |                            |   JFC-B   |
        | PKI, CLI  |                            | PKI, CLI  |
        +-----+-----+                            +-----+-----+
              | RPC (pw_rpc)                           | RPC (pw_rpc)
        +-----+-----+        Matter (CASE)       +-----+-----+
        |   JFA-A   |<-------------------------->|   JFA-B   |
        | JF Admin  |   Announce / ICAC CSR /    | JF Admin  |
        | Datastore |   AddICAC / Datastore      | Datastore |
        +-----+-----+                            +-----+-----+
              |                                        |
        Fabric-A devices                         Fabric-B devices
        (for example node 2)                     (for example node 22)
```

-   **jf-control-app (JFC)** is the commissioner and the PKI provider of its
    ecosystem. It runs the commissioning steps up to NOC issuance, and it signs
    certificates on request of its JFA: JFC-A cross-signs the ICAC CSR of the
    peer administrator (JFA-B, with the key pair held by JFC-B), and JFC-B
    issues the Fabric-A NOCs of devices migrated into Fabric A.
-   **jf-admin-app (JFA)** is the administrator. It hosts the Joint Fabric
    Administrator cluster and the Joint Fabric Datastore cluster, finalizes
    commissioning after JFC transfers ownership, and drives the JCM exchange
    with the peer JFA over Matter.
-   **JFC and JFA of one ecosystem** talk over a local `pw_rpc` link (the
    `--rpc-server-port` option); they never talk Matter to each other.

### jf-control-app to jf-admin-app RPC Interface

The service is defined in
`examples/common/pigweed/protos/joint_fabric_service.proto`:

-   `TransferOwnership(OwnershipContext)`: JFC hands a commissioned node to JFA
    so that JFA can finalize the commissioning. The request carries the node id,
    whether this is a JCM commissioning (`jcm`), the trusted ICAC public key and
    peer JF Administrator endpoint (JCM only), and the compressed fabric id the
    node's NOC was issued under. JFA rejects the transfer with `Unavailable`
    while it is finalizing another node or migrating devices.
-   `GetStream` / `ResponseStream`: JFC opens a stream on which JFA sends
    requests; JFC answers each one with `ResponseStream`. Each request carries a
    `request_id` that the reply echoes, so a late reply to a request that timed
    out is never taken for a newer one. Transaction types:

| Transaction          | Sent by JFA to its JFC to...                                      |
| -------------------- | ----------------------------------------------------------------- |
| `ICAC_CSR`           | get the ICAC CSR that JFA-B returns in ICACCSRResponse            |
| `CROSS_SIGNED_ICAC`  | have JFC-A sign the ICAC CSR of JFA-B under Fabric A              |
| `JF_MATERIALS`       | install the cross-signed ICAC, Fabric-A RCAC and IPK on JFC-B     |
| `CLEAR_JF_MATERIALS` | discard the JF materials on JFC-B when a JCM attempt is aborted   |
| `DEVICE_NOC`         | have JFC-B issue a Fabric-A NOC from the CSR of a migrated device |

### JCM Sequence

The commands below refer to the
[Manually Testing JCM](#manually-testing-jcm-joint-commissioning-method)
section.

1. JFC-B opens a joint commissioning window on JFA-B
   (`pairing open-joint-commissioning-window`).
2. JFC-A commissions JFA-B into Fabric A with `pairing code ... --jcm true`.
   During commissioning, JFC-A verifies the administrator of Ecosystem B (JCM
   trust verification) and extracts the public key of its ICAC.
3. JFC-A transfers ownership of the new node to JFA-A (`TransferOwnership` with
   `jcm = true`).
4. JFA-A connects to JFA-B on Fabric A and runs the JCM exchange:
    - `AnnounceJointFabricAdministrator`: JFA-B verifies trust against the
      commissioning administrator and records JFA-A as its peer.
    - `ICACCSRRequest`: JFA-B returns an ICAC CSR obtained from JFC-B
      (`ICAC_CSR`).
    - JFA-A has the CSR signed by JFC-A (`CROSS_SIGNED_ICAC`).
    - `AddICAC`: JFA-B validates the cross-signed ICAC against the Fabric-A
      root, stores it and installs the JF materials on JFC-B (`JF_MATERIALS`).
      From now on JFC-B can issue Fabric-A NOCs.
    - `CommissioningComplete`.
5. JFA-B is now an administrator of the Joint Fabric and is listed in the
   AdminList of the JFA-A datastore together with its cross-signed ICAC.

`ICACCSRRequest` and `AddICAC` require a fail-safe armed by JFA-A on Fabric A;
if it expires, JFA-B rolls the attempt back (see
[Failure Handling](#failure-handling)).

### Device Migration

After JCM, JFA-B migrates each of its Fabric-B devices into Fabric A:

1. Connect to the device on Fabric B and arm a fail-safe.
2. `CSRRequest`, then get a Fabric-A NOC for the CSR from JFC-B (`DEVICE_NOC`).
   JFC-B signs it with the cross-signed ICAC and returns the Fabric-A RCAC and
   IPK with it.
3. `AddTrustedRootCertificate` (Fabric-A RCAC) and `AddNOC`.
4. Register the device in the datastore of the anchor JFA-A, send
   `CommissioningComplete`, then refresh the node and confirm it in the anchor
   NodeList.

Migrated devices appear in the JFA-A NodeList with a `Migrated-` friendly name.
New devices that JFC-B commissions after JCM receive a Fabric-A NOC and are
registered in the JFA-A datastore in the same way. The `compressed_fabric_id`
reported in `TransferOwnership` tells JFA-B which fabric a node was actually
commissioned into.

### Failure Handling

-   **One JCM attempt at a time.** JFA-B records the fabric that owns the
    current attempt. An Announce from another fabric is rejected with `Busy`
    while that attempt is in progress, which means its verification is running
    or a fail-safe is armed on the owning fabric. An owner with neither is stale
    and is released by the next Announce.
-   **Fail-safe expiry rolls back.** If the fail-safe of the owning fabric
    expires, JFA-B aborts the attempt, clears the peer state and sends
    `CLEAR_JF_MATERIALS` to JFC-B. The clear is retried until JFC-B confirms
    that the persisted materials are gone.
-   **Busy ownership transfer.** A `TransferOwnership` received while JFA is
    finalizing another node or migrating devices is rejected with `Unavailable`.
    JFC reports it as busy and the pairing has to be run again; the fail-safe of
    the device rolls the unfinalized commissioning back.

## Bootstrap Joint Fabric Demo on Linux

Before following the steps below, cleanup temporary chip files:

```
$ rm -rf /tmp/chip_*
```

### Initialize Ecosystem A (Vendor ID = 0xFFF1)

-   Start jf-admin-app

```
$ cd ~/connectedhomeip/examples/jf-admin-app/linux/out/debug
$ rm -rf jfa_a_kvs && touch jfa_a_kvs
$ ./jfa-app --capabilities 0x4 --passcode 11022033 --discriminator 3840  --secured-device-port 5533 --secured-commissioner-port 5534 --rpc-server-port 33033 --KVS jfa_a_kvs
```

-   Start jf-control-app

```
$ cd ~/connectedhomeip/examples/jf-control-app/out/debug
$ rm -rf jfc_a_storage_directory && mkdir jfc_a_storage_directory
$ ./jfc-app --rpc-server-port 33033 --storage-directory jfc_a_storage_directory --commissioner-vendor-id 0xFFF1
```

-   Commission jf-admin-app

```
>>> pairing onnetwork-long 1 11022033 3840 --anchor true
```

Check for the following logs on the jf-control-app side:

```
>>> [JF] Anchor Administrator commissioned with sucess
```

Make sure that the NOC issued to jf-admin-app contains an Anchor CAT and an
Administrator CAT:

```
>>> operationalcredentials read nocs 1 0
>>> NOCs: 1 entries
$ [TOO]   NOCs: 1 entries
$ [TOO]     [1]: {
$ [[TOO]       Noc: noc_bytes
$ [TOO]       Icac: icac_bytes
$ [TOO]       FabricIndex: 1
$ [TOO]      }
```

Use
[chip-cert](https://github.com/project-chip/connectedhomeip/tree/master/src/tools/chip-cert/README.md)
for decoding noc_bytes:

```
$ chip-cert convert-cert --x509-pem  noc_bytes - | openssl x509 -inform pem -noout -text
```

Check for the Anchor CAT and Administrator CAT in the Subject Field of the NOC:

```
$ Subject: ..., 1.3.6.1.4.1.37244.1.6 = FFFF0001, 1.3.6.1.4.1.37244.1.6 = FFFE0001
```

Check for the "jf-anchor-icac" inside the Subject Field of the ICAC:

```
$ chip-cert convert-cert --x509-pem  icac_bytes - | openssl x509 -inform pem -noout -text
....
Subject: 1.3.6.1.4.1.37244.1.3 = 0000000000000003, OU = jf-anchor-icac
...
```

-   Start the
    [lighting-app](https://github.com/project-chip/connectedhomeip/tree/master/examples/lighting-app/linux/README.md)

```
$ cd ~/connectedhomeip/examples/lighting-app/linux/out/debug
$ rm -rf light_a_kvs && touch light_a_kvs
$ ./chip-lighting-app --capabilities 0x4 --passcode 11022044 --KVS light_a_kvs
```

-   Commission lighting-app

```
>>> pairing onnetwork 2 11022044
```

Check that a Fabric having `AdminVendorID` set to 0xFFF1 has been installed:

```
>>> operationalcredentials read fabrics 2 0
```

Check that an ACL with Subjects field set to the Administrator CAT of
jf-admin-app has been installed:

```
>>> accesscontrol read acl 2 0
```

A `Subjects` field equal to `18446744065119551489` (`FFFFFFFDFFFF0001` in hex)
should be found.

Note: Standard commissioning allows the jf-admin-app to populate the Joint
Fabric Datastore node list in persistent memory. This allows
`jointfabricdatastore read node-list` to report nodes even after a reset of the
jf-admin-app.

Note: Passing `--regular true` to the `pairing` command makes the jf-control-app
complete the whole commissioning itself and no ownership transfer to the
jf-admin-app takes place, so the commissioned node is not added to the Joint
Fabric Datastore node list and nothing is persisted for it on the jf-admin-app
side.

To check what is in the Joint Fabric Datastore, read the node list from the
jf-control-app:

```
>>> jointfabricdatastore read node-list 1 1
```

The jf-admin-app should respond with data similar to the following:

```
[1796374144.646] [2721:2723] [TOO] Endpoint: 1 Cluster: 0x0000_0752 Attribute 0x0000_0006 DataVersion: 2818820348
[1796374144.648] [2721:2723] [TOO]   NodeList: 1 entries
[1796374144.653] [2721:2723] [TOO]     [1]: {
[1796374144.653] [2721:2723] [TOO]       NodeID: 2
[1796374144.653] [2721:2723] [TOO]       FriendlyName: node-0x0000000000000002
[1796374144.653] [2721:2723] [TOO]       CommissioningStatusEntry: {
[1796374144.653] [2721:2723] [TOO]         State: 1
[1796374144.653] [2721:2723] [TOO]         UpdateTimestamp: 0
[1796374144.653] [2721:2723] [TOO]         FailureCode: 0
[1796374144.653] [2721:2723] [TOO]        }
[1796374144.653] [2721:2723] [TOO]      }
```

-   Control the lighting-app

```
>>> onoff toggle 2 1
```

-   Read the Joint Fabric Datastore admin list

```
>>> jointfabricdatastore read admin-list 1 1
```

Only the jf-admin-app of Ecosystem A is listed at this point:

```
[TOO] Endpoint: 1 Cluster: 0x0000_0752 Attribute 0x0000_0007 DataVersion: 3908722751
[TOO]   AdminList: 1 entries
[TOO]     [1]: {
[TOO]       NodeID: 1
[TOO]       FriendlyName: Default JFA Admin
[TOO]       VendorID: 65521
[TOO]       Icac:
[TOO]      }
```

### Initialize Ecosystem B (Vendor ID = 0xFFF2)

-   Start jf-admin-app

```
$ cd ~/connectedhomeip/examples/jf-admin-app/linux/out/debug
$ rm -rf jfa_b_kvs && touch jfa_b_kvs
$ ./jfa-app --capabilities 0x4 --passcode 11022055 --discriminator 3841 --secured-device-port 5555 --secured-commissioner-port 5556 --rpc-server-port 33055 --KVS jfa_b_kvs
```

-   Start jf-control-app

```
$ cd ~/connectedhomeip/examples/jf-control-app/out/debug
$ rm -rf jfc_b_storage_directory && mkdir jfc_b_storage_directory
$ ./jfc-app --rpc-server-port 33055 --storage-directory jfc_b_storage_directory --commissioner-vendor-id 0xFFF2
```

-   Commission jf-admin-app

```
>>> pairing onnetwork-long 11 11022055 3841 --anchor true
```

Check for the following logs on the jf-control-app side:

```
>>> [JF] Anchor Administrator commissioned with success
```

Make sure that the NOC issued to jf-admin-app contains an Anchor CAT and an
Administrator CAT:

```
>>> operationalcredentials read nocs 11 0
>>> NOCs: 1 entries
$ [TOO]   NOCs: 1 entries
$ [TOO]     [1]: {
$ [[TOO]       Noc: noc_bytes
$ [TOO]       Icac: icac_bytes
$ [TOO]       FabricIndex: 1
$ [TOO]      }
```

Use
[chip-cert](https://github.com/project-chip/connectedhomeip/tree/master/src/tools/chip-cert/README.md)
for decoding noc_bytes:

```
$ chip-cert convert-cert --x509-pem  noc_bytes - | openssl x509 -inform pem -noout -text
```

Check for the Anchor CAT and Administrator CAT inside the Subject Field of the
NOC:

```
$ Subject: ..., 1.3.6.1.4.1.37244.1.6 = FFFF0001, 1.3.6.1.4.1.37244.1.6 = FFFE0001
```

Check for the "jf-anchor-icac" inside the Subject Field of the ICAC:

```
$ chip-cert convert-cert --x509-pem  icac_bytes - | openssl x509 -inform pem -noout -text
....
Subject: 1.3.6.1.4.1.37244.1.3 = 0000000000000003, OU = jf-anchor-icac
...
```

-   Start the
    [lighting-app](https://github.com/project-chip/connectedhomeip/tree/master/examples/lighting-app/linux/README.md)

The lighting-app of Ecosystem A already listens on the default port (5540), so
the second lighting-app running on the same Linux host needs its own port and
its own KVS file:

```
$ cd ~/connectedhomeip/examples/lighting-app/linux/out/debug
$ rm -rf light_b_kvs && touch light_b_kvs
$ ./chip-lighting-app --capabilities 0x4 --passcode 11022066 --secured-device-port 5599 --KVS light_b_kvs
```

-   Commission lighting-app

```
>>> pairing onnetwork 22 11022066
```

Check that a Fabric having `AdminVendorID` set to 0xFFF2 has been installed:

```
>>> operationalcredentials read fabrics 22 0
```

Check that an ACL with Subjects field set to the Administrator CAT of
jf-admin-app has been installed:

```
>>> accesscontrol read acl 22 0
```

A `Subjects` field equal to `18446744065119551489` (`FFFFFFFDFFFF0001` in hex)
should be found.

-   Read the Joint Fabric Datastore node list

```
>>> jointfabricdatastore read node-list 11 1
```

```
[TOO]   NodeList: 1 entries
[TOO]     [1]: {
[TOO]       NodeID: 22
[TOO]       FriendlyName: node-0x0000000000000016
[TOO]       CommissioningStatusEntry: {
[TOO]         State: 1
[TOO]         UpdateTimestamp: 0
[TOO]         FailureCode: 0
[TOO]        }
[TOO]      }
```

-   Control the lighting-app

```
>>> onoff toggle 22 1
```

-   Read the Joint Fabric Datastore admin list

```
>>> jointfabricdatastore read admin-list 11 1
```

Only the jf-admin-app of Ecosystem B is listed at this point:

```
[TOO] Endpoint: 1 Cluster: 0x0000_0752 Attribute 0x0000_0007 DataVersion: 1693563072
[TOO]   AdminList: 1 entries
[TOO]     [1]: {
[TOO]       NodeID: 11
[TOO]       FriendlyName: Default JFA Admin
[TOO]       VendorID: 65522
[TOO]       Icac:
[TOO]      }
```

## Manually Testing JCM (Joint Commissioning Method)

Execute all the initialization steps for Ecosystem A and Ecosystem B above.

On the Ecosystem B Joint Fabric Controller application

-   Open Joint Commissioning Window on JF Admin App of Ecosystem B

```
>>> pairing open-joint-commissioning-window 11 1 400 1000 1261
```

Check for the following logs on the jf-admin-app side:

```
>>> [DIS] Advertise commission parameter vendorID=65522 productID=32769 discriminator=1261/04 cm=3 cp=0 jf=14
```

Note: Capture the [manual pairing code]

On the Ecosystem A Joint Fabric Controller application

```
>>> pairing code 10 [manual pairing code] --jcm true
```

For example, with the manual pairing code printed in the previous step:

```
>>> pairing code 10 10918902158 --jcm true
```

Note: Joint Commissioning is triggered explicitly with `--jcm true`. This is the
only path that performs the peer Administrator ICAC trust verification (peer
Admin ICAC public key and trusted ICAC key). A regular commissioning (without
`--jcm true`) skips this verification and relies on the standard commissioning
procedure to perform the ownership transfer to the jf-admin-app.

### Verify the Joint Fabric after JCM

After JCM completes, the jf-admin-app of Ecosystem B (node 10) is registered as
an administrator and starts migrating the devices of Ecosystem B into the Joint
Fabric. The migration runs in the background, one device at a time. Before
running the checks below, wait for the jf-admin-app of Ecosystem B to log, for
the lighting-app (node 22):

```
FinishCurrentMigration: node 0x0000000000000016 migrated successfully
```

`MigrateNextNode: all Fabric-B devices migrated into Fabric A` is logged once
every device has been handled. If a device could not be migrated, the log shows
`FinishCurrentMigration: migration of node 0x... failed: <error>` instead. The
device keeps its Fabric-B credentials. If the failure happened after JFA-A
accepted `AddPendingNode` but before the device accepted `CommissioningComplete`
on Fabric A (for example the device rejected `ArmFailSafe`), the jf-admin-app of
Ecosystem B removes the Pending entry from the JFA-A datastore, so a later
migration of the same node can add it again. It logs:

```
FinishCurrentMigration: removing pending node 0x0000000000000016 from JFA-A datastore
OnMigrationRemovePendingNodeResponse: pending node 0x0000000000000016 removed from JFA-A datastore
```

The node stays in the JFA-A NodeList with `State: 0` (Pending) when this removal
fails (`OnMigrationRemovePendingNodeFailure` or
`Failed to establish connection to ...`), when the jf-admin-app of Ecosystem B
restarted during the migration, or when the device accepted
`CommissioningComplete` but the `RefreshNode` commit gave up. In the last case
the device really is on Fabric A and only the commit is missing. Otherwise a
later migration of the same node is rejected by JFA-A as a duplicate node id, so
remove the Pending entry before retrying, for example from the jf-control-app of
Ecosystem A for node 22: `jointfabricdatastore remove-node 22 1 1`.

The migration can also stop before any device is handled, for example when the
jf-admin-app of Ecosystem B cannot reach the jf-admin-app of Ecosystem A or read
its GroupList to get the Administrator CAT. No per-device line is logged then.
Look instead for an error line starting with `StartDeviceMigration:`,
`kReadAdminCAT:` or `OnReadPeerGroupList`, or for
`Failed to establish connection to ...`.

On the Ecosystem A Joint Fabric Controller application

-   Read the Joint Fabric Datastore node list

```
>>> jointfabricdatastore read node-list 1 1
```

Both lighting-apps are now listed. The migrated device is reported with a
`Migrated-` friendly name:

```
[TOO]   NodeList: 2 entries
[TOO]     [1]: {
[TOO]       NodeID: 2
[TOO]       FriendlyName: node-0x0000000000000002
[TOO]       CommissioningStatusEntry: {
[TOO]         State: 1
[TOO]         UpdateTimestamp: 0
[TOO]         FailureCode: 0
[TOO]        }
[TOO]      }
[TOO]     [2]: {
[TOO]       NodeID: 22
[TOO]       FriendlyName: Migrated-0x0000000000000016
[TOO]       CommissioningStatusEntry: {
[TOO]         State: 1
[TOO]         UpdateTimestamp: 0
[TOO]         FailureCode: 0
[TOO]        }
[TOO]      }
```

-   Control both lighting-apps from Ecosystem A

```
>>> onoff toggle 2 1
>>> onoff toggle 22 1
```

Both commands should succeed.

-   Read the Joint Fabric Datastore admin list

```
>>> jointfabricdatastore read admin-list 1 1
```

The jf-admin-app of Ecosystem B is now listed next to the jf-admin-app of
Ecosystem A, together with its cross-signed ICAC:

```
[TOO]   AdminList: 2 entries
[TOO]     [1]: {
[TOO]       NodeID: 1
[TOO]       FriendlyName: Default JFA Admin
[TOO]       VendorID: 65521
[TOO]       Icac:
[TOO]      }
[TOO]     [2]: {
[TOO]       NodeID: 10
[TOO]       FriendlyName: JFA-B-0x000000000000000A
[TOO]       VendorID: 65535
[TOO]       Icac: 1530010101240201370324140118260480228127...
[TOO]      }
```

-   Check that the ICAC of the jf-admin-app of Ecosystem B is cross-signed by the
    RCAC of Ecosystem A

Read the RCAC of Ecosystem A from the anchor jf-admin-app (node 1):

```
>>> operationalcredentials read trusted-root-certificates 1 0
[TOO]   TrustedRootCertificates: 1 entries
[TOO]     [1]: rcac_a_bytes
```

Convert the Ecosystem A RCAC and the `Icac` of node 10 from the admin list above
(icac_b_bytes) to PEM:

```
$ chip-cert convert-cert --x509-pem rcac_a_bytes rcac_a.pem
$ chip-cert convert-cert --x509-pem icac_b_bytes icac_b.pem
```

The Issuer of the ICAC must be the Subject of the Ecosystem A RCAC, and the
Authority Key Identifier of the ICAC must be the Subject Key Identifier of the
RCAC:

```
$ openssl x509 -in rcac_a.pem -noout -subject -ext subjectKeyIdentifier
$ openssl x509 -in icac_b.pem -noout -issuer -ext authorityKeyIdentifier
```

Finally, verify the signature of the ICAC with the Ecosystem A RCAC:

```
$ openssl verify -CAfile rcac_a.pem icac_b.pem
icac_b.pem: OK
```

If the ICAC is not cross-signed by Ecosystem A (for example, it is still the
original Ecosystem B ICAC), the Issuer differs from the RCAC Subject and
`openssl verify` fails with `unable to get local issuer certificate`.

On the Ecosystem B Joint Fabric Controller application, the same checks should
also succeed. Once the JF materials are installed, jf-control-app of Ecosystem B
runs every command on Fabric A, so use the anchor jf-admin-app (node 1) for the
datastore reads (`jointfabricdatastore read node-list 1 1` and
`jointfabricdatastore read admin-list 1 1`) and the same lighting targets
(`onoff toggle 2 1` and `onoff toggle 22 1`). Node 11 is the Fabric-B node id of
jf-admin-app of Ecosystem B and is no longer reachable from jf-control-app of
Ecosystem B.

### Add a new device from Ecosystem B after JCM

Once JCM is done, a device commissioned by jf-control-app of Ecosystem B joins
the Joint Fabric (Fabric A) directly. The jf-admin-app of Ecosystem B then
registers it in the datastore of the anchor jf-admin-app of Ecosystem A, so both
controllers can see and control it.

-   Start a third lighting-app with its own port and KVS file

```
$ cd ~/connectedhomeip/examples/lighting-app/linux/out/debug
$ rm -rf light_b2_kvs && touch light_b2_kvs
$ ./chip-lighting-app --capabilities 0x4 --passcode 11022077 --discriminator 3842 --secured-device-port 5600 --KVS light_b2_kvs
```

On the Ecosystem B Joint Fabric Controller application

-   Commission the lighting-app as node 33

```
>>> pairing onnetwork-long 33 11022077 3842 --regular true
```

Wait for the jf-admin-app of Ecosystem B to log:

```
OnCommissioningCompleteResponse: registering new node 0x0000000000000021 in anchor JFA-A datastore (peer 0x0000000000000001)
...
FinishDatastoreCommit: new node 0x0000000000000021 Committed in JFA-A
```

If the last line reports `not committed in JFA-A: <error>` instead, the node is
still in the JFA-A NodeList as Pending.

-   Read the Joint Fabric Datastore node list

On either Joint Fabric Controller application, read the node list of the anchor
jf-admin-app (node 1):

```
>>> jointfabricdatastore read node-list 1 1
```

The new lighting-app is listed together with the two lighting-apps from before:

```
[TOO]   NodeList: 3 entries
...
[TOO]     [3]: {
[TOO]       NodeID: 33
[TOO]       FriendlyName: node-0x0000000000000021
[TOO]       CommissioningStatusEntry: {
[TOO]         State: 1
[TOO]         UpdateTimestamp: 0
[TOO]         FailureCode: 0
[TOO]        }
[TOO]      }
```

-   Control the new lighting-app from both controllers

On the Ecosystem A Joint Fabric Controller application:

```
>>> onoff toggle 33 1
```

On the Ecosystem B Joint Fabric Controller application:

```
>>> onoff toggle 33 1
```

Both commands should succeed. To check that the new lighting-app was
commissioned into Fabric A and not into the original Fabric B, compare its
`FabricID` and `RootPublicKey` with the ones of the migrated lighting-app
(node 22):

```
>>> operationalcredentials read fabrics 33 0
>>> operationalcredentials read fabrics 22 0
```

## Unit Testing Joint Fabric

To enable Joint Fabric related unit tests please use the following command:

`gn gen out/test --args="chip_device_config_enable_joint_fabric=true"`
