# Joint Fabric Guide

-   [Joint Fabric Guide](#joint-fabric-guide)
    -   [Joint Fabric Example Applications](#joint-fabric-example-applications)
        -   [Building the Example Application](#building-the-example-application)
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
$ ./jfa-app --capabilities 0x4 --passcode 11022033 --discriminator 3840  --secured-device-port 5533 --rpc-server-port 33033 --KVS jfa_a_kvs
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
[1796374144.653] [2721:2723] [TOO]         State: 0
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
$ ./jfa-app --capabilities 0x4 --passcode 11022055 --discriminator 3841 --secured-device-port 5555 --rpc-server-port 33055 --KVS jfa_b_kvs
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
[TOO]         State: 0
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

Once the JCM steps have completed, the device of Ecosystem B (node 22) has been
migrated into the Joint Fabric and the jf-admin-app of Ecosystem B (node 10) is
registered as an administrator.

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
[TOO]         State: 0
[TOO]         UpdateTimestamp: 0
[TOO]         FailureCode: 0
[TOO]        }
[TOO]      }
[TOO]     [2]: {
[TOO]       NodeID: 22
[TOO]       FriendlyName: Migrated-0x0000000000000016
[TOO]       CommissioningStatusEntry: {
[TOO]         State: 0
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

On the Ecosystem B Joint Fabric Controller application, the same checks
(`jointfabricdatastore read node-list 11 1`, `onoff toggle 2 1`,
`onoff toggle 22 1` and `jointfabricdatastore read admin-list 11 1`) should
also succeed.

## Unit Testing Joint Fabric

To enable Joint Fabric related unit tests please use the following command:

`gn gen out/test --args="chip_device_config_enable_joint_fabric=true"`
