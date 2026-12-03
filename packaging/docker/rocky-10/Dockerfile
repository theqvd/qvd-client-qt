FROM rockylinux/rockylinux:10

# Prepare system
RUN dnf update -y
RUN dnf install -y 'dnf-command(config-manager)'
RUN dnf config-manager --enable crb
RUN dnf install -y epel-release

# Base build tools
RUN dnf install -y rpm-build make cmake rpm-sign expect gnupg2

# qvdclient-qt dependencies
RUN dnf install -y checkpolicy selinux-policy-devel zlib-devel ImageMagick
RUN dnf install -y gcc-c++ qt5-qtbase-devel qt5-qtcharts-devel qt5-linguist libX11-devel libXt-devel libxkbfile-devel
# libudev for USB hot-plug monitoring (libqvdclient, issue #38; #105)
RUN dnf install -y systemd-devel


# nxproxy is not built here: EPEL 10 ships nxproxy 3.5.99.27

RUN mkdir -p /root/rpmbuild/{SOURCES,SPECS,BUILD,BUILDROOT,RPMS,SRPMS}
#COPY /tmp/centos-files/nx-libs.spec                /root/rpmbuild/SPECS
#COPY /tmp/centos-files/nx-libs-FreeFontNames.patch /root/rpmbuild/SOURCES
#COPY /tmp/centos-files/nx-libs-3.5.99.25.tar.gz    /root/rpmbuild/SOURCES

#PATH=/usr/lib64/qt5/bin:$PATH

RUN mkdir /files
