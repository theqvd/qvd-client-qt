FROM opensuse/leap:15.1

#### Configure packages repo ####
RUN zypper ref && zypper update -y

# Base build tools
RUN zypper in -y hostname build git make bzip2 gzip perl-XML-Parser perl-LWP-Protocol-https awk python3 python3-base
#hostname 
RUN git clone https://github.com/ArcticaProject/nx-libs.git
RUN mkdir -p /home/abuild && mkdir -p /home/abuild/rpmbuild/SOURCES /home/abuild/rpmbuild/RPMS /home/abuild/rpmbuild/SRPMS /home/abuild/rpmbuild/OTHER /home/abuild/rpmbuild/BUILD
RUN cd /nx-libs && git archive -o /home/abuild/rpmbuild/SOURCES/nx-libs-3.5.99.26.tar.gz --prefix=nx-libs-3.5.99.26/ 3.6.x
RUN cp --preserve=time /nx-libs/nx-libs.spec /home/abuild/rpmbuild/SOURCES
#ADD files/sle12.2.conf /usr/lib/build/configs
ADD files/nx-libs.spec /home/abuild/rpmbuild/SOURCES/nx-libs.spec

#RUN unlink /usr/lib/build/configs/default.conf && ln -s /usr/lib/build/configs/sle12.2.conf /usr/lib/build/configs/default.conf

RUN mkdir /out
COPY files/build.sh /
