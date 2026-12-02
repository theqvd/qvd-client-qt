#!/bin/bash

docker build --build-arg BASE_REGISTRY="$QVD_BASE_REGISTRY" --build-arg SLES_MEDIA_MIRROR="$QVD_SLES_MEDIA_MIRROR" --build-arg QVD_PKG_MIRROR="$QVD_PKG_MIRROR" . -t nx-libs:sles12sp2
