%global qvd_version 5.1
# Placeholder; replaced during build by packaging/scripts to add timestamp/git (e.g. .202509101100.gabc1234)
%global qvd_release_suffix %{nil}
Name:       qvd-client-qt
Version:    %{qvd_version}
Release:    0%{?qvd_release_suffix}
Summary:    QVD Client
License:    GPL-3
Source0:    qvd-client-qt_%{qvd_version}.orig.tar.xz
# openssh-server is no longer required: shared folders use the vendored
# sftp-server installed in /usr/lib/qvd/bin (see vendor/openssh/README.md).
# qvd-pulseaudio (PulseAudio with Opus, installed in /usr/lib/qvd/bin) is what
# makes --audio --audio-compression work. The client runs without it (no
# sound), and it is published next to this rpm, not in the distribution
# repositories, so it is a weak dependency.
Recommends: qvd-pulseaudio
Requires:   nxproxy >= 3.5.99.26, xhost >= 1.0.6, freerdp >= 2.4.0, openssh-clients >= 8.4p1
BuildRequires: zlib-devel
%if 0%{?rhel}
BuildRequires: checkpolicy, selinux-policy-devel
Requires(post): policycoreutils
Requires(postun): policycoreutils
%endif
%global openssh_version 10.4p1
%global debug_package %{nil}

%description
This is the client for Qindel's QVD virtual desktop solution


%prep
%setup -q -n qvd-client-qt-%{qvd_version}


%build
mkdir build
cd build
cmake .. -DCMAKE_INSTALL_PREFIX=/usr %{?QVD_CMAKE_EXTRA_FLAGS}
make %{?_smp_mflags}
cd ..

# Vendored OpenSSH sftp-server (see vendor/openssh/README.md)
./vendor/openssh/build-sftp-server.sh \
    vendor/openssh/openssh-%{openssh_version}.tar.gz \
    "$PWD/vendor-sftp-build"

%if 0%{?rhel}
# SELinux confinement module for the vendored sftp-server
make -C vendor/security/selinux -f /usr/share/selinux/devel/Makefile qvd_sftp_server.pp
%endif



%install
cd build
make install DESTDIR=%{buildroot}
# el10 leaves DWARF (with /root/rpmbuild paths) in this setuid helper
strip --strip-debug %{buildroot}/usr/bin/qvdusbiphelper
chmod 4755 %{buildroot}/usr/bin/qvdusbiphelper
cd ..

# Vendored sftp-server: installed where PathTools::findBin() looks first
# (/usr/lib/qvd/bin, literal path also on lib64 distros).
install -D -m 0755 vendor-sftp-build/openssh-%{openssh_version}/sftp-server \
    %{buildroot}/usr/lib/qvd/bin/sftp-server

# AppArmor profile (effective on SLES/openSUSE; inert on RHEL-family)
install -D -m 0644 vendor/security/apparmor/qvd-sftp-server \
    %{buildroot}%{_sysconfdir}/apparmor.d/qvd-sftp-server
install -D -m 0644 vendor/security/apparmor/tunables/qvd-sftp-server \
    %{buildroot}%{_sysconfdir}/apparmor.d/tunables/qvd-sftp-server

%if 0%{?rhel}
install -D -m 0644 vendor/security/selinux/qvd_sftp_server.pp \
    %{buildroot}%{_datadir}/selinux/packages/qvd_sftp_server.pp
%endif

cd build

cat > %{buildroot}/usr/share/applications/%{name}.desktop <<'EOF'
[Desktop Entry]
Version=%{qvd_version}
Name=QVD Client
Name[en_US]=QVD Client
Name[es_MX]=Cliente QVD
GenericName=QVD Desktop Client
GenericName[en_US]=QVD Desktop Client
GenericName[es_MX]=Cliente de escritorio de QVD
Comment=Virtual Desktop Interface
Comment[en_US]=Virtual Desktop Interface
Comment[es_MX]=Escritorio remoto virtual
Exec=QVD_Client
Terminal=false
X-MultipleArgs=false
Type=Application
Icon=qvd.svg
Categories=Application;Desktop;RemoteAccess;Office;
MimeType=application/xhtml_xml;x-scheme-handler/http;x-scheme-handler/https;
StartupNotify=true
X-AppInstall-Package=QVD_Client
EOF

%post

touch -c /usr/share/icons/hicolor
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -tq /usr/share/icons/hicolor 2>/dev/null ||:
fi

if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q /usr/share/applications 2>/dev/null ||:
fi

# SELinux: install the confinement module for the vendored sftp-server
# (RHEL-family; no-op if SELinux is disabled or the module is absent)
if command -v semodule >/dev/null 2>&1 && command -v selinuxenabled >/dev/null 2>&1 && selinuxenabled; then
  if [ -f %{_datadir}/selinux/packages/qvd_sftp_server.pp ]; then
    semodule -i %{_datadir}/selinux/packages/qvd_sftp_server.pp 2>/dev/null ||:
    restorecon -F /usr/lib/qvd/bin/sftp-server 2>/dev/null ||:
  fi
fi

# AppArmor: load the confinement profile (SLES/openSUSE; no-op elsewhere)
if command -v apparmor_parser >/dev/null 2>&1 && [ -d /sys/kernel/security/apparmor ]; then
  apparmor_parser -r -W %{_sysconfdir}/apparmor.d/qvd-sftp-server 2>/dev/null ||:
fi

# Reload udev rules so the USB redirection uaccess rule (issue #47) applies
# to already-connected devices without a reboot.
if command -v udevadm >/dev/null 2>&1; then
  udevadm control --reload-rules 2>/dev/null ||:
  udevadm trigger --subsystem-match=usb 2>/dev/null ||:
fi

%preun
# On erase only (not upgrade): unload the AppArmor profile while the
# profile file still exists.
if [ "$1" = "0" ]; then
  if command -v apparmor_parser >/dev/null 2>&1 && [ -d /sys/kernel/security/apparmor ]; then
    apparmor_parser -R %{_sysconfdir}/apparmor.d/qvd-sftp-server 2>/dev/null ||:
  fi
fi

%postun
# On erase only (not upgrade): remove the SELinux module
if [ "$1" = "0" ]; then
  if command -v semodule >/dev/null 2>&1 && semodule -l 2>/dev/null | grep -q '^qvd_sftp_server'; then
    semodule -r qvd_sftp_server 2>/dev/null ||:
  fi
fi

%clean
rm -rf %{buildroot}

%files
# Own the private directories so that erasing the package leaves no empty
# /usr/lib/qvd or /usr/share/QVD_Client behind.
%dir /usr/lib/qvd
%dir /usr/lib/qvd/bin
%dir /usr/lib/qvd/etc
%dir /usr/share/QVD_Client
%dir /usr/share/QVD_Client/i18n
/usr/bin/QVD_Client
/usr/bin/qvdusbiphelper
%{_libdir}/libqvdclient.so*
/usr/share/QVD_Client/i18n/*.qm
%{_datadir}/applications/%{name}.desktop
%{_datadir}/pixmaps/*
/usr/share/applications/com.theqvd.client.desktop
/usr/share/icons/hicolor/scalable/apps/qvdclient.svg
/usr/lib/qvd/bin/sftp-server
# PulseAudio base config (qvd-client-qt#40, installed by libqvdclient/CMakeLists.txt)
/usr/lib/qvd/etc/default.pa
%config(noreplace) %{_sysconfdir}/apparmor.d/qvd-sftp-server
%config(noreplace) %{_sysconfdir}/apparmor.d/tunables/qvd-sftp-server
%if 0%{?rhel}
%{_datadir}/selinux/packages/qvd_sftp_server.pp
%endif
/usr/lib/udev/rules.d/60-qvd-client-usb.rules

%changelog
