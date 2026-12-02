FROM registry.suse.com/suse/sle15:15.4

# For libxml-2-2 we need to downgrade libncurses6 to the version provided by SLES 15 SP
RUN zypper install -y --oldpackage libncurses6-6.1-150000.5.15.1.x86_64
# libxml2-2 has been updated, we need to install first
RUN zypper in -y libxml2-devel

# Prepare system
ARG SLES_MEDIA_MIRROR
RUN test -n "$SLES_MEDIA_MIRROR" || { echo "ERROR: --build-arg SLES_MEDIA_MIRROR (env QVD_SLES_MEDIA_MIRROR, SLES installation media mirror) is required" >&2; exit 1; }
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1/Module-Basesystem/ Module-Basesystem
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1/Module-Development-Tools/ Module-Development-Tools
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1/Module-Python3/ Module-Python3
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1/Module-Desktop-Applications/ Module-Desktop-Applications
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1/Product-WE/ Product-WE
RUN zypper ar -G -K http://download.opensuse.org/repositories/openSUSE:/Backports:/SLE-15-SP4/standard/ Backports\ SLE-15-SP4
RUN zypper ref && zypper update -y

# Base build tools
RUN zypper in -y rpm-build make cmake

# qvdclient-qt dependencies
RUN zypper in -y  libqt5-qtbase-devel libQt5Charts5-devel libqt5-linguist-devel libX11-devel libXt-devel libxkbfile-devel 


# nxproxy dependencies
RUN zypper install -y --oldpackage libtirpc3-1.2.6-150300.3.3.1.x86_64
RUN zypper in -y zlib-devel libxml2-devel libpixman-1-0-devel libtool libtirpc-devel libpng16-devel libXtst-devel libjpeg62-devel libXrandr-devel libXpm-devel libXinerama-devel libXfont2-devel libXdmcp-devel libXcomposite-devel imake libexpat-devel automake autoconf python3-devel quilt

RUN mkdir -p /root/rpmbuild/
RUN ln -s /usr/src/packages/{SOURCES,SPECS,BUILD,BUILDROOT,RPMS,SRPMS} /root/rpmbuild/

#PATH=/usr/lib64/qt5/bin:$PATH

