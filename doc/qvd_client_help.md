## Help

This is a static copy of the help. Please invoke `QVD_Client --help` for your latest options:

```


QVD_Client - QVD Client

SYNOPSIS:

  # Launches the GUI interface
  QVD_Client
  # Launch with command line parameters
  QVD_Client [--host qvdhost|--username qvduser|--password qvdpass|...]
  # Launch with qvdclienturi
  QVD_Client qvdclient://<username>:<password>@<host>:<port>/



DESCRIPTION:

  QVD_Client is a Qt-based client for QVD virtual desktop infrastructure.

  Parameter priority (highest wins):
    1. .ini file
    2. Environment variables
    3. qvdclient:// URI (if used as the only argument)
    4. Command line options (if not using qvdclient:// URI)

  INI file location: /home/user/.config/Qindel/QVD_Client.ini
  Log file location: /home/user/.local/share/qvd-client-qt/logs/qvd.log


  Each parameter can be set in the .ini file, as an environment variable, as a command line option, or in a qvdclient:// URI.

EXAMPLES:

  # Set password via environment variable (avoid the password in a `ps` output), and launch the client
  export QVD_PASSWORD=secret
  export QVD_USERNAME=alice
  ./QVD_Client

  # Set host and username via command line
  ./QVD_Client --host qvd.example.com --username alice

  # Use qvdclient:// URI (all options in one string)
  ./QVD_Client 'qvdclient://alice:secret@qvd.example.com:8443/fullscreen=true&audio=true&ssl_no_cert_check=true'

  # .ini file example (QVD_Client.ini):
    [Connection]
    host=qvd.example.com
    username=alice
    password=secret

  # List VMs for a user (output is a JSON array of VMs):
  ./QVD_Client --username demouser@default --password secret --host qvdhost.example.com --list-vms
  [{"blocked":false,"id":10000,"is_application":0,"name":"lxc_linux","protocol":"nx","state":"running"}, ...]

  # Create an authentication token for a user:
  ./QVD_Client --username demouser@default --password secret --host qvdhost.example.com --create-auth-token --ssl-no-cert-check
  {"auth_params_id":10000,"auth_token":"YOUR_TOKEN_HERE"}

  # Connect to a VM using a bearer token (all options in a URI):
  ./QVD_Client 'qvdclient://qvdhost.example.com/?vm_id=10002&vm_protocol=rdp&ssl_no_cert_check=true&token=YOUR_TOKEN_HERE'

  # Authenticate user with a bearer token:
  ./QVD_Client --token "YOUR_TOKEN_HERE" --host qvdhost.example.com --authenticate-user --ssl-no-cert-check
  SSL errors occurred, auto-accepting due to --ssl-no-cert-check or --ssl-save-cert:
    The certificate is self-signed, and untrusted
  {"login":"demouser"}

  # Ping the QVD server (healthcheck):
  ./QVD_Client --host qvdhost.example.com --ping --ssl-no-cert-check
  I am alive!

  # Connect to a VM using RDP (note: when using --connect-to-vm, you must provide --vm-id and --vm-protocol manually, list-vms in this case is not invoked so no protocol info for the vm exists):
  ./QVD_Client --username demouser@default --password mypassword  --host qvdhost.example.com  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check

  # Connect to a VM using NX (requires --vm-protocol):
  ./QVD_Client --username demouser@default --password mypassword  --host qvdhost.example.com  --connect-to-vm --vm-id 10000 --vm-protocol nx

  # Connect to a VM using more than one shared_folder with command line, uri and env var parameters passing
  ./QVD_Client --username demouser@default  --host qvdhost.example.com  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check --shared-folders $HOME/tmp/shared --shared-folders $HOME/tmp/shared2
  ./QVD_Client 'qvdclient://qvdhost.example.com/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_no_cert_check=true&shared_folders='$HOME'/tmp/shared&shared_folders='$HOME'/tmp/shared2'
  QVD_SHARED_FOLDERS=$HOME/shared:$HOME/shared2 ./QVD_Client 'qvdclient://qvdhost.example.com/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_no_cert_check=true'

EXIT STATUS

  The exit status is:
    0  if the operation completed successfully
    1  if there was a general error (e.g., invalid parameters, authentication failure, VM not found)
    2  if there was a socket or network error
    3  if the connection was aborted due to SSL certificate errors


OPTIONS:

Usage: QVD_Client [options]

Options:
  --audio                                          Enable audio
  --audio-compression                              Enable audio compression
  --connection-speed <connection_speed>            Connection speed (modem,
                                                   isdn, adsl, wan, lan, local)
  --environment-variables <environment_variables>  Environment variables
  --fullscreen                                     Fullscreen mode
  --geometry <geometry>                            Window geometry (e.g.
                                                   1024x768)
  --host <host>                                    Server host to connect to
  --keyboard <keyboard>                            Keyboard layout
  --microphone                                     Enable microphone
  --nxagent-extra-args <nxagent_extra_args>        Extra arguments for nxagent
  --nxproxy-extra-args <nxproxy_extra_args>        Extra arguments for nxproxy
  --password <password>                            Login password
  --port <port>                                    Server port
  --printing                                       Enable printing
  --second-factor <second_factor>                  Second factor for
                                                   authentication
  --shared-folders <shared_folders>                Shared folders
  --shared-usb-devices <shared_usb_devices>        Shared USB devices
  --ssl-no-cert-check                              Disable SSL certificate
                                                   verification for testing. Use
                                                   only for development. For
                                                   permanent acceptance, see
                                                   ssl-save-cert.
  --ssl-save-cert                                  Accept and save the incoming
                                                   SSL certificate to the .ini
                                                   file for future connections.
  --timezone <timezone>                            Timezone
  --token <token>                                  Bearer token for
                                                   authentication
  --usb-forwarding                                 Enable USB forwarding
  --username <username>                            Login username
  --vm-id <vm_id>                                  Indicates the vm_id of the
                                                   connection, usually used with
                                                   the --connect-to-vm option.
  --vm-protocol <vm_protocol>                      VM protocol to use for
                                                   connection (nx or rdp),
                                                   default is nx.
  --xfreerdp-extra-args <xfreerdp_extra_args>      Extra arguments for xfreerdp
  --experimental                                   Enable experimental features
  --dialog <dialog type>                           Dialog - type
  --caption <caption>                              Dialog - caption
  --window <window>                                Dialog - window ID
  --message <message>                              Dialog - message
  --local <0 or 1>                                 Dialog - Proxy mode is used
                                                   (ignored)
  --parent <pid>                                   Dialog - nagent's PID
  --display <display>                              Dialog - X11 display
  --list-vms                                       This option authenticates
                                                   the user and returns the list
                                                   of VMs for the user, and
                                                   exits afterwards. Example
                                                   output: [ {
                                                   "is_application":0,
                                                   "name":"user_vm",
                                                   "state":"running",
                                                   "id":10000, "blocked":0,
                                                   "protocol":"nx" } ]
  --list-applications                              List applications available
                                                   for the user (requires
                                                   -username, --password,
                                                   --host)
  --connect-to-vm                                  Connects to the specified
                                                   VM. Endpoint
                                                   /qvd/connect_to_vm to the
                                                   specified VM, requires the
                                                   use of the --vm-id option and
                                                   --vm-protocol option (it uses
                                                   nx if vm-protocol is not
                                                   specified)
  --ping                                           Invokes the /qvd/ping
                                                   endpoint used to run a
                                                   healthcheck
  --stop-vm                                        Stop the specified VM
                                                   (requires --vm-id,
                                                   --username, --password,
                                                   --host)
  --authenticate-user                              Only authenticates the user,
                                                   can be seen as a ping with
                                                   authentication (requires
                                                   --username, --password,
                                                   --host)
  --create-auth-token                              Creates an authentication
                                                   token for the user (requires
                                                   --username, --password,
                                                   --host)
  -h, --help                                       Displays help on commandline
                                                   options.
  --help-all                                       Displays help including Qt
                                                   specific options.
  -v, --version                                    Displays version
                                                   information.

OPTIONS SYNTAX

  This is the exact syntax for each options depending if you specify it in the .ini, command line, qvdclient uri or environment variable:


  - audio: Enable audio
      .ini: audio=[true|false]
      env: QVD_AUDIO=[true|false]
      cli: --audio [true|false]
      uri: audio=[true|false]

  - audio_compression: Enable audio compression
      .ini: audio_compression=[true|false]
      env: QVD_AUDIO_COMPRESSION=[true|false]
      cli: --audio-compression [true|false]
      uri: audio_compression=[true|false]

  - connection_speed: Connection speed (modem, isdn, adsl, wan, lan, local)
      .ini: connection_speed=<int>
      env: QVD_CONNECTION_SPEED=<int>
      cli: --connection-speed <int>
      uri: connection_speed=<int>

  - environment_variables: Environment variables
      .ini: environment_variables=val1, val2, ...
      env: QVD_ENVIRONMENT_VARIABLES=val1:val2:...
      cli: --environment-variables val1 --environment-variables val2 ...
      uri: environment_variables=val1&environment_variables=val2 ...

  - fullscreen: Fullscreen mode
      .ini: fullscreen=[true|false]
      env: QVD_FULLSCREEN=[true|false]
      cli: --fullscreen [true|false]
      uri: fullscreen=[true|false]

  - geometry: Window geometry (e.g. 1024x768)
      .ini: geometry=<width>x<height>
      env: QVD_GEOMETRY=<width>x<height>
      cli: --geometry <width>x<height>
      uri: geometry=<width>x<height>

  - host: Server host to connect to
      .ini: host=<string>
      env: QVD_HOST=<string>
      cli: --host <string>
      uri: host=<string>

  - keyboard: Keyboard layout
      .ini: keyboard=<string>
      env: QVD_KEYBOARD=<string>
      cli: --keyboard <string>
      uri: keyboard=<string>

  - microphone: Enable microphone
      .ini: microphone=[true|false]
      env: QVD_MICROPHONE=[true|false]
      cli: --microphone [true|false]
      uri: microphone=[true|false]

  - nxagent_extra_args: Extra arguments for nxagent
      .ini: nxagent_extra_args=<string>
      env: QVD_NXAGENT_EXTRA_ARGS=<string>
      cli: --nxagent-extra-args <string>
      uri: nxagent_extra_args=<string>

  - nxproxy_extra_args: Extra arguments for nxproxy
      .ini: nxproxy_extra_args=<string>
      env: QVD_NXPROXY_EXTRA_ARGS=<string>
      cli: --nxproxy-extra-args <string>
      uri: nxproxy_extra_args=<string>

  - password: Login password
      .ini: password=<string>
      env: QVD_PASSWORD=<string>
      cli: --password <string>
      uri: password=<string>

  - port: Server port
      .ini: port=<int>
      env: QVD_PORT=<int>
      cli: --port <int>
      uri: port=<int>

  - printing: Enable printing
      .ini: printing=[true|false]
      env: QVD_PRINTING=[true|false]
      cli: --printing [true|false]
      uri: printing=[true|false]

  - second_factor: Second factor for authentication
      .ini: second_factor=<string>
      env: QVD_SECOND_FACTOR=<string>
      cli: --second-factor <string>
      uri: second_factor=<string>

  - shared_folders: Shared folders
      .ini: shared_folders=val1, val2, ...
      env: QVD_SHARED_FOLDERS=val1:val2:...
      cli: --shared-folders val1 --shared-folders val2 ...
      uri: shared_folders=val1&shared_folders=val2 ...

  - shared_usb_devices: Shared USB devices
      .ini: shared_usb_devices
      env: QVD_SHARED_USB_DEVICES
      cli: --shared-usb-devices
      uri: shared_usb_devices

  - ssl_no_cert_check: Disable SSL certificate verification for testing. Use only for development. For permanent acceptance, see ssl-save-cert.
      .ini: ssl_no_cert_check=[true|false]
      env: QVD_SSL_NO_CERT_CHECK=[true|false]
      cli: --ssl-no-cert-check [true|false]
      uri: ssl_no_cert_check=[true|false]

  - ssl_save_cert: Accept and save the incoming SSL certificate to the .ini file for future connections.
      .ini: ssl_save_cert=[true|false]
      env: QVD_SSL_SAVE_CERT=[true|false]
      cli: --ssl-save-cert [true|false]
      uri: ssl_save_cert=[true|false]

  - timezone: Timezone
      .ini: timezone=<string>
      env: QVD_TIMEZONE=<string>
      cli: --timezone <string>
      uri: timezone=<string>

  - token: Bearer token for authentication
      .ini: token=<string>
      env: QVD_TOKEN=<string>
      cli: --token <string>
      uri: token=<string>

  - usb_forwarding: Enable USB forwarding
      .ini: usb_forwarding=[true|false]
      env: QVD_USB_FORWARDING=[true|false]
      cli: --usb-forwarding [true|false]
      uri: usb_forwarding=[true|false]

  - username: Login username
      .ini: username=<string>
      env: QVD_USERNAME=<string>
      cli: --username <string>
      uri: username=<string>

  - vm_id: Indicates the vm_id of the connection, usually used with the --connect-to-vm option.
      .ini: vm_id=<int>
      env: QVD_VM_ID=<int>
      cli: --vm-id <int>
      uri: vm_id=<int>

  - vm_protocol: VM protocol to use for connection (nx or rdp), default is nx.
      .ini: vm_protocol=<string>
      env: QVD_VM_PROTOCOL=<string>
      cli: --vm-protocol <string>
      uri: vm_protocol=<string>

  - xfreerdp_extra_args: Extra arguments for xfreerdp
      .ini: xfreerdp_extra_args=<string>
      env: QVD_XFREERDP_EXTRA_ARGS=<string>
      cli: --xfreerdp-extra-args <string>
      uri: xfreerdp_extra_args=<string>



```
