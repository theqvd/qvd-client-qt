FROM registry.suse.com/suse/sle15:15.4

# Prepare system
ARG SLES_MEDIA_MIRROR
RUN test -n "$SLES_MEDIA_MIRROR" || { echo "ERROR: --build-arg SLES_MEDIA_MIRROR (env QVD_SLES_MEDIA_MIRROR, SLES installation media mirror) is required" >&2; exit 1; }
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1 installer-full-Media1
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1/Module-Basesystem/ Module-Basesystem
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1/Module-Development-Tools/ Module-Development-Tools
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1/Module-Python3/ Module-Python3
RUN zypper ar ${SLES_MEDIA_MIRROR}/sles15-sp4/installer-full-Media1/Module-Legacy Module-Legacy
RUN zypper ar -G http://mirror.tspu.ru/opensuse/repositories/openSUSE:/Tools/SLE_15_SP3/openSUSE:Tools.repo
RUN zypper ref && zypper update -y

# Base build tools
# We specify downgrade option for libtirpc
# Problem: the to be installed libtirpc-devel-1.2.6-150300.3.3.1.x86_64 requires 'libtirpc3 = 1.2.6', but this requirement cannot be provided
#   not installable providers: libtirpc3-1.2.6-150300.3.3.1.x86_64[Module-Basesystem]
#  Solution 1: downgrade of libtirpc3-1.3.4-150300.3.23.1.x86_64 to libtirpc3-1.2.6-150300.3.3.1.x86_64
#  Solution 2: do not install libtirpc-devel-1.2.6-150300.3.3.1.x86_64
#  Solution 3: break libtirpc-devel-1.2.6-150300.3.3.1.x86_64 by ignoring some of its dependencies
RUN zypper in -y --force-resolution build git make bzip2 gzip perl-XML-Parser perl-LWP-Protocol-https awk python3 hostname libtirpc-devel
RUN git clone https://github.com/ArcticaProject/nx-libs.git
RUN mkdir -p /home/abuild && mkdir -p /home/abuild/rpmbuild/SOURCES /home/abuild/rpmbuild/RPMS /home/abuild/rpmbuild/SRPMS /home/abuild/rpmbuild/OTHER /home/abuild/rpmbuild/BUILD
RUN cd /nx-libs && git archive -o /home/abuild/rpmbuild/SOURCES/nx-libs-3.5.99.26.tar.gz --prefix=nx-libs-3.5.99.26/ 3.6.x
RUN cp --preserve=time /nx-libs/nx-libs.spec /home/abuild/rpmbuild/SOURCES
ADD files/nx-libs.spec /home/abuild/rpmbuild/SOURCES/nx-libs.spec
COPY files/build.sh /
