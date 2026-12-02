
var targetDirectoryPage = null;



setupFirewall = function() {

	netsh = "netsh.exe"
	vcxsrv = "@TargetDir@\\VcxSrv\\VcxSrv.exe"

	console.log("Setting up firewall rules");

	// QVD doesn't require any remote access to VcxSrv, but it doesn't seem to have an option
	// to just listen on localhost. So to avoid it asking the user, we just block it.

	component.addElevatedOperation("Execute", "{0}", netsh, "advfirewall", "firewall", "add", "rule",
                                   "name=QVD VcxSrv - No TCP",
								   "dir=in",
								   "protocol=tcp",
								   "action=block",
								   "program=" + vcxsrv,
								   "description=QVD only requires local access",
								   "UNDOEXECUTE",
								   netsh, "advfirewall", "firewall", "delete", "rule", "name=QVD VcxSrv - No TCP");

	component.addElevatedOperation("Execute", "{0}", netsh, "advfirewall", "firewall", "add", "rule",
                                   "name=QVD VcxSrv - No UDP",
								   "dir=in",
								   "protocol=udp",
								   "action=block",
								   "program=" + vcxsrv,
								   "description=QVD only requires local access",
								   "UNDOEXECUTE",
								   netsh, "advfirewall", "firewall", "delete", "rule", "name=QVD VcxSrv - No UDP"
								   );



}

installVCRedist = function(name, arch, major_version, build, exe_file) {
	// name         : user friendly name for logs
	// major_version: the major version as it appears in the registry key
	// build        : build number of the redist, see below
	// exe          : installer executable
	//
	// To obtain the build number, run vc_redist.x64.exe to be shipped, look at the version number,
	// and take the last value. Eg, version '14.28.29325' => build 29325.



	console.log("Verifying Visual C " + name + " runtime for " + arch + ". We need version " + major_version + ", build " + build + ".");
	var runtime_key = "Runtimes";

	if (major_version < 11) {
		runtime_key = "VCRedist";
	}

	var reg_path = "HKEY_LOCAL_MACHINE\\SOFTWARE\\Wow6432Node\\Microsoft\\VisualStudio\\" + major_version + "\\VC\\" + runtime_key + "\\" + arch;
	console.log("Checking registry key: " + reg_path);


    var registryVC2017x64 = installer.execute("reg", new Array("QUERY", reg_path, "/v", "Installed"))[0];
    var doInstall = false;
    if (!registryVC2017x64) {
		console.log("Visual C runtime not found, will install.");
        doInstall = true;
    } else {
        var bld = installer.execute("reg", new Array("QUERY", reg_path, "/v", "Bld"))[0];

        var elements = bld.split(" ");

        bld = parseInt(elements[elements.length-1]);
		console.log("Visual C runtime build version is " + bld);
        if (bld < build) {
			console.log("Visual C runtime is too old, will install.");
            doInstall = true;
        } else {
			console.log("Visual C runtime is up to date.");
		}
    }

    if (doInstall) {
        //QMessageBox.information("vcRedist.install", "Install VS Redistributables", "The application requires Visual Studio 2017 Redistributables. Please follow the steps to install it now.", QMessageBox.OK);
        var dir = installer.value("TargetDir");
		var inst_exe = dir + "\\" + exe_file;

		// return value 1638 is unknown, but seems to mean a newer version is installed?
		// return value 3010 means a reboot is needed.
		// return value 5100 means a newer version is installed.
		console.log("Will run VC " + name + " redistributable install: " + inst_exe);
		component.addElevatedOperation("Execute", "{0,1638,3010,5100}", inst_exe, "/norestart", "/passive");

		// Remove the redist after the install, not needed anymore.
		component.addOperation("Delete", inst_exe);
    }
}

setupUsbHelperService = function() {
	// Register the privileged QVD USB helper service. It runs as LocalSystem
	// and performs usbipd bind/unbind on behalf of the (non-elevated) client
	// over an ACL-restricted named pipe, so the user never sees a UAC prompt.
	//
	// The installer already runs elevated (installer.gainAdminRights()), so no
	// extra elevation is needed here.
	var helper = "@TargetDir@\\qvdusbhelper.exe";
	var sc = "sc.exe";
	var svcName = "QvdUsbHelper";
	// No spaces on purpose (see qvdusbhelper_service.cpp for the long version):
	// QtIFW's addElevatedOperation reassembles these into a single Windows
	// command line, then something along the way re-splits it, and a
	// space-containing groupName here broke net.exe in practice even quoted
	// -- verified live two different ways (unquoted: "localgroup QVD USB
	// Users Users /add" read as four separate tokens instead of a group name
	// plus a member; quoted: a different net.exe call in this same function
	// still failed on a clean install). Renaming sidesteps the whole
	// quoting question instead of chasing it through another layer.
	var groupName = "QvdUsbUsers";

	console.log("Creating local group '" + groupName + "' for USB helper access");
	// Dedicated local group used in the pipe ACL. Only its members may talk to
	// the helper. We nest the built-in local Users group so the client works
	// out of the box on a single-user endpoint; admins can tighten membership
	// later by editing this group instead of touching the pipe ACL.
	// Exit code 2 = "group already exists", tolerated.
	component.addElevatedOperation("Execute",
	                               "{0,2}", "net.exe", "localgroup", groupName, "/add", "/comment:QVD USB helper authorized users",
	                               "UNDOEXECUTE",
	                               "net.exe", "localgroup", groupName, "/delete");
	// The built-in local "Users" group is named differently on localized Windows
	// (e.g. "Usuarios" on Spanish Windows) so its literal English
	// name can't be passed to net.exe. Resolve it via its well-known SID
	// (S-1-5-32-545, BUILTIN\Users in every locale) to the name the local system
	// actually uses, then nest it with PowerShell's Add-LocalGroupMember (net.exe
	// localgroup can't take a SID directly). "Already a member" is tolerated for
	// idempotent re-runs; any other failure still aborts the install.
	var usersGroupCmd = "$u = (New-Object System.Security.Principal.SecurityIdentifier('S-1-5-32-545'))." +
	                     "Translate([System.Security.Principal.NTAccount]).Value; " +
	                     "try { Add-LocalGroupMember -Group '" + groupName + "' -Member $u -ErrorAction Stop } " +
	                     "catch [Microsoft.PowerShell.Commands.MemberExistsException] { }";
	var usersGroupUndoCmd = "$u = (New-Object System.Security.Principal.SecurityIdentifier('S-1-5-32-545'))." +
	                     "Translate([System.Security.Principal.NTAccount]).Value; " +
	                     "Remove-LocalGroupMember -Group '" + groupName + "' -Member $u -ErrorAction SilentlyContinue";
	component.addElevatedOperation("Execute",
	                               "{0}", "powershell.exe", "-NoProfile", "-NonInteractive", "-Command", usersGroupCmd,
	                               "UNDOEXECUTE",
	                               "powershell.exe", "-NoProfile", "-NonInteractive", "-Command", usersGroupUndoCmd);

	console.log("Registering service " + svcName);
	// sc.exe requires the "key= value" tokens with a space after '=', and (same
	// reasoning as quotedGroupName above) the value itself needs its own quotes
	// whenever it contains a space -- DisplayName's did not, and sc.exe failed
	// with error 1639 "invalid command line" (verified live, reproduced on a
	// clean install).
	component.addElevatedOperation("Execute",
	                               "{0,1073}", sc, "create", svcName,
	                               "binPath= \"" + helper + "\"",
	                               "start= auto",
	                               "obj= LocalSystem",
	                               "DisplayName= \"QVD USB Helper\"",
	                               "UNDOEXECUTE",
	                               sc, "delete", svcName);

	component.addElevatedOperation("Execute",
	                               "{0}", sc, "description", svcName,
	                               "QVD privileged USB/IP helper (bind/unbind without UAC)");

	// Start now; on uninstall, stop it first so the binary can be removed.
	component.addElevatedOperation("Execute",
	                               "{0,1056}", sc, "start", svcName,
	                               "UNDOEXECUTE",
	                               sc, "stop", svcName);
}

installMSI = function(msi_file) {
	var dir = installer.value("TargetDir");
	var inst_msi = dir + "\\" + msi_file;

	console.log("Will install MSI " + msi_file + " redistributable install: " + inst_msi);

	// Three bugs fixed here, all verified live:
	// - "msi_exec" is not a real Windows command -- this always failed with
	//   "Process failed to start: El sistema no puede encontrar el archivo
	//   especificado", silently skipping usbipd-win installation.
	// - inst_msi ("C:/Program Files/QVDProject/...") contains a space and
	//   was passed unquoted -- msiexec failed with error 1619 "this
	//   installation package could not be opened" (it received a truncated
	//   path). Quoting it is safe here: it's the last token on the line, so
	//   there's no adjacent argument for a re-split to swallow into it
	//   (contrast with groupName above, which had this exact problem).
	// - Calling msiexec directly as the elevated child hangs QtIFW forever
	//   even though the MSI itself installs fine (confirmed via Windows
	//   Event Viewer: "Installation completed successfully" while the
	//   installer log never records the Execute operation returning).
	//   msiexec re-execs/hands off to the Windows Installer service
	//   internally, which breaks the parent/child process handle that
	//   QtIFW's elevation helper waits on -- QtIFW never sees a return,
	//   times out, and rolls back the whole install. Wrapping the call in
	//   cmd.exe keeps a stable, directly-monitored parent process and
	//   forwards msiexec's real exit code via ERRORLEVEL.
	component.addElevatedOperation("Execute", "{0,1638,3010,5100}", "cmd", "/c",
	                               "msiexec /qn /i \"" + inst_msi + "\" & exit /b %ERRORLEVEL%");

	component.addOperation("Delete", inst_msi);


}

// --- #120 (per-user install without admin rights) -------------------------
//
// The three privileged prerequisites below (VC++ runtimes, usbipd-win, and
// the QvdUsbHelper service) are machine-wide install steps that always need
// admin rights — see #119, which is meant to move them into a separate MSI
// that IT deploys once via GPO/SCCM. Once that MSI has run on a machine,
// there is nothing left in *this* installer that actually needs elevation,
// so we can skip installer.gainAdminRights() entirely and let QtIFW fall
// back to the per-user TargetDir already declared in config.xml.in
// (@ApplicationsDirUser@, vs. @AdminTargetDir@ which QtIFW only resolves to
// when running elevated).
//
// isVCRedistPresent()/isServiceInstalled() reuse the same detection
// primitives already used by installVCRedist(), just without the install
// side-effect.
//
// Validation status (VM 502, 26-ago-2026, see installer/PERUSER-INSTALL-VALIDATION.md
// for full detail): the unsigned installer built end-to-end from this branch
// with QtIFW 4.6.1. With all four prerequisites present on the VM (VC++ 2010
// x64 Bld 40219, VC++ 2019 x64 Bld 30157, `usbipd` service Running,
// `QvdUsbHelper` service Running — confirmed with the exact `reg query`/
// `sc.exe query` commands this code runs), needsPrivilegedSetup() was
// verified BY INSPECTION to evaluate to false against real registry/service
// state. What could NOT be verified live: actually launching the installer
// as a genuinely unprivileged, interactively-logged-on user and watching for
// (or the absence of) a UAC prompt. The SSH session used for this whole
// validation has no interactive desktop at all (`[System.Environment]::UserInteractive`
// is `False`, no `$env:SESSIONNAME`) — launching the GUI installer this way
// exits silently after `[45] Language: es-ES` with no window, for ANY user,
// admin included. `Start-Process -Credential` as a real non-admin user
// (`qvdmsitest`, created for this test, confirmed NOT in Administradores)
// fails with plain "Acceso denegado" from a non-interactive SSH session; an
// `/IT` (interactive) scheduled task as that user fails with "No se ha
// encontrado el elemento" because nobody is logged on interactively as
// `qvdmsitest` for the task to attach to; RDP (3389) is not reachable from
// outside to open a real interactive session either. This is a lab
// infrastructure gap, not a code issue — see the validation doc for the
// exact commands/errors.
//
// Fixed after independent review: installer.execute() does NOT throw on a
// nonzero exit code (it returns [stdout, exitcode] regardless, and only
// fails to return at all if the program couldn't be launched at all) --
// unlike addElevatedOperation's explicit accepted-exit-code lists used
// elsewhere in this file. `sc.exe query <missing service>` exits 1060 but
// still returns normally, so the exit code has to be checked explicitly;
// checking only "did it throw" always evaluated to "installed".

isVCRedistPresent = function(arch, major_version, build) {
	var runtime_key = "Runtimes";
	if (major_version < 11) {
		runtime_key = "VCRedist";
	}
	var reg_path = "HKEY_LOCAL_MACHINE\\SOFTWARE\\Wow6432Node\\Microsoft\\VisualStudio\\" + major_version + "\\VC\\" + runtime_key + "\\" + arch;
	try {
		var registryVC = installer.execute("reg", new Array("QUERY", reg_path, "/v", "Installed"))[0];
		if (!registryVC) {
			return false;
		}
		var bld = installer.execute("reg", new Array("QUERY", reg_path, "/v", "Bld"))[0];
		var elements = bld.split(" ");
		bld = parseInt(elements[elements.length - 1]);
		return bld >= build;
	} catch (e) {
		return false;
	}
}

isServiceInstalled = function(svcName) {
	try {
		var result = installer.execute("sc.exe", new Array("query", svcName));
		// result is [stdout, exitcode]; sc.exe exits 1060 (and prints to
		// stdout, not stderr) for a service that doesn't exist, without
		// installer.execute() throwing -- so the exit code must be checked
		// explicitly, not just "did this throw".
		return result[1] === 0;
	} catch (e) {
		return false;
	}
}

needsPrivilegedSetup = function() {
	if (systemInfo.productType !== "windows") {
		return false;
	}
	if (!isVCRedistPresent("x64", "10.0", 40219)) return true;
	if (!isVCRedistPresent("x64", "14.0", 29325)) return true;
	// Assumes usbipd-win registers its Windows service as "usbipd" — verify
	// against a real usbipd-win install before relying on this.
	if (!isServiceInstalled("usbipd")) return true;
	if (!isServiceInstalled("QvdUsbHelper")) return true;
	return false;
}

// ----------------------------------------------------------------------------

Component.prototype.createOperations = function() {
	component.createOperations();

	if ( systemInfo.productType === "windows" ) {
		console.log("Creating icon");

		component.addOperation("CreateShortcut",
		                       "@TargetDir@/QVD_Client.exe",
							   "@StartMenuDir@/QVD Client.lnk",
							   "workingDirectory=@TargetDir@",
							   "iconPath=@TargetDir@/QVD_Client.exe",
							   "description=QVD Client");

		component.addOperation("CreateShortcut",
		                       "@TargetDir@/QVD_Client.exe",
							   "@DesktopDir@/QVD Client.lnk",
							   "workingDirectory=@TargetDir@",
							   "iconPath=@TargetDir@/QVD_Client.exe",
							   "description=QVD Client");

		if (component.elevatedInstall) {
			// This is needed for SSL, because the SSL libs are compiled with VC 2010.
			// See https://bugreports.qt.io/browse/QTBUG-78242
			installVCRedist("2010", "x64", "10.0", 40219, "vcredist_x64.exe");

			// This is needed for our code.
			installVCRedist("2019", "x64", "14.0", 29325, "VC_redist.x64.exe");

			// This is for USBIP
			installMSI("usbipd-win_3.0.0.msi");

			// Privileged USB helper service (bind/unbind without UAC prompt).
			setupUsbHelperService();

		// Configure the firewall
		setupFirewall();
	}
}

// This must exist even if empty:
// https://doc.qt.io/qtinstallerframework/scripting.html
function Component() {
	// Fixed after independent review: Component() also runs when this
	// script executes as the maintenance tool (uninstall/modify/update),
	// not just on first install. needsPrivilegedSetup() only makes sense
	// for a fresh per-user-vs-machine-wide decision; for maintenance we
	// don't know whether the existing install is per-user or machine-wide
	// (Program Files), so always elevate there, exactly like the
	// pre-#120 behaviour -- otherwise an update/uninstall of a prior
	// machine-wide install would silently try to touch Program Files
	// without admin rights.
	if (!installer.isInstaller() || needsPrivilegedSetup()) {
		component.elevatedInstall = true;
		installer.gainAdminRights();
	} else {
		component.elevatedInstall = false;
		console.log("Privileged prerequisites already present — installing per-user, no UAC elevation requested.");
	}

	// Fixed after live validation on VM 502 (26-ago-2026, see
	// installer/PERUSER-INSTALL-VALIDATION.md): declaring both <TargetDir>
	// (per-user) and <AdminTargetDir> (machine-wide) in config.xml is NOT
	// enough on Windows for QtIFW to pick the right one -- see the two root
	// causes explained below. So we set the effective TargetDir ourselves
	// here, explicitly, instead of trusting QtIFW's config.xml resolution.
	// This must run before installerLoaded(), which reads
	// installer.value("TargetDir") to prime the target-directory page.
	//
	// Only do this for a FRESH install (installer.isInstaller()). For the
	// maintenance tool (uninstall/modify/update) component.elevatedInstall
	// is also true (see the block above), but that does NOT mean "install
	// root is Program Files" -- it just means "maintenance always elevates".
	// The maintenance tool already knows its real TargetDir (per-user or
	// machine-wide) from its own local config written at install time
	// (readMaintenanceConfigFiles()), so overwriting it here would break
	// uninstall/update of a per-user install by pointing it at Program Files
	// instead of wherever it actually lives.
	if (!installer.isInstaller()) {
		// Maintenance tool: leave TargetDir as-is, already correct.
	} else if (component.elevatedInstall) {
		installer.setValue("TargetDir", installer.value("ApplicationsDir") + "\\QVDProject\\QVD_Client");
	} else {
		// Fixed after live validation on VM 502 (26-ago-2026, see
		// installer/PERUSER-INSTALL-VALIDATION.md): config.xml's <TargetDir>
		// uses @ApplicationsDirUser@ expecting a per-user path (e.g.
		// %LocalAppData%\Programs), but on Windows QtIFW 4.6.1 this variable
		// is NOT actually per-user -- packagemanagercoredata.cpp only
		// differentiates ApplicationsDirUser from ApplicationsDir on macOS;
		// on Windows both resolve to the exact same CSIDL_PROGRAM_FILES
		// value. Confirmed live: with this same install (helper already
		// present, no gainAdminRights() call, no UAC prompt), the wizard
		// still defaulted to "C:/Program Files/...". So @ApplicationsDirUser@
		// in config.xml is effectively dead on Windows and can't be trusted
		// -- we compute the real per-user install root ourselves from
		// %LOCALAPPDATA%, which is the same convention already used by the
		// #131/!82 per-user MSI (installs under
		// %LocalAppData%\Programs\QVDProject\QVD Client), instead of relying
		// on QtIFW's per-platform TargetDir/AdminTargetDir resolution.
		var localAppData = installer.environmentVariable("LOCALAPPDATA");
		installer.setValue("TargetDir", localAppData + "\\Programs\\QVDProject\\QVD_Client");
	}
	component.loaded.connect(this, this.installerLoaded);
}


//////////////////////////////////



Component.prototype.installerLoaded = function()
{
    installer.setDefaultPageVisible(QInstaller.TargetDirectory, false);
    installer.addWizardPage(component, "TargetWidget", QInstaller.TargetDirectory);

    targetDirectoryPage = gui.pageWidgetByObjectName("DynamicTargetWidget");
    targetDirectoryPage.windowTitle = "Choose Installation Directory";
    targetDirectoryPage.description.setText("Please select where the QVD Client will be installed:");
    targetDirectoryPage.targetDirectory.textChanged.connect(this, this.targetDirectoryChanged);
    targetDirectoryPage.targetDirectory.setText(installer.value("TargetDir"));
    targetDirectoryPage.targetChooser.released.connect(this, this.targetChooserClicked);

    gui.pageById(QInstaller.ComponentSelection).entered.connect(this, this.componentSelectionPageEntered);
}

Component.prototype.targetChooserClicked = function()
{
    var dir = QFileDialog.getExistingDirectory("", targetDirectoryPage.targetDirectory.text);
    targetDirectoryPage.targetDirectory.setText(dir);
}

Component.prototype.targetDirectoryChanged = function()
{
    var dir = targetDirectoryPage.targetDirectory.text;
    if (installer.fileExists(dir) && installer.fileExists(dir + "/maintenancetool.exe")) {
        targetDirectoryPage.warning.setText("<p style=\"color: red\">Existing installation detected and will be overwritten.</p>");
    }
    else if (installer.fileExists(dir)) {
        targetDirectoryPage.warning.setText("<p style=\"color: red\">Installing in existing directory. It will be wiped on uninstallation.</p>");
    }
    else {
        targetDirectoryPage.warning.setText("");
    }
    installer.setValue("TargetDir", dir);
}

Component.prototype.componentSelectionPageEntered = function()
{
    var dir = installer.value("TargetDir");
    if (installer.fileExists(dir) && installer.fileExists(dir + "/maintenancetool.exe")) {
        installer.execute(dir + "/maintenancetool.exe", "--script=" + dir + "/scripts/auto_uninstall.qs");
    }
}
