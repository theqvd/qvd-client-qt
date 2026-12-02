#!/bin/bash

su - nxbuilder -c "cd /home/nxbuilder && mock --buildsrpm --spec ./nx-libs.spec --sources ./nx-libs-3.5.99.25.tar.gz --resultdir /home/nxbuilder/result"
su - nxbuilder -c "mock --enablerepo devel --rebuild /home/nxbuilder/result/nx-libs-3.5.99.25-0.0build1.el9.src.rpm --resultdir /home/nxbuilder/result"
cp -av /home/nxbuilder/result/* /builddir

# Signing key mounted under /keys by packaging/signing_args (unsigned without it)
bash /keys/sign_rpms /builddir
