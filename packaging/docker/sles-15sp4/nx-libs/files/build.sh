#!/bin/bash

cd /home/abuild
build --dist sles15sp4 --clean --nosignature --root /var/lib/obs-build/ /home/abuild/rpmbuild/SOURCES/nx-libs.spec

if [ $? -eq 0 ]; then
   cp -ar /var/lib/obs-build/home/abuild/rpmbuild/* /out/
fi

# Sign rpms: key mounted under /keys by packaging/signing_args (unsigned without it)
bash /keys/sign_rpms /out
