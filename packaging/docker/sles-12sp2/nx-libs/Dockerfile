# Base image from a private registry: --build-arg BASE_REGISTRY (env QVD_BASE_REGISTRY)
ARG BASE_REGISTRY
FROM ${BASE_REGISTRY}/qvd/sles12_min:latest

#### Configure packages repo ####
ARG SLES_MEDIA_MIRROR
RUN test -n "$SLES_MEDIA_MIRROR" || { echo "ERROR: --build-arg SLES_MEDIA_MIRROR (env QVD_SLES_MEDIA_MIRROR, SLES installation media mirror) is required" >&2; exit 1; }
ARG QVD_PKG_MIRROR
RUN test -n "$QVD_PKG_MIRROR" || { echo "ERROR: --build-arg QVD_PKG_MIRROR (env QVD_PKG_MIRROR, SLES 12 SP2 QVD/CLANG-7 repository) is required" >&2; exit 1; }
RUN zypper ar -G ${SLES_MEDIA_MIRROR}/sles12-sp2-media/dvd1/ DVD1suse
RUN zypper ar -G ${SLES_MEDIA_MIRROR}/sles12-sp2-media/sdk1/ SDK1suse
RUN zypper ar -G ${QVD_PKG_MIRROR}/sles/12SP2/QVD-4.1/ QVD
RUN zypper ref && zypper update -y

# Base build tools
RUN zypper in -y build git make bzip2 gzip perl-XML-Parser perl-LWP-Protocol-https awk python 
#hostname 
RUN git clone https://github.com/ArcticaProject/nx-libs.git
RUN mkdir -p /home/abuild && mkdir -p /home/abuild/rpmbuild/SOURCES /home/abuild/rpmbuild/RPMS /home/abuild/rpmbuild/SRPMS /home/abuild/rpmbuild/OTHER /home/abuild/rpmbuild/BUILD
RUN cd /nx-libs && git archive -o /home/abuild/rpmbuild/SOURCES/nx-libs-3.5.99.26.tar.gz --prefix=nx-libs-3.5.99.26/ 3.6.x
RUN cp --preserve=time /nx-libs/nx-libs.spec /home/abuild/rpmbuild/SOURCES
ADD files/sle12.2.conf /usr/lib/build/configs
ADD files/nx-libs.spec /home/abuild/rpmbuild/SOURCES/nx-libs.spec

RUN unlink /usr/lib/build/configs/default.conf && ln -s /usr/lib/build/configs/sle12.2.conf /usr/lib/build/configs/default.conf

COPY files/build.sh /
