[[_TOC_]]

## GitLab Issue Template: QVD_Client Test Matrix

### Summary

This issue tracks comprehensive testing of QVD_Client across supported platforms and functionalities. Please fill out the matrix below for each OS/distribution and feature set.

TODO:
- Automated testing. See if robotest, ansible, ...
- Gherkin / Karate definition?

---

### Instructions
- For each OS/distribution, run the QVD_Client in GUI, command line, and via qvdclient:// URI.
- For each mode, check off each test case above as you verify functionality.
- Add notes, screenshots, or error logs for any failures or unexpected behavior.
- If a feature is not supported on a platform, mark as N/A and explain.

---

### Additional Notes
- Please ensure you are using the latest build of QVD_Client.
- Report any regressions or missing features compared to previous releases.
- If you encounter issues, provide steps to reproduce and relevant logs.

---


### Server and credentials

| Version |Server             | Username         | Password            |
|---------|-------------------|------------------|---------------------|
| 5.1     | qvdhost-winrhel10 | demouser@default | $QVD_DEMO_PASSWORD  |
| 4.2.0   | qvdhost-4-2-0     | qvd-demo         | $QVD_DEMO_PASSWORD2 |


The passwords are not kept in this repository: ask the QVD team for the test credentials.

### Test Matrix
| OS / Distribution | GUI Client | Command Line | qvdclient:// URI |
|-------------------|------------|--------------|------------------|
| Windows           | [ ]        | [ ]          | [ ]              |
| Linux (Ubuntu)    | [ ]        | [ ]          | [ ]              |
| MacOSX            | [ ]        | [ ]          | [ ]              |

### Test Cases

Test the QVD_Client 5.x with installation of QVD 4.x and QVD 5.x

- [ ] Certificate test
- [ ] Language test
- [ ] **Basic test**: username, password, host, port
  - [ ] Run NX test
  - [ ] Run xfreerdp test
- [ ] **Remember password**: Only in Gui
- [ ] **Restart session**
- [ ] **Printing**
- [ ] **Full screen**
- [ ] **Audio**
- [ ] **Microphone**
- [ ] **Shared folders**
- [ ] **Shared USB**



#### Certificate test

- [ ] Connect to self signed certificate server
- [ ] Connect accept connection temporarily
- [ ] Connect to self signed certificate server
- [ ] Connect accept connection permanently
- [ ] Connect to self signed certificate server

Command line recipe

```shell
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Inject the password via env variable
$ export QVD_PASSWORD=$QVD_DEMO_PASSWORD
# Should return error
$ ./QVD_Client --username demouser@default --host qvdhost-winrhel10 --list-vms 
SSL certificate verification failed:
  The certificate is self-signed, and untrusted
Connection aborted due to SSL errors. To ignore SSL errors, use --ssl-no-cert-check or --ssl-save-cert.
# Should work
./QVD_Client --username demouser@default --host qvdhost-winrhel10 --list-vms --ssl-no-cert-check 
SSL errors occurred, auto-accepting due to --ssl-no-cert-check or --ssl-save-cert:
  The certificate is self-signed, and untrusted
[{"blocked":false,"id":10000,"is_application":0,"name":"lxc_linux","protocol":"nx","state":"running"},{"blocked":false,"id":10001,"is_application":0,"name":"kvm_linux","protocol":"nx","state":"stopped"},{"blocked":false,"id":10002,"is_application":0,"name":"kvm_windows","protocol":"rdp","state":"running"},{"blocked":false,"id":10004,"is_application":0,"name":"lxc_rdp_linux","protocol":"rdp","state":"running"}]
# Should still fail
./QVD_Client --username demouser@default --host qvdhost-winrhel10 --list-vms
# Should work
./QVD_Client --username demouser@default --host qvdhost-winrhel10 --list-vms --ssl-save-cert
# Should now work
./QVD_Client --username demouser@default --host qvdhost-winrhel10 --list-vms
# Review ssl entry
cat $XDG_CONFIG_HOME/Qindel/QVD_Client.ini 
```

qvdclient uri recipe

```
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Inject the password via env variable
$ export QVD_PASSWORD=$QVD_DEMO_PASSWORD
# Should return error
$ ./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10000&vm_protocol=nx&username=demouser@default'
# work
$ ./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_no_cert_check=true' 
# Should return error
$ ./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10000&vm_protocol=nx&username=demouser@default'
# work
$ ./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_save_cert=true' 
# work
$ ./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10000&vm_protocol=nx&username=demouser@default'
```

#### NX tests

Tested in QVD 4.2 and QVD 5.x

- [ ] Connect to desktop. Open an application
- [ ] Close QVD Client window
- [ ] Connect again. The application should still be there
- [ ] Logoff
- [ ] Start new connection. The application is no longer there


Command line recipe

```
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Inject the password via env variable
$ export QVD_PASSWORD=$QVD_DEMO_PASSWORD
# work
./QVD_Client --username demouser@default  --host qvdhost-winrhel10  --connect-to-vm --vm-id 10000 --vm-protocol nx --ssl-no-cert-check
```

qvdclient uri recipe

```
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Inject the password via env variable
$ export QVD_PASSWORD=$QVD_DEMO_PASSWORD
# work
$ ./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_no_cert_check=true' 
```

#### xfreerdp tests

Tested only in QVD 5.x

- [ ] Connect to desktop. Open an application
- [ ] Close QVD Client window
- [ ] Connect again. The application should still be there
- [ ] Logoff
- [ ] Start new connection. The application is no longer there

Command line recipe

```
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Inject the password via env variable
$ export QVD_PASSWORD=$QVD_DEMO_PASSWORD
# work
./QVD_Client --username demouser@default  --host qvdhost-winrhel10  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check
```

qvdclient uri recipe

```
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Inject the password via env variable
$ export QVD_PASSWORD=$QVD_DEMO_PASSWORD
# work
$ ./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10002&vm_protocol=rdp&username=demouser@default&ssl_no_cert_check=true' 
```

#### Language test

```
LANGUAGE=es_ES.UTF-8 ./QVD_Client
LANGUAGE=es_MX.UTF-8 ./QVD_Client
LANGUAGE=en_US.UTF-8 ./QVD_Client
```

Test the following windows:

- Login page
- Settings tab
  - Shared folders subtab
  - Environment variables subtab
  - USB sub tab
- Version tab
- Certificate error window
- VM list window


#### Remember password



```
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Set username, password and server and click on remember password
$ ./QVD_Client
# Logout
$ cat $XDG_CONFIG_HOME/Qindel/QVD_Client.ini 
# Try to log in again
# Stop client and launch again
$ ./QVD_Client
# Try to log in again

```

#### Restart session

Test in QVD-4.2
Test in QVD-5.x for windows RDP and linux NX

```
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Set username, password and server and click on restart session
$ ./QVD_Client
# Review uptime in the session
# Review 
```

/label ~"testing" ~"QVD_Client" ~"matrix"
/assign @dev-team

#### Printing

Test printing (default test printing page):

- QVD 4.2
- QVD 5.x in an NX session
- QVD 5.x in an Windows RDP session

#### Restart session

Test login with restart option activated in Gui mode (it does not exist yet in client mode)


- QVD 4.2
- QVD 5.x in an NX session
- QVD 5.x in an Windows RDP session

Validate that the desktop is new


```
export XDG_CONFIG_HOME=$(mktemp -d)
$ ./QVD_Client
```


#### Full screen

Test full screen mode

- QVD 4.2
- QVD 5.x in an NX session
- QVD 5.x in an Windows RDP session


Command line recipe

```
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Inject the password via env variable
$ export QVD_PASSWORD=$QVD_DEMO_PASSWORD
# work
./QVD_Client --username demouser@default  --host qvdhost-winrhel10  --connect-to-vm --vm-id 10000 --vm-protocol nx --ssl-no-cert-check --fullscreen
# RDP
./QVD_Client --username demouser@default  --host qvdhost-winrhel10  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check --fullscreen
# QVD-4-2-2
./QVD_Client --username qvd-demo  --host qvdhost-4-2-0  --connect-to-vm --vm-id 10001 --vm-protocol nx --ssl-no-cert-check --fullscreen
```

qvdclient uri recipe

```
# Create a new config directory
$ export XDG_CONFIG_HOME=$(mktemp -d)
# Inject the password via env variable
$ export QVD_PASSWORD=$QVD_DEMO_PASSWORD
# work
$ ./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_no_cert_check=true&fullscreen=true' 
# RDP
./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10002&vm_protocol=rdp&username=demouser@default&ssl_no_cert_check=true&fullscreen=true'
# qvd-4-2-0
$ export QVD_PASSWORD=$QVD_DEMO_PASSWORD2
$ ./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_no_cert_check=true&fullscreen=true'
```

#### Audio

Test Audio.


- QVD 4.2
- QVD 5.x in an NX session
- QVD 5.x in an Windows RDP session


```
./QVD_Client --username demouser@default  --host qvdhost-winrhel10  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check --audio
```

```
./QVD_Client 'qvdclient://qvdhost-winrhel10/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_no_cert_check=true&audio=true'
```

In windows test with sound configuration.
```
./QVD_Client --username demouser@default  --host qvdhost-winrhel10  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check --audio
```

#### Shared folder

windows

```
./QVD_Client --username demouser@default  --host qvdhost-winrhel10  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check --shared-folders ~/tmp/shared
```

or with two shares

```
./QVD_Client --username demouser@default  --host qvdhost-winrhel10  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check --shared-folders ~/tmp/shared2 --shared-folders ~/tmp/shared
```

Linux


```
./QVD_Client 'qvdclient://qvdhost-4-2-0:8443/?vm_id=10001&vm_protocol=nx&username=qvd-demo&ssl_no_cert_check=true&shared_folders=~/tmp/shared'
```

#### Test usb

To be defined, once the usb is implemented in QVD_Client
