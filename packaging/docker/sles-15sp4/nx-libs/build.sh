#!/bin/bash

docker build --build-arg SLES_MEDIA_MIRROR="$QVD_SLES_MEDIA_MIRROR" . -t nx-libs:sles15sp4
